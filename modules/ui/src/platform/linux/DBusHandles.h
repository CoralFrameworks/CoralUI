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

#ifndef CORAL_UI_PLATFORM_LINUX_DBUSHANDLES_H
#define CORAL_UI_PLATFORM_LINUX_DBUSHANDLES_H

#include <dbus/dbus.h>

#include <utility>

namespace coral::ui::linuxdetail {

/**
 * Owns a D-Bus message; the destructor calls `dbus_message_unref`.
 *
 * Every `dbus_message_new_*` returns a reference the caller owns, including the ones that are only
 * used to send a call and then forgotten.
 */
class UniqueDBusMessage {
 public:
  UniqueDBusMessage() = default;
  explicit UniqueDBusMessage(DBusMessage* message) noexcept : mValue(message) {}
  ~UniqueDBusMessage() {
    reset();
  }
  UniqueDBusMessage(const UniqueDBusMessage&) = delete;
  UniqueDBusMessage& operator=(const UniqueDBusMessage&) = delete;

  [[nodiscard]] DBusMessage* get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue != nullptr;
  }

  void reset(DBusMessage* message = nullptr) noexcept {
    if (mValue != nullptr && mValue != message) dbus_message_unref(mValue);
    mValue = message;
  }

  [[nodiscard]] DBusMessage* release() noexcept {
    DBusMessage* value = mValue;
    mValue = nullptr;
    return value;
  }

 private:
  DBusMessage* mValue = nullptr;
};

/**
 * Owns a *private* D-Bus connection: `dbus_connection_close` then `dbus_connection_unref`.
 *
 * Only private connections (`dbus_bus_get_private`, `dbus_connection_open_private`) may be closed;
 * the shared ones returned by `dbus_bus_get` must only be unref'd, so this wrapper is deliberately
 * not used for them.
 */
class UniqueDBusConnection {
 public:
  UniqueDBusConnection() = default;
  explicit UniqueDBusConnection(DBusConnection* connection) noexcept : mValue(connection) {}
  ~UniqueDBusConnection() {
    reset();
  }
  UniqueDBusConnection(const UniqueDBusConnection&) = delete;
  UniqueDBusConnection& operator=(const UniqueDBusConnection&) = delete;
  UniqueDBusConnection(UniqueDBusConnection&& other) noexcept : mValue(other.release()) {}
  UniqueDBusConnection& operator=(UniqueDBusConnection&& other) noexcept {
    if (this != &other) {
      reset();
      mValue = other.release();
    }
    return *this;
  }

  [[nodiscard]] DBusConnection* get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue != nullptr;
  }

  [[nodiscard]] DBusConnection* release() noexcept {
    DBusConnection* value = mValue;
    mValue = nullptr;
    return value;
  }

  void reset(DBusConnection* connection = nullptr) noexcept {
    if (mValue == connection) return;
    if (mValue != nullptr) {
      dbus_connection_close(mValue);
      dbus_connection_unref(mValue);
    }
    mValue = connection;
  }

 private:
  DBusConnection* mValue = nullptr;
};

} // namespace coral::ui::linuxdetail

#endif // CORAL_UI_PLATFORM_LINUX_DBUSHANDLES_H
