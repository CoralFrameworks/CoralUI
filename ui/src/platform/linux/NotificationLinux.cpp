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

#include <coral/ui/Notification.h>

#include "DBusHandles.h"

#include <dbus/dbus.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>

namespace coral::ui {

namespace {

constexpr const char* kService = "org.freedesktop.Notifications";
constexpr const char* kPath = "/org/freedesktop/Notifications";
constexpr const char* kInterface = "org.freedesktop.Notifications";

class Notifier final {
 public:
  Notifier() = default;
  ~Notifier() {
    running.store(false, std::memory_order_release);
    if (thread.joinable()) thread.join();
    // The dispatch thread is joined above; the wrapper closes and unrefs the private connection.
    connection.reset();
  }

  Notifier(const Notifier&) = delete;
  Notifier& operator=(const Notifier&) = delete;

  bool post(const std::string_view title, const std::string_view body,
      NotificationActivationHandler onActivate) {
    if (!hasOwner()) return false;
    DBusMessage* message = dbus_message_new_method_call(kService, kPath, kInterface, "Notify");
    if (message == nullptr) return false;
    const char* appName = "CoralUI";
    const char* icon = "";
    const std::string titleText(title);
    const std::string bodyText(body);
    const char* summary = titleText.c_str();
    const char* messageBody = bodyText.c_str();
    dbus_uint32_t replaces = 0;
    dbus_int32_t timeout = -1;
    DBusMessageIter root;
    dbus_message_iter_init_append(message, &root);
    dbus_message_iter_append_basic(&root, DBUS_TYPE_STRING, &appName);
    dbus_message_iter_append_basic(&root, DBUS_TYPE_UINT32, &replaces);
    dbus_message_iter_append_basic(&root, DBUS_TYPE_STRING, &icon);
    dbus_message_iter_append_basic(&root, DBUS_TYPE_STRING, &summary);
    dbus_message_iter_append_basic(&root, DBUS_TYPE_STRING, &messageBody);

    DBusMessageIter actions;
    dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "s", &actions);
    if (onActivate) {
      const char* action = "default";
      const char* label = "Open";
      dbus_message_iter_append_basic(&actions, DBUS_TYPE_STRING, &action);
      dbus_message_iter_append_basic(&actions, DBUS_TYPE_STRING, &label);
    }
    dbus_message_iter_close_container(&root, &actions);

    DBusMessageIter hints;
    dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &hints);
    dbus_message_iter_close_container(&root, &hints);
    dbus_message_iter_append_basic(&root, DBUS_TYPE_INT32, &timeout);

    DBusError error;
    dbus_error_init(&error);
    DBusMessage* reply = dbus_connection_send_with_reply_and_block(connection.get(), message, 1000,
      &error);
    dbus_message_unref(message);
    if (reply == nullptr) {
      if (dbus_error_is_set(&error)) dbus_error_free(&error);
      return false;
    }
    dbus_uint32_t id = 0;
    if (!dbus_message_get_args(reply, nullptr, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID)) {
      dbus_message_unref(reply);
      return false;
    }
    dbus_message_unref(reply);
    if (onActivate) {
      const std::lock_guard lock(mutex);
      handlers[id] = std::move(onActivate);
    }
    return true;
  }

  bool hasOwner() {
    if (!ensureConnection()) return false;
    DBusMessage* message = dbus_message_new_method_call("org.freedesktop.DBus",
      "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameHasOwner");
    if (message == nullptr) return false;
    const char* service = kService;
    dbus_message_append_args(message, DBUS_TYPE_STRING, &service, DBUS_TYPE_INVALID);
    DBusMessage* reply = dbus_connection_send_with_reply_and_block(connection.get(), message, 500,
      nullptr);
    dbus_message_unref(message);
    if (reply == nullptr) return false;
    dbus_bool_t owned = FALSE;
    const bool ok = dbus_message_get_args(reply, nullptr, DBUS_TYPE_BOOLEAN, &owned,
      DBUS_TYPE_INVALID);
    dbus_message_unref(reply);
    return ok && owned != FALSE;
  }

 private:
  static DBusHandlerResult filter(DBusConnection*, DBusMessage* message, void* data) {
    auto* self = static_cast<Notifier*>(data);
    const char* member = dbus_message_get_member(message);
    if (member == nullptr) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (std::string_view(member) == "ActionInvoked") {
      dbus_uint32_t id = 0;
      const char* action = nullptr;
      if (!dbus_message_get_args(message, nullptr, DBUS_TYPE_UINT32, &id,
            DBUS_TYPE_STRING, &action, DBUS_TYPE_INVALID)) {
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
      }
      NotificationActivationHandler handler;
      {
        const std::lock_guard lock(self->mutex);
        const auto found = self->handlers.find(id);
        if (found != self->handlers.end()) {
          handler = std::move(found->second);
          self->handlers.erase(found);
        }
      }
      if (handler) handler();
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (std::string_view(member) == "NotificationClosed") {
      dbus_uint32_t id = 0;
      if (dbus_message_get_args(message, nullptr, DBUS_TYPE_UINT32, &id,
            DBUS_TYPE_INVALID)) {
        const std::lock_guard lock(self->mutex);
        self->handlers.erase(id);
      }
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }

  bool ensureConnection() {
    std::lock_guard lock(mutex);
    if (connection) return true;
    DBusError error;
    dbus_error_init(&error);
    connection.reset(dbus_bus_get_private(DBUS_BUS_SESSION, &error));
    if (!connection) {
      if (dbus_error_is_set(&error)) dbus_error_free(&error);
      return false;
    }
    dbus_connection_set_exit_on_disconnect(connection.get(), FALSE);
    dbus_connection_add_filter(connection.get(), &Notifier::filter, this, nullptr);
    dbus_bus_add_match(connection.get(),
      "type='signal',interface='org.freedesktop.Notifications',member='ActionInvoked'", nullptr);
    dbus_bus_add_match(connection.get(),
      "type='signal',interface='org.freedesktop.Notifications',member='NotificationClosed'",
      nullptr);
    running.store(true, std::memory_order_release);
    thread = std::thread([this] {
      while (running.load(std::memory_order_acquire)) {
        dbus_connection_read_write_dispatch(connection.get(), 200);
      }
    });
    return true;
  }

  linuxdetail::UniqueDBusConnection connection;
  std::thread thread;
  std::atomic<bool> running{ false };
  std::mutex mutex;
  std::unordered_map<dbus_uint32_t, NotificationActivationHandler> handlers;
};

Notifier& notifier() {
  static Notifier instance;
  return instance;
}

} // namespace

bool postUserNotification(const std::string_view title, const std::string_view body,
    const NotificationActivationHandler onActivate) {
  return notifier().post(title, body, onActivate);
}

bool requestNotificationAuthorization(const NotificationAuthorizationHandler handler) {
  if (handler) handler(NotificationAuthorization::Authorized);
  return true;
}

void queryNotificationAuthorization(const NotificationAuthorizationHandler handler) {
  if (handler) handler(NotificationAuthorization::Authorized);
}

bool supportsUserNotifications() noexcept {
  return notifier().hasOwner();
}

} // namespace coral::ui
