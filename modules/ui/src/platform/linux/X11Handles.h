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
#include <X11/Xutil.h>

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

  /** Rebinds the wrapper to @p display, for a window created from a display it did not know about. */
  void reset(Display* display, const Window window = None) noexcept {
    if (mValue != None && mValue != window && mDisplay != nullptr) {
      XDestroyWindow(mDisplay, mValue);
    }
    mDisplay = display;
    mValue = window;
  }

 private:
  Display* mDisplay = nullptr;
  Window mValue = None;
};

/**
 * Owns an XImage. `XDestroyImage` also frees the pixel buffer the image points at, which is why
 * `XCreateImage` with a null data pointer is only safe when the image is destroyed exactly once.
 */
class UniqueX11Image {
 public:
  UniqueX11Image() = default;
  explicit UniqueX11Image(XImage* image) noexcept : mValue(image) {}
  ~UniqueX11Image() {
    reset();
  }
  UniqueX11Image(const UniqueX11Image&) = delete;
  UniqueX11Image& operator=(const UniqueX11Image&) = delete;

  [[nodiscard]] XImage* get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue != nullptr;
  }

  void reset(XImage* image = nullptr) noexcept {
    if (mValue != nullptr && mValue != image) XDestroyImage(mValue);
    mValue = image;
  }

 private:
  XImage* mValue = nullptr;
};

/** Owns an X11 pixmap; releasing it needs the Display it was created on, like `UniqueX11Window`. */
class UniqueX11Pixmap {
 public:
  UniqueX11Pixmap() = default;
  UniqueX11Pixmap(Display* display, const Pixmap value) noexcept
      : mDisplay(display), mValue(value) {}
  ~UniqueX11Pixmap() {
    reset();
  }
  UniqueX11Pixmap(const UniqueX11Pixmap&) = delete;
  UniqueX11Pixmap& operator=(const UniqueX11Pixmap&) = delete;

  [[nodiscard]] Pixmap get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue != None;
  }

  void reset(const Pixmap value = None) noexcept {
    if (mValue != None && mValue != value && mDisplay != nullptr) XFreePixmap(mDisplay, mValue);
    mValue = value;
  }

 private:
  Display* mDisplay = nullptr;
  Pixmap mValue = None;
};

/** Owns an X11 graphics context; releasing it needs the Display it was created on. */
class UniqueX11Gc {
 public:
  UniqueX11Gc() = default;
  UniqueX11Gc(Display* display, const GC value) noexcept : mDisplay(display), mValue(value) {}
  ~UniqueX11Gc() {
    reset();
  }
  UniqueX11Gc(const UniqueX11Gc&) = delete;
  UniqueX11Gc& operator=(const UniqueX11Gc&) = delete;

  [[nodiscard]] GC get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue != nullptr;
  }

  void reset(GC value = nullptr) noexcept {
    if (mValue != nullptr && mValue != value && mDisplay != nullptr) XFreeGC(mDisplay, mValue);
    mValue = value;
  }

 private:
  Display* mDisplay = nullptr;
  GC mValue = nullptr;
};

/**
 * Owns an X input method (`XOpenIM`); `XCloseIM` on destruction.
 *
 * An input context is created from it and must be destroyed first, which the member order of the
 * owner has to express: declare the method before the context.
 */
class UniqueX11InputMethod {
 public:
  UniqueX11InputMethod() = default;
  explicit UniqueX11InputMethod(XIM value) noexcept : mValue(value) {}
  ~UniqueX11InputMethod() {
    reset();
  }
  UniqueX11InputMethod(const UniqueX11InputMethod&) = delete;
  UniqueX11InputMethod& operator=(const UniqueX11InputMethod&) = delete;

  [[nodiscard]] XIM get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue != nullptr;
  }

  void reset(XIM value = nullptr) noexcept {
    if (mValue != nullptr && mValue != value) XCloseIM(mValue);
    mValue = value;
  }

  [[nodiscard]] XIM release() noexcept {
    XIM value = mValue;
    mValue = nullptr;
    return value;
  }

 private:
  XIM mValue = nullptr;
};

/** Owns an X input context (`XCreateIC`); `XDestroyIC` on destruction. */
class UniqueX11InputContext {
 public:
  UniqueX11InputContext() = default;
  explicit UniqueX11InputContext(XIC value) noexcept : mValue(value) {}
  ~UniqueX11InputContext() {
    reset();
  }
  UniqueX11InputContext(const UniqueX11InputContext&) = delete;
  UniqueX11InputContext& operator=(const UniqueX11InputContext&) = delete;

  [[nodiscard]] XIC get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue != nullptr;
  }

  void reset(XIC value = nullptr) noexcept {
    if (mValue != nullptr && mValue != value) XDestroyIC(mValue);
    mValue = value;
  }

 private:
  XIC mValue = nullptr;
};
} // namespace coral::ui::linuxdetail

#endif // CORAL_UI_PLATFORM_LINUX_X11HANDLES_H
