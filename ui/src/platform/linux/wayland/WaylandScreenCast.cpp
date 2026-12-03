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

#include "WaylandScreenCast.h"

#include "../DBusHandles.h"

#include <coral/ui/Window.h>

#include <dbus/dbus.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <unistd.h>

namespace coral::ui::linux_platform::wayland_screencast {

namespace {

constexpr const char* kPortalService = "org.freedesktop.portal.Desktop";
constexpr const char* kPortalPath = "/org/freedesktop/portal/desktop";
constexpr const char* kScreenCastInterface = "org.freedesktop.portal.ScreenCast";
constexpr const char* kRequestInterface = "org.freedesktop.portal.Request";
constexpr const char* kSessionInterface = "org.freedesktop.portal.Session";

constexpr uint32_t kSourceMonitor = 1;
constexpr uint32_t kSourceWindow = 2;

std::atomic<uint32_t> gToken{ 0 };

std::string nextToken(const char* prefix) {
  return std::string(prefix) + "_" + std::to_string(static_cast<long>(getpid())) + "_" +
    std::to_string(++gToken);
}

struct StreamInfo {
  uint32_t nodeId = 0;
  int width = 0;
  int height = 0;
};

struct PortalResponse {
  uint32_t code = 2;
  std::string sessionHandle;
  std::vector<StreamInfo> streams;
};

linuxdetail::UniqueDBusConnection connectPortal() {
  DBusError error;
  dbus_error_init(&error);
  linuxdetail::UniqueDBusConnection connection(dbus_bus_get_private(DBUS_BUS_SESSION, &error));
  if (!connection) {
    dbus_error_free(&error);
    return connection;
  }
  dbus_connection_set_exit_on_disconnect(connection.get(), FALSE);
  return connection;
}

void appendStringVariant(DBusMessageIter* dict, const char* key, const std::string& value) {
  DBusMessageIter entry;
  dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
  const char* name = key;
  dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
  DBusMessageIter variant;
  dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &variant);
  const char* text = value.c_str();
  dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &text);
  dbus_message_iter_close_container(&entry, &variant);
  dbus_message_iter_close_container(dict, &entry);
}

void appendUIntVariant(DBusMessageIter* dict, const char* key, const uint32_t value) {
  DBusMessageIter entry;
  dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
  const char* name = key;
  dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
  DBusMessageIter variant;
  dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "u", &variant);
  const dbus_uint32_t number = value;
  dbus_message_iter_append_basic(&variant, DBUS_TYPE_UINT32, &number);
  dbus_message_iter_close_container(&entry, &variant);
  dbus_message_iter_close_container(dict, &entry);
}

void appendBoolVariant(DBusMessageIter* dict, const char* key, const bool value) {
  DBusMessageIter entry;
  dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
  const char* name = key;
  dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
  DBusMessageIter variant;
  dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "b", &variant);
  const dbus_bool_t flag = value ? TRUE : FALSE;
  dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &flag);
  dbus_message_iter_close_container(&entry, &variant);
  dbus_message_iter_close_container(dict, &entry);
}

bool callForRequest(DBusConnection* connection, DBusMessage* call, std::string* requestPath) {
  DBusError error;
  dbus_error_init(&error);
  linuxdetail::UniqueDBusMessage reply(dbus_connection_send_with_reply_and_block(connection, call,
    5000, &error));
  if (!reply) {
    dbus_error_free(&error);
    return false;
  }
  const char* path = nullptr;
  const bool ok = dbus_message_get_args(reply.get(), nullptr, DBUS_TYPE_OBJECT_PATH, &path,
    DBUS_TYPE_INVALID) != FALSE;
  if (ok && requestPath != nullptr) *requestPath = path;
  return ok;
}

bool parseStreamProperties(DBusMessageIter* properties, StreamInfo* stream) {
  DBusMessageIter entry;
  dbus_message_iter_recurse(properties, &entry);
  while (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_DICT_ENTRY) {
    DBusMessageIter fields;
    dbus_message_iter_recurse(&entry, &fields);
    const char* key = nullptr;
    if (dbus_message_iter_get_arg_type(&fields) == DBUS_TYPE_STRING) {
      dbus_message_iter_get_basic(&fields, &key);
    }
    dbus_message_iter_next(&fields);
    if (key != nullptr && dbus_message_iter_get_arg_type(&fields) == DBUS_TYPE_VARIANT) {
      DBusMessageIter value;
      dbus_message_iter_recurse(&fields, &value);
      if (std::strcmp(key, "size") == 0 &&
          dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_STRUCT) {
        DBusMessageIter size;
        dbus_message_iter_recurse(&value, &size);
        int width = 0;
        int height = 0;
        if (dbus_message_iter_get_arg_type(&size) == DBUS_TYPE_INT32) {
          dbus_message_iter_get_basic(&size, &width);
        }
        if (dbus_message_iter_next(&size) &&
            dbus_message_iter_get_arg_type(&size) == DBUS_TYPE_INT32) {
          dbus_message_iter_get_basic(&size, &height);
        }
        stream->width = width;
        stream->height = height;
      }
    }
    dbus_message_iter_next(&entry);
  }
  return true;
}

