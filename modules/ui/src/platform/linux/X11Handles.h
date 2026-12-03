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

#ifndef CORAL_UI_PLATFORM_LINUX_X11HANDLES_H
#define CORAL_UI_PLATFORM_LINUX_X11HANDLES_H

#include <X11/Xlib.h>

#include <utility>

namespace coral::ui::linuxdetail {

/** Owns an X11 `Display`; the destructor calls `XCloseDisplay`. */
class UniqueX11Display {
 public:
  UniqueX11Display() = default;
  explicit UniqueX11Display(Display* display) noexcept : mValue(display) {}
  ~UniqueX11Display() {
    reset();
  }
  UniqueX11Display(const UniqueX11Display&) = delete;
  UniqueX11Display& operator=(const UniqueX11Display&) = delete;
  UniqueX11Display(UniqueX11Display&& other) noexcept : mValue(other.release()) {}
  UniqueX11Display& operator=(UniqueX11Display&& other) noexcept {
    if (this != &other) reset(other.release());
    return *this;
  }

  [[nodiscard]] Display* get() const noexcept {
    return mValue;
  }
  [[nodiscard]] Display* operator->() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue != nullptr;
  }

  void reset(Display* display = nullptr) noexcept {
    if (mValue != nullptr && mValue != display) XCloseDisplay(mValue);
    mValue = display;
  }

  [[nodiscard]] Display* release() noexcept {
    Display* value = mValue;
    mValue = nullptr;
    return value;
  }

 private:
  Display* mValue = nullptr;
};

/**
 * Owns an X11 window: destroying it needs the Display it was created on, so the wrapper carries
 * both and refuses to act once the display is gone.
 */
class UniqueX11Window {
 public:
  UniqueX11Window() = default;
  UniqueX11Window(Display* display, const Window window) noexcept
      : mDisplay(display), mValue(window) {}
  ~UniqueX11Window() {
    reset();
  }
  UniqueX11Window(const UniqueX11Window&) = delete;
  UniqueX11Window& operator=(const UniqueX11Window&) = delete;

  [[nodiscard]] Window get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue != None;
  }

  void reset(const Window window = None) noexcept {
    if (mValue != None && mValue != window && mDisplay != nullptr) {
      XDestroyWindow(mDisplay, mValue);
    }
    mValue = window;
  }

 private:
  Display* mDisplay = nullptr;
  Window mValue = None;
};

} // namespace coral::ui::linuxdetail

#endif // CORAL_UI_PLATFORM_LINUX_X11HANDLES_H
