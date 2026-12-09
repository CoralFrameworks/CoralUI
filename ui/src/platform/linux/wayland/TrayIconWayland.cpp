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

#include "../TrayIconBackend.h"

#include <coral/graphics/Data.h>
#include <coral/graphics/Image.h>

#include <dbus/dbus.h>

#include <minilog/log.h>

#include "../DBusHandles.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

namespace coral::ui::detail {

namespace {

constexpr const char* kInterface = "org.kde.StatusNotifierItem";
constexpr const char* kObjectPath = "/StatusNotifierItem";
constexpr const char* kMenuInterface = "com.canonical.dbusmenu";
constexpr const char* kMenuPath = "/MenuBar";
constexpr int kIconSize = 22;

graphics::Image loadImage(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return {};
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
    std::istreambuf_iterator<char>());
  if (bytes.empty()) return {};
  return graphics::Image::decode(graphics::Data::makeCopy(bytes));
}

} // namespace

class WaylandTrayIconBackend final : public TrayIconBackend {
 public:
  WaylandTrayIconBackend(std::string icon, std::string tip)
      : iconPath(std::move(icon)), tooltip(std::move(tip)) {}

  ~WaylandTrayIconBackend() override {
    running.store(false, std::memory_order_release);
    if (thread.joinable()) thread.join();
    // The dispatch thread is joined above; the wrapper closes and unrefs the private connection.
    if (connection) {
      dbus_connection_unregister_object_path(connection.get(), kObjectPath);
      dbus_connection_unregister_object_path(connection.get(), kMenuPath);
      dbus_bus_release_name(connection.get(), serviceName.c_str(), nullptr);
    }
    connection.reset();
  }

  bool initialize() {
    loadIcon();
    if (iconPixels.empty() && !iconPath.empty()) {
      MINILOG_WARN("the tray icon image could not be loaded from '{}'", iconPath);
    }
    DBusError error;
    dbus_error_init(&error);
    connection.reset(dbus_bus_get_private(DBUS_BUS_SESSION, &error));
    if (!connection) {
      if (dbus_error_is_set(&error)) dbus_error_free(&error);
      return false;
    }
    dbus_connection_set_exit_on_disconnect(connection.get(), FALSE);
    static std::atomic<uint32_t> sequence{ 0 };
    serviceName = "org.kde.StatusNotifierItem-" + std::to_string(::getpid()) + "-" +
      std::to_string(sequence.fetch_add(1, std::memory_order_relaxed));
    const int result = dbus_bus_request_name(connection.get(), serviceName.c_str(),
      DBUS_NAME_FLAG_DO_NOT_QUEUE, &error);
    if (result != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) {
      if (dbus_error_is_set(&error)) dbus_error_free(&error);
      return false;
    }
    DBusObjectPathVTable vtable{};
    vtable.message_function = &WaylandTrayIconBackend::handle;
    if (!dbus_connection_register_object_path(connection.get(), kObjectPath, &vtable, this)) {
      return false;
    }
    if (!dbus_connection_register_object_path(connection.get(), kMenuPath, &vtable, this)) {
      return false;
    }
    if (!registerWithWatcher()) return false;
    running.store(true, std::memory_order_release);
    thread = std::thread([this] {
      while (running.load(std::memory_order_acquire)) {
        dbus_connection_read_write_dispatch(connection.get(), 100);
      }
    });
    return true;
  }

  bool setIcon(const std::string_view path) override {
    {
      const std::lock_guard lock(mutex);
      iconPath = std::string(path);
      loadIconLocked();
    }
    emitSignal("NewIcon");
    return true;
  }

  bool setTooltip(const std::string_view text) override {
    {
      const std::lock_guard lock(mutex);
      tooltip = std::string(text);
    }
    emitSignal("NewTitle");
    return true;
  }

  bool setMenu(std::vector<TrayMenuItem> items,
    std::function<void(uint32_t)> handler) override {
    {
      const std::lock_guard lock(mutex);
      menu = std::move(items);
      menuHandler = std::move(handler);
      ++menuRevision;
    }
    emitMenuLayoutUpdated();
    return true;
  }