bool parseStreams(DBusMessageIter* value, std::vector<StreamInfo>* streams) {
  if (dbus_message_iter_get_arg_type(value) != DBUS_TYPE_ARRAY) return false;
  DBusMessageIter array;
  dbus_message_iter_recurse(value, &array);
  while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_STRUCT) {
    DBusMessageIter stream;
    dbus_message_iter_recurse(&array, &stream);
    StreamInfo info;
    if (dbus_message_iter_get_arg_type(&stream) == DBUS_TYPE_UINT32) {
      uint32_t node = 0;
      dbus_message_iter_get_basic(&stream, &node);
      info.nodeId = node;
    }
    if (dbus_message_iter_next(&stream) &&
        dbus_message_iter_get_arg_type(&stream) == DBUS_TYPE_ARRAY) {
      parseStreamProperties(&stream, &info);
    }
    if (info.nodeId != 0) streams->push_back(info);
    dbus_message_iter_next(&array);
  }
  return true;
}

bool parseResponse(DBusMessage* message, PortalResponse* response) {
  DBusMessageIter root;
  if (!dbus_message_iter_init(message, &root)) return false;
  if (dbus_message_iter_get_arg_type(&root) == DBUS_TYPE_UINT32) {
    dbus_uint32_t code = 2;
    dbus_message_iter_get_basic(&root, &code);
    response->code = code;
  }
  if (!dbus_message_iter_next(&root) || dbus_message_iter_get_arg_type(&root) != DBUS_TYPE_ARRAY) {
    return true;
  }
  DBusMessageIter dict;
  dbus_message_iter_recurse(&root, &dict);
  while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
    DBusMessageIter entry;
    dbus_message_iter_recurse(&dict, &entry);
    const char* key = nullptr;
    if (dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_STRING) {
      dbus_message_iter_get_basic(&entry, &key);
    }
    dbus_message_iter_next(&entry);
    if (key != nullptr && dbus_message_iter_get_arg_type(&entry) == DBUS_TYPE_VARIANT) {
      DBusMessageIter value;
      dbus_message_iter_recurse(&entry, &value);
      if (std::strcmp(key, "session_handle") == 0) {
        const char* path = nullptr;
        if (dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_OBJECT_PATH) {
          dbus_message_iter_get_basic(&value, &path);
        } else if (dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_STRING) {
          dbus_message_iter_get_basic(&value, &path);
        }
        if (path != nullptr) response->sessionHandle = path;
      } else if (std::strcmp(key, "streams") == 0) {
        (void)parseStreams(&value, &response->streams);
      }
    }
    dbus_message_iter_next(&dict);
  }
  return true;
}

bool waitResponse(DBusConnection* connection, const std::string& requestPath,
    PortalResponse* response, const int timeoutMs) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
  while (std::chrono::steady_clock::now() < deadline) {
    dbus_connection_read_write(connection, 50);
    while (DBusMessage* raw = dbus_connection_pop_message(connection)) {
      linuxdetail::UniqueDBusMessage message(raw);
      const bool matches = dbus_message_is_signal(message.get(), kRequestInterface, "Response") &&
        dbus_message_get_path(message.get()) != nullptr &&
        requestPath == dbus_message_get_path(message.get());
      if (matches) return parseResponse(message.get(), response);
    }
  }
  return false;
}

bool createSession(DBusConnection* connection, PortalResponse* response) {
  linuxdetail::UniqueDBusMessage call(dbus_message_new_method_call(kPortalService, kPortalPath,
    kScreenCastInterface, "CreateSession"));
  if (!call) return false;
  DBusMessageIter root;
  dbus_message_iter_init_append(call.get(), &root);
  DBusMessageIter options;
  dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &options);
  appendStringVariant(&options, "handle_token", nextToken("coral_request"));
  appendStringVariant(&options, "session_handle_token", nextToken("coral_session"));
  dbus_message_iter_close_container(&root, &options);

  std::string request;
  return callForRequest(connection, call.get(), &request) &&
    waitResponse(connection, request, response, 10000) && response->code == 0 &&
    !response->sessionHandle.empty();
}

