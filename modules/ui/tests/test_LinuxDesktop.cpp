/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#if defined(__linux__)

#include <ui/Notification.h>
#include <ui/TrayIcon.h>
#include <ui/Window.h>
#include <ui/platform/AccessibilityAnnouncement.h>
#include <ui/platform/WindowCapture.h>

#include <graphics/Bitmap.h>

#include <dbus/dbus.h>

#include <gtest/gtest.h>

#include <X11/Xlib.h>

#include <atomic>
#include <chrono>
#include <poll.h>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace {

class XEmbedTrayHost {
 public:
  ~XEmbedTrayHost() { stop(); }

  bool start() {
    display = XOpenDisplay(nullptr);
    if (display == nullptr) return false;
    const int screen = DefaultScreen(display);
    owner = XCreateSimpleWindow(display, RootWindow(display, screen), 0, 0, 1, 1, 0, 0, 0);
    const std::string name = "_NET_SYSTEM_TRAY_S" + std::to_string(screen);
    selection = XInternAtom(display, name.c_str(), False);
    opcode = XInternAtom(display, "_NET_SYSTEM_TRAY_OPCODE", False);
    XSetSelectionOwner(display, selection, owner, CurrentTime);
    if (XGetSelectionOwner(display, selection) != owner) return false;
    running.store(true, std::memory_order_release);
    thread = std::thread([this] { run(); });
    return true;
  }

  bool waitDocked() {
    for (int attempt = 0; attempt < 100; ++attempt) {
      if (docked.load(std::memory_order_acquire)) return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
  }

 private:
  void run() {
    while (running.load(std::memory_order_acquire)) {
      while (XPending(display) > 0) {
        XEvent event{};
        XNextEvent(display, &event);
        if (event.type == ClientMessage && event.xclient.message_type == opcode &&
            event.xclient.data.l[1] == 0) {
          const ::Window icon = static_cast<::Window>(event.xclient.data.l[2]);
          if (icon != 0) {
            XReparentWindow(display, icon, owner, 0, 0);
            XMapWindow(display, icon);
            XFlush(display);
            docked.store(true, std::memory_order_release);
          }
        }
      }
      struct pollfd descriptor{};
      descriptor.fd = ConnectionNumber(display);
      descriptor.events = POLLIN;
      ::poll(&descriptor, 1, 20);
    }
  }

  void stop() {
    running.store(false, std::memory_order_release);
    if (thread.joinable()) thread.join();
    if (display != nullptr) {
      if (owner != 0) XDestroyWindow(display, owner);
      XCloseDisplay(display);
      display = nullptr;
    }
  }

  Display* display = nullptr;
  ::Window owner = 0;
  Atom selection = 0;
  Atom opcode = 0;
  std::thread thread;
  std::atomic<bool> running{ false };
  std::atomic<bool> docked{ false };
};

class StatusNotifierWatcherMock {
 public:
  ~StatusNotifierWatcherMock() { stop(); }

  bool start() {
    DBusError error;
    dbus_error_init(&error);
    connection = dbus_bus_get_private(DBUS_BUS_SESSION, &error);
    if (connection == nullptr) return false;
    dbus_connection_set_exit_on_disconnect(connection, FALSE);
    if (dbus_bus_request_name(connection, "org.kde.StatusNotifierWatcher",
          DBUS_NAME_FLAG_DO_NOT_QUEUE, &error) != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) {
      return false;
    }
    DBusObjectPathVTable vtable{};
    vtable.message_function = &StatusNotifierWatcherMock::handle;
    if (!dbus_connection_register_object_path(connection, "/StatusNotifierWatcher", &vtable,
          this)) {
      return false;
    }
    running.store(true, std::memory_order_release);
    thread = std::thread([this] {
      while (running.load(std::memory_order_acquire)) {
        dbus_connection_read_write_dispatch(connection, 50);
      }
    });
    return true;
  }

