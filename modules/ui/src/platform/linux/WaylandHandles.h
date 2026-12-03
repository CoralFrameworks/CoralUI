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

#ifndef CORAL_UI_PLATFORM_LINUX_WAYLANDHANDLES_H
#define CORAL_UI_PLATFORM_LINUX_WAYLANDHANDLES_H

#include <wayland-client.h>

#include <utility>

namespace coral::ui::linuxdetail {

/** Owns a Wayland display connection; the destructor calls `wl_display_disconnect`. */
class UniqueWaylandDisplay {
 public:
  UniqueWaylandDisplay() = default;
  explicit UniqueWaylandDisplay(wl_display* display) noexcept : mValue(display) {}
  ~UniqueWaylandDisplay() {
    reset();
  }
  UniqueWaylandDisplay(const UniqueWaylandDisplay&) = delete;
  UniqueWaylandDisplay& operator=(const UniqueWaylandDisplay&) = delete;
  UniqueWaylandDisplay(UniqueWaylandDisplay&& other) noexcept : mValue(other.release()) {}
  UniqueWaylandDisplay& operator=(UniqueWaylandDisplay&& other) noexcept {
    if (this != &other) reset(other.release());
    return *this;
  }

  [[nodiscard]] wl_display* get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue != nullptr;
  }

  void reset(wl_display* display = nullptr) noexcept {
    if (mValue != nullptr && mValue != display) wl_display_disconnect(mValue);
    mValue = display;
  }

  [[nodiscard]] wl_display* release() noexcept {
    wl_display* value = mValue;
    mValue = nullptr;
    return value;
  }

 private:
  wl_display* mValue = nullptr;
};

} // namespace coral::ui::linuxdetail

#endif // CORAL_UI_PLATFORM_LINUX_WAYLANDHANDLES_H