bool selectSources(DBusConnection* connection, const std::string& session,
    PortalResponse* response) {
  linuxdetail::UniqueDBusMessage call(dbus_message_new_method_call(kPortalService, kPortalPath,
    kScreenCastInterface, "SelectSources"));
  if (!call) return false;
  DBusMessageIter root;
  dbus_message_iter_init_append(call.get(), &root);
  const char* sessionPath = session.c_str();
  dbus_message_iter_append_basic(&root, DBUS_TYPE_OBJECT_PATH, &sessionPath);
  DBusMessageIter options;
  dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &options);
  appendStringVariant(&options, "handle_token", nextToken("coral_request"));
  appendUIntVariant(&options, "types", kSourceMonitor | kSourceWindow);
  appendBoolVariant(&options, "multiple", false);
  appendUIntVariant(&options, "cursor_mode", 1);
  dbus_message_iter_close_container(&root, &options);

  std::string request;
  return callForRequest(connection, call.get(), &request) &&
    waitResponse(connection, request, response, 30000) && response->code == 0;
}

bool startSession(DBusConnection* connection, const std::string& session,
    const std::string& parent, PortalResponse* response) {
  linuxdetail::UniqueDBusMessage call(dbus_message_new_method_call(kPortalService, kPortalPath,
    kScreenCastInterface, "Start"));
  if (!call) return false;
  DBusMessageIter root;
  dbus_message_iter_init_append(call.get(), &root);
  const char* sessionPath = session.c_str();
  dbus_message_iter_append_basic(&root, DBUS_TYPE_OBJECT_PATH, &sessionPath);
  const char* parentWindow = parent.c_str();
  dbus_message_iter_append_basic(&root, DBUS_TYPE_STRING, &parentWindow);
  DBusMessageIter options;
  dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &options);
  appendStringVariant(&options, "handle_token", nextToken("coral_request"));
  dbus_message_iter_close_container(&root, &options);

  std::string request;
  return callForRequest(connection, call.get(), &request) &&
    waitResponse(connection, request, response, 120000) && response->code == 0;
}

void closeSession(DBusConnection* connection, const std::string& session) {
  if (connection == nullptr || session.empty()) return;
  linuxdetail::UniqueDBusMessage call(dbus_message_new_method_call(kPortalService, session.c_str(),
    kSessionInterface, "Close"));
  if (!call) return;
  dbus_message_set_no_reply(call.get(), TRUE);
  dbus_connection_send(connection, call.get(), nullptr);
  dbus_connection_flush(connection);
}

} // namespace

bool available() noexcept {
  const auto start = std::chrono::steady_clock::now();
  auto connection = connectPortal();
  if (!connection) return false;
  linuxdetail::UniqueDBusMessage call(dbus_message_new_method_call(kPortalService, kPortalPath,
    "org.freedesktop.DBus.Properties", "Get"));
  bool availableNow = false;
  if (call) {
    DBusMessageIter root;
    dbus_message_iter_init_append(call.get(), &root);
    const char* interface = kScreenCastInterface;
    const char* property = "AvailableSourceTypes";
    dbus_message_iter_append_basic(&root, DBUS_TYPE_STRING, &interface);
    dbus_message_iter_append_basic(&root, DBUS_TYPE_STRING, &property);
    DBusError error;
    dbus_error_init(&error);
    linuxdetail::UniqueDBusMessage reply(dbus_connection_send_with_reply_and_block(connection.get(),
      call.get(), 500, &error));
    if (reply) {
      DBusMessageIter iter;
      if (dbus_message_iter_init(reply.get(), &iter) &&
          dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_VARIANT) {
        DBusMessageIter value;
        dbus_message_iter_recurse(&iter, &value);
        if (dbus_message_iter_get_arg_type(&value) == DBUS_TYPE_UINT32) {
          dbus_uint32_t types = 0;
          dbus_message_iter_get_basic(&value, &types);
          availableNow = (types & (kSourceMonitor | kSourceWindow)) != 0;
        }
      }
    } else {
      dbus_error_free(&error);
    }
  }
  connection.reset();
  if (std::getenv("CORAL_PORTAL_DEBUG") != nullptr) {
    const auto elapsed = std::chrono::duration<double, std::milli>(
      std::chrono::steady_clock::now() - start).count();
    std::fprintf(stderr, "coral portal: available=%d elapsed=%.1f ms\n",
      availableNow ? 1 : 0, elapsed);
  }
  return availableNow;
}

bool requestAccess() {
  auto connection = connectPortal();
  if (!connection) return false;
  bool accepted = false;
  PortalResponse session;
  if (createSession(connection.get(), &session)) {
    PortalResponse selection;
    if (selectSources(connection.get(), session.sessionHandle, &selection)) {
      PortalResponse start;
      if (startSession(connection.get(), session.sessionHandle, {}, &start)) {
        accepted = !start.streams.empty();
      }
    }
    closeSession(connection.get(), session.sessionHandle);
  }
  connection.reset();
  return accepted;
}

} // namespace coral::ui::linux_platform::wayland_screencast