  void setClickHandler(std::function<void()> handler) override {
    const std::lock_guard lock(mutex);
    clickHandler = std::move(handler);
  }

  void setVisible(const bool visible) override {
    {
      const std::lock_guard lock(mutex);
      status = visible ? "Active" : "Passive";
    }
    emitSignal("NewStatus");
  }

  [[nodiscard]] bool startedSuccessfully() const { return static_cast<bool>(connection); }

 private:
  static DBusHandlerResult handle(DBusConnection* connection, DBusMessage* message, void* data) {
    auto* self = static_cast<WaylandTrayIconBackend*>(data);
    const char* interface = dbus_message_get_interface(message);
    const char* member = dbus_message_get_member(message);
    if (interface == nullptr || member == nullptr) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (std::string_view(interface) == "org.freedesktop.DBus.Properties") {
      if (std::string_view(member) == "Get") {
        return std::string_view(dbus_message_get_path(message)) == kMenuPath
          ? self->handleMenuGet(message) : self->handleGet(message);
      }
      if (std::string_view(member) == "GetAll") {
        return std::string_view(dbus_message_get_path(message)) == kMenuPath
          ? self->handleMenuGetAll(message) : self->handleGetAll(message);
      }
      return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    if (std::string_view(interface) == kMenuInterface) return self->handleMenu(message, member);
    if (std::string_view(interface) != kInterface) return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (std::string_view(member) == "Activate" || std::string_view(member) == "SecondaryActivate" ||
        std::string_view(member) == "ContextMenu") {
      std::function<void()> callback;
      {
        const std::lock_guard lock(self->mutex);
        callback = self->clickHandler;
      }
      if (callback) callback();
      linuxdetail::UniqueDBusMessage reply(dbus_message_new_method_return(message));
      if (reply) {
        dbus_connection_send(connection, reply.get(), nullptr);
      }
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }

  DBusHandlerResult handleMenu(DBusMessage* message, const std::string_view member) {
    if (member == "GetLayout") {
      linuxdetail::UniqueDBusMessage reply(dbus_message_new_method_return(message));
      if (!reply) return DBUS_HANDLER_RESULT_HANDLED;
      DBusMessageIter root;
      dbus_message_iter_init_append(reply.get(), &root);
      const dbus_uint32_t revision = menuRevision;
      dbus_message_iter_append_basic(&root, DBUS_TYPE_UINT32, &revision);
      appendLayout(&root, 0);
      dbus_connection_send(connection.get(), reply.get(), nullptr);
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (member == "GetGroupProperties") {
      linuxdetail::UniqueDBusMessage reply(dbus_message_new_method_return(message));
      if (!reply) return DBUS_HANDLER_RESULT_HANDLED;
      DBusMessageIter root;
      DBusMessageIter array;
      dbus_message_iter_init_append(reply.get(), &root);
      dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "(ia{sv})", &array);
      const std::lock_guard lock(mutex);
      for (std::size_t index = 0; index < menu.size(); ++index) {
        DBusMessageIter entry;
        dbus_message_iter_open_container(&array, DBUS_TYPE_STRUCT, nullptr, &entry);
        const dbus_int32_t id = static_cast<dbus_int32_t>(index + 1);
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_INT32, &id);
        appendMenuProperties(&entry, menu[index]);
        dbus_message_iter_close_container(&array, &entry);
      }
      dbus_message_iter_close_container(&root, &array);
      dbus_connection_send(connection.get(), reply.get(), nullptr);
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (member == "GetProperty") {
      dbus_int32_t id = 0;
      const char* name = nullptr;
      if (!dbus_message_get_args(message, nullptr, DBUS_TYPE_INT32, &id,
            DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID) || name == nullptr) {
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
      }
      linuxdetail::UniqueDBusMessage reply(dbus_message_new_method_return(message));
      if (!reply) return DBUS_HANDLER_RESULT_HANDLED;
      DBusMessageIter root;
      dbus_message_iter_init_append(reply.get(), &root);
      const std::lock_guard lock(mutex);
      const auto* item = itemForId(id);
      appendMenuProperty(&root, item, name);
      dbus_connection_send(connection.get(), reply.get(), nullptr);
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (member == "Event" || member == "EventGroup") {
      if (member == "Event") {
        DBusMessageIter iter;
        dbus_int32_t id = 0;
        const char* event = nullptr;
        if (dbus_message_iter_init(message, &iter) &&
            dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_INT32) {
          dbus_message_iter_get_basic(&iter, &id);
          dbus_message_iter_next(&iter);
          if (dbus_message_iter_get_arg_type(&iter) == DBUS_TYPE_STRING) {
            dbus_message_iter_get_basic(&iter, &event);
          }
        }
        if (event != nullptr && std::string_view(event) == "clicked") {
          std::function<void(uint32_t)> callback;
          uint32_t userItem = 0;
          {
            const std::lock_guard lock(mutex);
            if (const auto* item = itemForId(id); item != nullptr && item->enabled &&
                !item->separator) {
              callback = menuHandler;
              userItem = item->id;
            }
          }
          if (callback) callback(userItem);
        }
      }
      linuxdetail::UniqueDBusMessage reply(dbus_message_new_method_return(message));
      if (reply) {
        dbus_connection_send(connection.get(), reply.get(), nullptr);
      }
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (member == "AboutToShow") {
      linuxdetail::UniqueDBusMessage reply(dbus_message_new_method_return(message));
      if (reply) {
        DBusMessageIter root;
        dbus_message_iter_init_append(reply.get(), &root);
        const dbus_bool_t needed = FALSE;
        dbus_message_iter_append_basic(&root, DBUS_TYPE_BOOLEAN, &needed);
        dbus_connection_send(connection.get(), reply.get(), nullptr);
      }
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    if (member == "AboutToShowGroup") {
      linuxdetail::UniqueDBusMessage reply(dbus_message_new_method_return(message));
      if (reply) {
        DBusMessageIter root;
        dbus_message_iter_init_append(reply.get(), &root);
        for (int index = 0; index < 2; ++index) {
          DBusMessageIter array;
          dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "i", &array);
          dbus_message_iter_close_container(&root, &array);
        }
        dbus_connection_send(connection.get(), reply.get(), nullptr);
      }
      return DBUS_HANDLER_RESULT_HANDLED;
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
  }

  const TrayMenuItem* itemForId(const dbus_int32_t id) const {
    if (id <= 0) return nullptr;
    const auto index = static_cast<std::size_t>(id - 1);
    return index < menu.size() ? &menu[index] : nullptr;
  }

  void appendLayout(DBusMessageIter* value, const dbus_int32_t parent) {
    DBusMessageIter structure;
    dbus_message_iter_open_container(value, DBUS_TYPE_STRUCT, nullptr, &structure);
    dbus_message_iter_append_basic(&structure, DBUS_TYPE_INT32, &parent);
    DBusMessageIter properties;
    dbus_message_iter_open_container(&structure, DBUS_TYPE_ARRAY, "{sv}", &properties);
    dbus_message_iter_close_container(&structure, &properties);
    DBusMessageIter children;
    dbus_message_iter_open_container(&structure, DBUS_TYPE_ARRAY, "v", &children);
    if (parent == 0) {
      const std::lock_guard lock(mutex);
      for (std::size_t index = 0; index < menu.size(); ++index) {
        DBusMessageIter variant;
        dbus_message_iter_open_container(&children, DBUS_TYPE_VARIANT, "(ia{sv}av)", &variant);
        appendLayout(&variant, static_cast<dbus_int32_t>(index + 1));
        dbus_message_iter_close_container(&children, &variant);
      }
    }
    dbus_message_iter_close_container(&structure, &children);
    dbus_message_iter_close_container(value, &structure);
  }

  void appendMenuProperties(DBusMessageIter* value, const TrayMenuItem& item) {
    DBusMessageIter properties;
    dbus_message_iter_open_container(value, DBUS_TYPE_ARRAY, "{sv}", &properties);
    appendStringProperty(&properties, "label", item.label);
    appendBoolProperty(&properties, "enabled", item.enabled);
    appendBoolProperty(&properties, "visible", true);
    appendStringProperty(&properties, "type", item.separator ? "separator" : "standard");
    if (item.checked && !item.separator) {
      appendStringProperty(&properties, "toggle-type", "checkmark");
      DBusMessageIter entry;
      DBusMessageIter variant;
      dbus_message_iter_open_container(&properties, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
      const char* name = "toggle-state";
      dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
      dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "i", &variant);
      const dbus_int32_t state = 1;
      dbus_message_iter_append_basic(&variant, DBUS_TYPE_INT32, &state);
      dbus_message_iter_close_container(&entry, &variant);
      dbus_message_iter_close_container(&properties, &entry);
    }
    dbus_message_iter_close_container(value, &properties);
  }

  static void appendStringProperty(DBusMessageIter* properties, const char* name,
    const std::string& value) {
    DBusMessageIter entry;
    DBusMessageIter variant;
    dbus_message_iter_open_container(properties, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &variant);
    const char* text = value.c_str();
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &text);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(properties, &entry);
  }

  static void appendBoolProperty(DBusMessageIter* properties, const char* name,
    const bool value) {
    DBusMessageIter entry;
    DBusMessageIter variant;
    dbus_message_iter_open_container(properties, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
    dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &name);
    dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "b", &variant);
    const dbus_bool_t text = value ? TRUE : FALSE;
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &text);
    dbus_message_iter_close_container(&entry, &variant);
    dbus_message_iter_close_container(properties, &entry);
  }

  void appendMenuProperty(DBusMessageIter* value, const TrayMenuItem* item,
    const std::string_view name) {
    DBusMessageIter variant;
    if (name == "label") {
      dbus_message_iter_open_container(value, DBUS_TYPE_VARIANT, "s", &variant);
      const char* text = item != nullptr ? item->label.c_str() : "";
      dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &text);
    } else if (name == "enabled") {
      dbus_message_iter_open_container(value, DBUS_TYPE_VARIANT, "b", &variant);
      const dbus_bool_t text = item == nullptr || item->enabled ? TRUE : FALSE;
      dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &text);
    } else if (name == "visible") {
      dbus_message_iter_open_container(value, DBUS_TYPE_VARIANT, "b", &variant);
      const dbus_bool_t text = TRUE;
      dbus_message_iter_append_basic(&variant, DBUS_TYPE_BOOLEAN, &text);
    } else {
      dbus_message_iter_open_container(value, DBUS_TYPE_VARIANT, "s", &variant);
      const char* text = item != nullptr && item->separator ? "separator" : "standard";
      dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &text);
    }
    dbus_message_iter_close_container(value, &variant);
  }

  DBusHandlerResult handleMenuGet(DBusMessage* message) {
    const char* interface = nullptr;
    const char* property = nullptr;
    if (!dbus_message_get_args(message, nullptr, DBUS_TYPE_STRING, &interface,
          DBUS_TYPE_STRING, &property, DBUS_TYPE_INVALID) || property == nullptr) {
      return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    linuxdetail::UniqueDBusMessage reply(dbus_message_new_method_return(message));
    if (!reply) return DBUS_HANDLER_RESULT_HANDLED;
    DBusMessageIter root;
    dbus_message_iter_init_append(reply.get(), &root);
    DBusMessageIter variant;
    if (std::string_view(property) == "Version") {
      dbus_message_iter_open_container(&root, DBUS_TYPE_VARIANT, "u", &variant);
      const dbus_uint32_t version = 3;
      dbus_message_iter_append_basic(&variant, DBUS_TYPE_UINT32, &version);
    } else if (std::string_view(property) == "TextDirection") {
      dbus_message_iter_open_container(&root, DBUS_TYPE_VARIANT, "s", &variant);
      const char* text = "ltr";
      dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &text);
    } else if (std::string_view(property) == "Status") {
      dbus_message_iter_open_container(&root, DBUS_TYPE_VARIANT, "s", &variant);
      const char* text = "normal";
      dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &text);
    } else {
      dbus_message_iter_open_container(&root, DBUS_TYPE_VARIANT, "as", &variant);
    }
    dbus_message_iter_close_container(&root, &variant);
    dbus_connection_send(connection.get(), reply.get(), nullptr);
    return DBUS_HANDLER_RESULT_HANDLED;
  }

  DBusHandlerResult handleMenuGetAll(DBusMessage* message) {
    linuxdetail::UniqueDBusMessage reply(dbus_message_new_method_return(message));
    if (!reply) return DBUS_HANDLER_RESULT_HANDLED;
    DBusMessageIter root;
    DBusMessageIter dict;
    dbus_message_iter_init_append(reply.get(), &root);
    dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &dict);
    for (const char* property: { "Version", "TextDirection", "Status", "IconThemePath" }) {
      DBusMessageIter entry;
      DBusMessageIter value;
      dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
      dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &property);
      if (std::string_view(property) == "Version") {
        dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "u", &value);
        const dbus_uint32_t version = 3;
        dbus_message_iter_append_basic(&value, DBUS_TYPE_UINT32, &version);
      } else if (std::string_view(property) == "TextDirection") {
        dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &value);
        const char* text = "ltr";
        dbus_message_iter_append_basic(&value, DBUS_TYPE_STRING, &text);
      } else if (std::string_view(property) == "Status") {
        dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &value);
        const char* text = "normal";
        dbus_message_iter_append_basic(&value, DBUS_TYPE_STRING, &text);
      } else {
        dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "as", &value);
      }
      dbus_message_iter_close_container(&entry, &value);
      dbus_message_iter_close_container(&dict, &entry);
    }
    dbus_message_iter_close_container(&root, &dict);
    dbus_connection_send(connection.get(), reply.get(), nullptr);
    return DBUS_HANDLER_RESULT_HANDLED;
  }
  DBusHandlerResult handleGet(DBusMessage* message) {
    const char* interface = nullptr;
    const char* property = nullptr;
    if (!dbus_message_get_args(message, nullptr, DBUS_TYPE_STRING, &interface,
          DBUS_TYPE_STRING, &property, DBUS_TYPE_INVALID) || interface == nullptr ||
        property == nullptr) {
      return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    linuxdetail::UniqueDBusMessage reply(dbus_message_new_method_return(message));
    if (!reply) return DBUS_HANDLER_RESULT_HANDLED;
    DBusMessageIter root;
    dbus_message_iter_init_append(reply.get(), &root);
    appendProperty(&root, property);
    dbus_connection_send(connection.get(), reply.get(), nullptr);
    return DBUS_HANDLER_RESULT_HANDLED;
  }

  DBusHandlerResult handleGetAll(DBusMessage* message) {
    linuxdetail::UniqueDBusMessage reply(dbus_message_new_method_return(message));
    if (!reply) return DBUS_HANDLER_RESULT_HANDLED;
    DBusMessageIter root;
    DBusMessageIter dict;
    dbus_message_iter_init_append(reply.get(), &root);
    dbus_message_iter_open_container(&root, DBUS_TYPE_ARRAY, "{sv}", &dict);
    for (const char* property: { "Category", "Id", "Title", "Status", "IconName", "IconPixmap",
           "ToolTip", "ItemIsMenu", "Menu" }) {
      DBusMessageIter entry;
      DBusMessageIter value;
      dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
      dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &property);
      dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, propertyVariant(property),
        &value);
      appendPropertyValue(&value, property);
      dbus_message_iter_close_container(&entry, &value);
      dbus_message_iter_close_container(&dict, &entry);
    }
    dbus_message_iter_close_container(&root, &dict);
    dbus_connection_send(connection.get(), reply.get(), nullptr);
    return DBUS_HANDLER_RESULT_HANDLED;
  }

  static const char* propertyVariant(const std::string_view property) {
    if (property == "IconPixmap") return "a(iiay)";
    if (property == "ToolTip") return "(sa(iiay)ss)";
    if (property == "ItemIsMenu") return "b";
    if (property == "Menu") return "o";
    return "s";
  }

  void appendProperty(DBusMessageIter* root, const std::string_view property) {
    DBusMessageIter variant;
    dbus_message_iter_open_container(root, DBUS_TYPE_VARIANT, propertyVariant(property), &variant);
    appendPropertyValue(&variant, property);
    dbus_message_iter_close_container(root, &variant);
  }

  void appendPropertyValue(DBusMessageIter* value, const std::string_view property) {
    const std::lock_guard lock(mutex);
    if (property == "Category") {
      const char* text = "ApplicationStatus";
      dbus_message_iter_append_basic(value, DBUS_TYPE_STRING, &text);
    } else if (property == "Id") {
      const char* text = "coral";
      dbus_message_iter_append_basic(value, DBUS_TYPE_STRING, &text);
    } else if (property == "Title") {
      const char* text = tooltip.c_str();
      dbus_message_iter_append_basic(value, DBUS_TYPE_STRING, &text);
    } else if (property == "Status") {
      const char* text = status.c_str();
      dbus_message_iter_append_basic(value, DBUS_TYPE_STRING, &text);
    } else if (property == "IconName") {
      const char* text = "";
      dbus_message_iter_append_basic(value, DBUS_TYPE_STRING, &text);
    } else if (property == "IconPixmap") {
      appendIconPixmap(value);
    } else if (property == "ToolTip") {
      appendToolTip(value);
    } else if (property == "ItemIsMenu") {
      const dbus_bool_t itemIsMenu = menu.empty() ? FALSE : TRUE;
      dbus_message_iter_append_basic(value, DBUS_TYPE_BOOLEAN, &itemIsMenu);
    } else if (property == "Menu") {
      const char* path = menu.empty() ? "/NO_DBUSMENU" : kMenuPath;
      dbus_message_iter_append_basic(value, DBUS_TYPE_OBJECT_PATH, &path);
    }
  }

  void appendIconPixmap(DBusMessageIter* value) {
    DBusMessageIter array;
    DBusMessageIter item;
    dbus_message_iter_open_container(value, DBUS_TYPE_ARRAY, "(iiay)", &array);
    if (!iconPixels.empty()) {
      dbus_message_iter_open_container(&array, DBUS_TYPE_STRUCT, nullptr, &item);
      const dbus_int32_t width = kIconSize;
      const dbus_int32_t height = kIconSize;
      dbus_message_iter_append_basic(&item, DBUS_TYPE_INT32, &width);
      dbus_message_iter_append_basic(&item, DBUS_TYPE_INT32, &height);
      DBusMessageIter bytes;
      dbus_message_iter_open_container(&item, DBUS_TYPE_ARRAY, "y", &bytes);
      for (const uint32_t pixel: iconPixels) {
        const uint8_t argb[4] = {
          static_cast<uint8_t>((pixel >> 24) & 0xFFu),
          static_cast<uint8_t>((pixel >> 16) & 0xFFu),
          static_cast<uint8_t>((pixel >> 8) & 0xFFu),
          static_cast<uint8_t>(pixel & 0xFFu),
        };
        for (const uint8_t byte: argb) {
          dbus_message_iter_append_basic(&bytes, DBUS_TYPE_BYTE, &byte);
        }
      }
      dbus_message_iter_close_container(&item, &bytes);
      dbus_message_iter_close_container(&array, &item);
    }
    dbus_message_iter_close_container(value, &array);
  }

  void appendToolTip(DBusMessageIter* value) {
    DBusMessageIter item;
    dbus_message_iter_open_container(value, DBUS_TYPE_STRUCT, nullptr, &item);
    const char* icon = "";
    dbus_message_iter_append_basic(&item, DBUS_TYPE_STRING, &icon);
    DBusMessageIter pixmaps;
    dbus_message_iter_open_container(&item, DBUS_TYPE_ARRAY, "(iiay)", &pixmaps);
    dbus_message_iter_close_container(&item, &pixmaps);
    const char* title = tooltip.c_str();
    const char* body = "";
    dbus_message_iter_append_basic(&item, DBUS_TYPE_STRING, &title);
    dbus_message_iter_append_basic(&item, DBUS_TYPE_STRING, &body);
    dbus_message_iter_close_container(value, &item);
  }

  bool registerWithWatcher() {
    linuxdetail::UniqueDBusMessage call(dbus_message_new_method_call("org.kde.StatusNotifierWatcher",
      "/StatusNotifierWatcher", "org.kde.StatusNotifierWatcher", "RegisterStatusNotifierItem"));
    if (!call) return false;
    const char* service = serviceName.c_str();
    dbus_message_append_args(call.get(), DBUS_TYPE_STRING, &service, DBUS_TYPE_INVALID);
    linuxdetail::UniqueDBusMessage reply(dbus_connection_send_with_reply_and_block(connection.get(),
      call.get(), 1000, nullptr));
    return static_cast<bool>(reply);
  }

  void emitMenuLayoutUpdated() {
    if (!connection) return;
    linuxdetail::UniqueDBusMessage signal(dbus_message_new_signal(kMenuPath, kMenuInterface,
      "LayoutUpdated"));
    if (!signal) return;
    dbus_uint32_t revision = 0;
    {
      const std::lock_guard lock(mutex);
      revision = menuRevision;
    }
    const dbus_int32_t parent = 0;
    dbus_message_append_args(signal.get(), DBUS_TYPE_UINT32, &revision, DBUS_TYPE_INT32, &parent,
      DBUS_TYPE_INVALID);
    dbus_connection_send(connection.get(), signal.get(), nullptr);
    dbus_connection_flush(connection.get());
  }

  void emitSignal(const char* name) {
    if (!connection) return;
    linuxdetail::UniqueDBusMessage signal(dbus_message_new_signal(kObjectPath, kInterface, name));
    if (!signal) return;
    dbus_connection_send(connection.get(), signal.get(), nullptr);
    dbus_connection_flush(connection.get());
  }

  void loadIcon() {
    const std::lock_guard lock(mutex);
    loadIconLocked();
  }

  void loadIconLocked() {
    iconPixels.clear();
    const graphics::Image image = loadImage(iconPath);
    if (image.isEmpty()) return;
    const graphics::Pixmap source = image.makePixmap();
    iconPixels.resize(kIconSize * kIconSize);
    for (int y = 0; y < kIconSize; ++y) {
      for (int x = 0; x < kIconSize; ++x) {
        const int sx = std::min(image.width() - 1, x * image.width() / kIconSize);
        const int sy = std::min(image.height() - 1, y * image.height() / kIconSize);
        iconPixels[static_cast<size_t>(y * kIconSize + x)] = source.getPixelARGB32(sx, sy);
      }
    }
  }

  linuxdetail::UniqueDBusConnection connection;
  std::string serviceName;
  std::string iconPath;
  std::string tooltip;
  std::string status = "Active";
  dbus_uint32_t menuRevision = 0;
  std::vector<uint32_t> iconPixels;
  std::vector<TrayMenuItem> menu;
  std::function<void(uint32_t)> menuHandler;
  std::function<void()> clickHandler;
  std::thread thread;
  std::atomic<bool> running{ false };
  std::mutex mutex;
};

std::unique_ptr<TrayIconBackend> createWaylandTrayIconBackend(const std::string_view iconPath,
  const std::string_view tooltip) {
  auto backend = std::make_unique<WaylandTrayIconBackend>(std::string(iconPath),
    std::string(tooltip));
  if (!backend->initialize()) return nullptr;
  return backend;
}

} // namespace coral::ui::detail
