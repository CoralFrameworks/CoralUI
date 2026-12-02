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

#include <ui/platform/linux/LinuxWindowExtension.h>

#include <ui/Window.h>

#include <graphics/Bitmap.h>

#include "LinuxWindowCapture.h"

#if defined(CORAL_UI_HAS_DBUS)
#include <dbus/dbus.h>
#endif

#include <atomic>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

#include <algorithm>
#include <cstdint>
#include <memory>

namespace coral::ui::linux_platform {

struct LinuxWindowExtension::Impl {
  ~Impl() { stop(); }

#if defined(CORAL_UI_HAS_DBUS)
  static DBusHandlerResult filter(DBusConnection*, DBusMessage* message, void* data) {
    auto* self = static_cast<Impl*>(data);
    const char* interface = dbus_message_get_interface(message);
    const char* member = dbus_message_get_member(message);
    if (interface == nullptr || member == nullptr) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (std::string_view(interface) == "org.freedesktop.login1.Manager" &&
        std::string_view(member) == "PrepareForSleep") {
      dbus_bool_t sleeping = FALSE;
      if (!dbus_message_get_args(message, nullptr, DBUS_TYPE_BOOLEAN, &sleeping,
            DBUS_TYPE_INVALID)) {
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
      }
      self->deliver(sleeping ? Window::PowerEvent::Suspend : Window::PowerEvent::Resume);
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (std::string_view(interface) == "org.freedesktop.login1.Session" &&
        (std::string_view(member) == "Lock" || std::string_view(member) == "Unlock")) {
      if (!self->sessionPath.empty() && dbus_message_get_path(message) != nullptr &&
          self->sessionPath != dbus_message_get_path(message)) {
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
      }
      self->deliver(std::string_view(member) == "Lock" ? Window::PowerEvent::SessionLock
                                                       : Window::PowerEvent::SessionUnlock);
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }

  void deliver(const Window::PowerEvent event) {
    Window::PowerEventHandler callback;
    {
      const std::lock_guard lock(mutex);
      callback = handler;
    }
    if (callback) callback(event);
  }

  void setHandler(Window::PowerEventHandler next) {
    const std::lock_guard lock(mutex);
    handler = std::move(next);
  }
#else
  void setHandler(Window::PowerEventHandler next) {
    const std::lock_guard lock(mutex);
    handler = std::move(next);
  }
#endif

  void start() {
#if defined(CORAL_UI_HAS_DBUS)
    DBusError error;
    dbus_error_init(&error);
    connection = dbus_bus_get_private(DBUS_BUS_SYSTEM, &error);
    if (connection == nullptr) {
      if (dbus_error_is_set(&error)) dbus_error_free(&error);
      return;
    }
    dbus_connection_set_exit_on_disconnect(connection, FALSE);
    dbus_connection_add_filter(connection, &Impl::filter, this, nullptr);
    dbus_bus_add_match(connection,
      "type='signal',interface='org.freedesktop.login1.Manager',member='PrepareForSleep'",
      nullptr);
    dbus_bus_add_match(connection,
      "type='signal',interface='org.freedesktop.login1.Session',member='Lock'", nullptr);
    dbus_bus_add_match(connection,
      "type='signal',interface='org.freedesktop.login1.Session',member='Unlock'", nullptr);

    DBusMessage* call = dbus_message_new_method_call("org.freedesktop.login1",
      "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "GetSession");
    if (call != nullptr) {
      const char* session = "auto";
      dbus_message_append_args(call, DBUS_TYPE_STRING, &session, DBUS_TYPE_INVALID);
      DBusMessage* reply = dbus_connection_send_with_reply_and_block(connection, call, 1000,
        nullptr);
      if (reply != nullptr) {
        const char* path = nullptr;
        if (dbus_message_get_args(reply, nullptr, DBUS_TYPE_OBJECT_PATH, &path,
              DBUS_TYPE_INVALID) && path != nullptr) {
          sessionPath = path;
        }
        dbus_message_unref(reply);
      }
      dbus_message_unref(call);
    }
    running.store(true, std::memory_order_release);
    thread = std::thread([this] {
      while (running.load(std::memory_order_acquire)) {
        dbus_connection_read_write_dispatch(connection, 200);
      }
    });
#endif
  }

  void stop() {
#if defined(CORAL_UI_HAS_DBUS)
    running.store(false, std::memory_order_release);
    if (thread.joinable()) thread.join();
    if (connection != nullptr) {
      dbus_connection_remove_filter(connection, &Impl::filter, this);
      dbus_connection_close(connection);
      dbus_connection_unref(connection);
      connection = nullptr;
    }
#endif
  }

#if defined(CORAL_UI_HAS_DBUS)
  DBusConnection* connection = nullptr;
#endif
  std::thread thread;
  std::atomic<bool> running{ false };
  std::mutex mutex;
  Window::PowerEventHandler handler;
  std::string sessionPath;
};

LinuxWindowExtension::LinuxWindowExtension(Window& window)
    : platform::WindowExtension(window), mImpl(std::make_unique<Impl>()) {
  mImpl->start();
}

LinuxWindowExtension::~LinuxWindowExtension() = default;

void LinuxWindowExtension::setHandler(Window::PowerEventHandler handler) {
  mImpl->setHandler(std::move(handler));
}

void LinuxWindowExtension::announce(const std::string_view message) {
  window().announceAccessibility(message);
}

bool LinuxWindowExtension::capture(graphics::Bitmap* out) {
  return capture(window(), out);
}

bool LinuxWindowExtension::capture(const Window& target, graphics::Bitmap* out) {
  if (out == nullptr) return false;
  switch (target.nativePlatform()) {
    case Window::NativePlatform::X11:
#if defined(CORAL_UI_X11)
      return x11::capture(target, out);
#else
      return false;
#endif
    case Window::NativePlatform::Wayland:
      // Both windows belong to this process; Wayland still forbids reading another client surface.
      return wayland::capture(target, out);
    default:
      return false;
  }
}
} // namespace coral::ui::linux_platform
