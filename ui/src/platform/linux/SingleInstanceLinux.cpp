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

#include <coral/ui/SingleInstance.h>

#include "DBusHandles.h"

#include "ApplicationLifecycleInternal.h"

#include <dbus/dbus.h>

#include <atomic>
#include <cctype>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace coral::ui {

namespace {

constexpr const char* kInterface = "com.coralui.SingleInstance";
constexpr const char* kObjectPath = "/com/coralui/SingleInstance";

std::once_flag gThreadsOnce;

std::string serviceName(const std::string_view id) {
  std::string name = "com.coralui.Instance.";
  for (const char character: id) {
    if (std::isalnum(static_cast<unsigned char>(character)) || character == '_' ||
        character == '-') {
      name.push_back(character);
    } else {
      name.push_back('_');
    }
  }
  if (name.back() == '.') name += "default";
  return name;
}

} // namespace

struct SingleInstance::Impl {
  explicit Impl(std::string name) : service(std::move(name)) {}

  ~Impl() {
    if (running.load(std::memory_order_acquire)) {
      running.store(false, std::memory_order_release);
      if (thread.joinable()) thread.join();
    }
    // The dispatch thread is joined before the connection can go; the wrapper then closes and
    // unrefs it exactly once, including the paths that return early from `acquire`.
    if (connection && primary) {
      dbus_connection_unregister_object_path(connection.get(), kObjectPath);
      dbus_bus_release_name(connection.get(), service.c_str(), nullptr);
    }
    connection.reset();
  }

  void deliver(std::vector<std::string> files, const bool reopen) {
    if (reopen || files.empty()) {
      detail::dispatchReopen();
    } else {
      detail::dispatchOpenFiles(std::move(files));
    }
  }

  void dispatchLoop() {
    while (running.load(std::memory_order_acquire)) {
      dbus_connection_read_write_dispatch(connection.get(), 100);
    }
  }

  bool sendActivate(const std::vector<std::string>& files) {
    if (!connection || service.empty()) return false;
    // The wrapper unrefs the call and the reply on every path; the five hand-written unrefs this
    // replaced were each a place an early return could forget one.
    linuxdetail::UniqueDBusMessage message(dbus_message_new_method_call(service.c_str(),
      kObjectPath, kInterface, "Activate"));
    if (!message) return false;
    DBusMessageIter root;
    DBusMessageIter array;
    dbus_message_iter_init_append(message.get(), &root);
    if (!dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "s", &array)) return false;
    for (const std::string& file: files) {
      const char* value = file.c_str();
      if (!dbus_message_iter_append_basic(&array, DBUS_TYPE_STRING, &value)) {
        dbus_message_iter_abandon_container(&root, &array);
        return false;
      }
    }
    if (!dbus_message_iter_close_container(&root, &array)) return false;
    const dbus_bool_t reopen = files.empty() ? TRUE : FALSE;
    if (!dbus_message_iter_append_basic(&root, DBUS_TYPE_BOOLEAN, &reopen)) return false;
    DBusError error;
    dbus_error_init(&error);
    linuxdetail::UniqueDBusMessage reply(dbus_connection_send_with_reply_and_block(
      connection.get(), message.get(), 1000, &error));
    if (dbus_error_is_set(&error)) dbus_error_free(&error);
    return static_cast<bool>(reply);
  }

  std::string service;
  linuxdetail::UniqueDBusConnection connection;
  bool primary = false;
  std::atomic<bool> running{ false };
  std::thread thread;
};

namespace {

DBusHandlerResult handleMessage(DBusConnection* connection, DBusMessage* message, void* data) {
  if (!dbus_message_is_method_call(message, kInterface, "Activate")) {
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }
  auto* self = static_cast<SingleInstance::Impl*>(data);
  std::vector<std::string> files;
  bool reopen = false;
  DBusMessageIter root;
  if (dbus_message_iter_init(message, &root) &&
      dbus_message_iter_get_arg_type(&root) == DBUS_TYPE_ARRAY) {
    DBusMessageIter array;
    dbus_message_iter_recurse(&root, &array);
    while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_STRING) {
      const char* value = nullptr;
      dbus_message_iter_get_basic(&array, &value);
      if (value != nullptr) files.emplace_back(value);
      dbus_message_iter_next(&array);
    }
    if (dbus_message_iter_get_arg_type(&root) == DBUS_TYPE_BOOLEAN) {
      dbus_bool_t value = FALSE;
      dbus_message_iter_get_basic(&root, &value);
      reopen = value != FALSE;
    }
  }
  self->deliver(std::move(files), reopen);
  linuxdetail::UniqueDBusMessage reply(dbus_message_new_method_return(message));
  if (reply) dbus_connection_send(connection, reply.get(), nullptr);
  return DBUS_HANDLER_RESULT_HANDLED;
}

DBusObjectPathVTable vtable() {
  DBusObjectPathVTable table{};
  table.message_function = &handleMessage;
  return table;
}

} // namespace

std::unique_ptr<SingleInstance> SingleInstance::acquire(const std::string_view id) {
  static const DBusObjectPathVTable objectVTable = vtable();
  std::call_once(gThreadsOnce, [] { dbus_threads_init_default(); });

  DBusError error;
  dbus_error_init(&error);
  DBusConnection* connection = dbus_bus_get_private(DBUS_BUS_SESSION, &error);
  if (connection == nullptr) {
    if (dbus_error_is_set(&error)) dbus_error_free(&error);
    return nullptr;
  }
  dbus_connection_set_exit_on_disconnect(connection, FALSE);
  auto impl = std::make_unique<Impl>(serviceName(id));
  impl->connection.reset(connection);

  DBusError requestError;
  dbus_error_init(&requestError);
  const int result = dbus_bus_request_name(impl->connection.get(), impl->service.c_str(),
    DBUS_NAME_FLAG_DO_NOT_QUEUE, &requestError);
  if (dbus_error_is_set(&requestError)) {
    dbus_error_free(&requestError);
    return nullptr;
  }
  if (result == DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) {
    impl->primary = true;
    if (!dbus_connection_register_object_path(impl->connection.get(), kObjectPath, &objectVTable,
          impl.get())) {
      return nullptr;
    }
    impl->running.store(true, std::memory_order_release);
    impl->thread = std::thread([raw = impl.get()] { raw->dispatchLoop(); });
  } else if (result != DBUS_REQUEST_NAME_REPLY_ALREADY_OWNER &&
             result != DBUS_REQUEST_NAME_REPLY_EXISTS) {
    return nullptr;
  }
  return std::unique_ptr<SingleInstance>(new SingleInstance(std::move(impl)));
}

SingleInstance::SingleInstance(std::unique_ptr<Impl> impl) : mImpl(std::move(impl)) {}

SingleInstance::~SingleInstance() = default;

bool SingleInstance::isPrimary() const noexcept {
  return mImpl != nullptr && mImpl->primary;
}

bool SingleInstance::activate(const std::vector<std::string>& files) {
  if (mImpl == nullptr) return false;
  if (mImpl->primary) {
    mImpl->deliver(files, files.empty());
    return true;
  }
  return mImpl->sendActivate(files);
}

} // namespace coral::ui