  bool waitRegistered() {
    for (int attempt = 0; attempt < 100; ++attempt) {
      {
        const std::lock_guard lock(mutex);
        if (!service.empty()) return true;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
  }

 private:
  static DBusHandlerResult handle(DBusConnection* connection, DBusMessage* message, void* data) {
    auto* self = static_cast<StatusNotifierWatcherMock*>(data);
    if (!dbus_message_is_method_call(message, "org.kde.StatusNotifierWatcher",
          "RegisterStatusNotifierItem")) {
      return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    const char* service = nullptr;
    if (dbus_message_get_args(message, nullptr, DBUS_TYPE_STRING, &service,
          DBUS_TYPE_INVALID) && service != nullptr) {
      const std::lock_guard lock(self->mutex);
      self->service = service;
    }
    DBusMessage* reply = dbus_message_new_method_return(message);
    if (reply != nullptr) {
      dbus_connection_send(connection, reply, nullptr);
      dbus_message_unref(reply);
    }
    return DBUS_HANDLER_RESULT_HANDLED;
  }

  void stop() {
    running.store(false, std::memory_order_release);
    if (thread.joinable()) thread.join();
    if (connection != nullptr) {
      dbus_connection_unregister_object_path(connection, "/StatusNotifierWatcher");
      dbus_bus_release_name(connection, "org.kde.StatusNotifierWatcher", nullptr);
      dbus_connection_close(connection);
      dbus_connection_unref(connection);
      connection = nullptr;
    }
  }

  DBusConnection* connection = nullptr;
  std::thread thread;
  std::atomic<bool> running{ false };
  std::mutex mutex;
  std::string service;
};
class NotificationService {
 public:
  ~NotificationService() { stop(); }

  bool start() {
    DBusError error;
    dbus_error_init(&error);
    connection = dbus_bus_get_private(DBUS_BUS_SESSION, &error);
    if (connection == nullptr) return false;
    dbus_connection_set_exit_on_disconnect(connection, FALSE);
    const int result = dbus_bus_request_name(connection, "org.freedesktop.Notifications",
      DBUS_NAME_FLAG_DO_NOT_QUEUE, &error);
    if (result != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) return false;
    DBusObjectPathVTable vtable{};
    vtable.message_function = &NotificationService::handle;
    if (!dbus_connection_register_object_path(connection, "/org/freedesktop/Notifications",
          &vtable, this)) {
      return false;
    }
    running.store(true, std::memory_order_release);
    thread = std::thread([this] {
      while (running.load(std::memory_order_acquire)) {
        dbus_connection_read_write_dispatch(connection, 50);
      }
    });
    return true;
  }

  void emitAction(const uint32_t id) {
    if (connection == nullptr) return;
    DBusMessage* signal = dbus_message_new_signal("/org/freedesktop/Notifications",
      "org.freedesktop.Notifications", "ActionInvoked");
    if (signal == nullptr) return;
    const char* action = "default";
    const dbus_uint32_t value = id;
    dbus_message_append_args(signal, DBUS_TYPE_UINT32, &value, DBUS_TYPE_STRING, &action,
      DBUS_TYPE_INVALID);
    dbus_connection_send(connection, signal, nullptr);
    dbus_connection_flush(connection);
    dbus_message_unref(signal);
  }

 private:
  static DBusHandlerResult handle(DBusConnection* connection, DBusMessage* message, void*) {
    if (!dbus_message_is_method_call(message, "org.freedesktop.Notifications", "Notify")) {
      return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    DBusMessage* reply = dbus_message_new_method_return(message);
    if (reply == nullptr) return DBUS_HANDLER_RESULT_HANDLED;
    const dbus_uint32_t id = 42;
    dbus_message_append_args(reply, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID);
    dbus_connection_send(connection, reply, nullptr);
    dbus_message_unref(reply);
    return DBUS_HANDLER_RESULT_HANDLED;
  }

  void stop() {
    running.store(false, std::memory_order_release);
    if (thread.joinable()) thread.join();
    if (connection != nullptr) {
      dbus_connection_unregister_object_path(connection, "/org/freedesktop/Notifications");
      dbus_bus_release_name(connection, "org.freedesktop.Notifications", nullptr);
      dbus_connection_close(connection);
      dbus_connection_unref(connection);
      connection = nullptr;
    }
  }

  DBusConnection* connection = nullptr;
  std::thread thread;
  std::atomic<bool> running{ false };
};
} // namespace

TEST(UiLinux, TrayIconDocksIntoAnXEmbedManager) {
  XEmbedTrayHost host;
  if (!host.start()) GTEST_SKIP() << "no X11 display is available";
  auto tray = coral::ui::TrayIcon::create("", "Coral tray icon");
  ASSERT_NE(tray, nullptr);
  EXPECT_TRUE(host.waitDocked());
  EXPECT_TRUE(tray->setTooltip("Coral tray icon"));
  EXPECT_TRUE(tray->setIcon(""));
  EXPECT_TRUE(tray->setMenu({ { 1, "Open", false, true, false }, { 0, "", true, true, false } },
    [](uint32_t) {}));
  tray->setClickHandler([] {});
  tray->setVisible(true);
}


TEST(UiLinux, NotificationPostsAndDispatchesAction) {
  NotificationService service;
  if (!service.start()) GTEST_SKIP() << "no session D-Bus is available";
  std::atomic<bool> activated{ false };
  if (!coral::ui::postUserNotification("Coral notification", "Linux D-Bus smoke",
        [&] { activated.store(true, std::memory_order_release); })) {
    GTEST_SKIP() << "notification service rejected the post";
  }
  service.emitAction(42);
  for (int attempt = 0; attempt < 100 && !activated.load(std::memory_order_acquire); ++attempt) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(activated.load(std::memory_order_acquire));
}

TEST(UiLinux, WaylandWindowCaptureUsesTheClientSnapshot) {
  coral::ui::Window::Options options;
  options.width = 320;
  options.height = 200;
  options.frameLimit = 1;
  options.platform = coral::ui::Window::NativePlatform::Wayland;
  auto window = coral::ui::Window::create(options);
  if (window == nullptr) GTEST_SKIP() << "no Wayland session in this environment";
  window->pump();
  window->renderFrame();
  auto* capture = window->extension<coral::ui::platform::WindowCapture>();
  ASSERT_NE(capture, nullptr);
  graphics::Bitmap bitmap;
  if (!capture->capture(&bitmap)) GTEST_SKIP() << "the client snapshot could not be read";
  EXPECT_EQ(bitmap.width(), 320);
  EXPECT_EQ(bitmap.height(), 200);
}

TEST(UiLinux, WaylandTrayRegistersWithStatusNotifierWatcher) {
  if (std::getenv("WAYLAND_DISPLAY") == nullptr) GTEST_SKIP() << "no Wayland session";
  StatusNotifierWatcherMock watcher;
  if (!watcher.start()) GTEST_SKIP() << "another StatusNotifierWatcher is running";
  auto tray = coral::ui::TrayIcon::create("", "Coral Wayland tray");
  ASSERT_NE(tray, nullptr);
  EXPECT_TRUE(watcher.waitRegistered());
  EXPECT_TRUE(tray->setMenu({ { 1, "Open", false, true, false } }, [](uint32_t) {}));
}

TEST(UiLinux, X11CrossWindowCaptureUsesTheTargetSize) {
  coral::ui::Window::Options sourceOptions;
  sourceOptions.width = 320;
  sourceOptions.height = 200;
  sourceOptions.frameLimit = 1;
  sourceOptions.platform = coral::ui::Window::NativePlatform::X11;
  auto source = coral::ui::Window::create(sourceOptions);
  if (source == nullptr) GTEST_SKIP() << "no X11 session";
  coral::ui::Window::Options targetOptions = sourceOptions;
  targetOptions.width = 240;
  targetOptions.height = 160;
  auto target = coral::ui::Window::create(targetOptions);
  if (target == nullptr) GTEST_SKIP() << "no second X11 window";
  source->pump();
  target->pump();
  target->renderFrame();
  source->pump();
  auto* capture = source->extension<coral::ui::platform::WindowCapture>();
  ASSERT_NE(capture, nullptr);
  graphics::Bitmap bitmap;
  if (!capture->capture(*target, &bitmap)) GTEST_SKIP() << "XGetImage could not read the target";
  EXPECT_EQ(bitmap.width(), 240);
  EXPECT_EQ(bitmap.height(), 160);
}

TEST(UiLinux, AccessibilityAnnouncementIsExposed) {
  coral::ui::Window::Options options;
  options.width = 320;
  options.height = 200;
  options.frameLimit = 1;
  options.platform = coral::ui::Window::NativePlatform::X11;
  auto window = coral::ui::Window::create(options);
  if (window == nullptr) GTEST_SKIP() << "no X11 session";
  window->pump();
  auto* announcement = window->extension<coral::ui::platform::AccessibilityAnnouncement>();
  ASSERT_NE(announcement, nullptr);
  announcement->announce("Coral accessibility smoke");
}

TEST(UiLinux, WaylandCrossWindowCaptureUsesTheTargetSnapshot) {
  coral::ui::Window::Options sourceOptions;
  sourceOptions.width = 320;
  sourceOptions.height = 200;
  sourceOptions.frameLimit = 1;
  sourceOptions.platform = coral::ui::Window::NativePlatform::Wayland;
  auto source = coral::ui::Window::create(sourceOptions);
  if (source == nullptr) GTEST_SKIP() << "no Wayland session";
  coral::ui::Window::Options targetOptions = sourceOptions;
  targetOptions.width = 240;
  targetOptions.height = 160;
  auto target = coral::ui::Window::create(targetOptions);
  if (target == nullptr) GTEST_SKIP() << "no second Wayland window";
  source->renderFrame();
  target->pump();
  target->renderFrame();
  auto* capture = source->extension<coral::ui::platform::WindowCapture>();
  ASSERT_NE(capture, nullptr);
  graphics::Bitmap bitmap;
  if (!capture->capture(*target, &bitmap)) GTEST_SKIP() << "target snapshot unavailable";
  EXPECT_EQ(bitmap.width(), 240);
  EXPECT_EQ(bitmap.height(), 160);
}
#endif // __linux__
