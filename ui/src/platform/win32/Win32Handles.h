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

#ifndef CORAL_UI_PLATFORM_WIN32_WIN32HANDLES_H
#define CORAL_UI_PLATFORM_WIN32_WIN32HANDLES_H

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// CoTaskMemFree: WIN32_LEAN_AND_MEAN keeps objbase out of windows.h.
#include <objbase.h>

#include <utility>

namespace coral::ui::win32detail {

/**
 * One Win32 resource kind: the handle type, its "nothing held" value and the single call that
 * releases it.
 *
 * Keeping the release call in a traits struct is what lets one wrapper cover handles, GDI objects,
 * icons, menus, accelerator tables, registry keys, global memory and device contexts without a
 * class per kind.
 */
struct HandleTraits {
  using Type = HANDLE;
  static constexpr Type invalid() noexcept {
    return nullptr;
  }
  static bool valid(const Type value) noexcept {
    return value != nullptr && value != INVALID_HANDLE_VALUE;
  }
  static void destroy(const Type value) noexcept {
    CloseHandle(value);
  }
};

struct IconTraits {
  using Type = HICON;
  static constexpr Type invalid() noexcept {
    return nullptr;
  }
  static bool valid(const Type value) noexcept {
    return value != nullptr;
  }
  static void destroy(const Type value) noexcept {
    DestroyIcon(value);
  }
};

struct MenuTraits {
  using Type = HMENU;
  static constexpr Type invalid() noexcept {
    return nullptr;
  }
  static bool valid(const Type value) noexcept {
    return value != nullptr;
  }
  static void destroy(const Type value) noexcept {
    DestroyMenu(value);
  }
};

struct AcceleratorTraits {
  using Type = HACCEL;
  static constexpr Type invalid() noexcept {
    return nullptr;
  }
  static bool valid(const Type value) noexcept {
    return value != nullptr;
  }
  static void destroy(const Type value) noexcept {
    DestroyAcceleratorTable(value);
  }
};

struct GdiObjectTraits {
  using Type = HGDIOBJ;
  static constexpr Type invalid() noexcept {
    return nullptr;
  }
  static bool valid(const Type value) noexcept {
    return value != nullptr;
  }
  static void destroy(const Type value) noexcept {
    DeleteObject(value);
  }
};

struct GlobalMemoryTraits {
  using Type = HGLOBAL;
  static constexpr Type invalid() noexcept {
    return nullptr;
  }
  static bool valid(const Type value) noexcept {
    return value != nullptr;
  }
  static void destroy(const Type value) noexcept {
    GlobalFree(value);
  }
};

struct RegistryKeyTraits {
  using Type = HKEY;
  static constexpr Type invalid() noexcept {
    return nullptr;
  }
  static bool valid(const Type value) noexcept {
    return value != nullptr;
  }
  static void destroy(const Type value) noexcept {
    RegCloseKey(value);
  }
};

struct ScreenDcTraits {
  using Type = HDC;
  static constexpr Type invalid() noexcept {
    return nullptr;
  }
  static bool valid(const Type value) noexcept {
    return value != nullptr;
  }
  static void destroy(const Type value) noexcept {
    ReleaseDC(nullptr, value);
  }
};

struct ComMemoryTraits {
  using Type = void*;
  static constexpr Type invalid() noexcept {
    return nullptr;
  }
  static bool valid(const Type value) noexcept {
    return value != nullptr;
  }
  static void destroy(const Type value) noexcept {
    CoTaskMemFree(value);
  }
};
/**
 * Owns one Win32 resource and releases it exactly once.
 *
 * Move-only: a copy would release the same handle twice. `release()` hands ownership to a caller
 * that transfers it elsewhere (the clipboard, a window message), `reset()` swaps in a new handle and
 * releases the old one, and the destructor releases whatever is still held -- so an early `return`
 * between acquiring and using the resource cannot leak it.
 */
template <class Traits>
class Unique final {
 public:
  using Value = typename Traits::Type;

  Unique() = default;
  explicit Unique(const Value value) noexcept : mValue(value) {}
  ~Unique() {
    reset();
  }
  Unique(const Unique&) = delete;
  Unique& operator=(const Unique&) = delete;
  Unique(Unique&& other) noexcept : mValue(other.release()) {}
  Unique& operator=(Unique&& other) noexcept {
    if (this != &other) reset(other.release());
    return *this;
  }

  [[nodiscard]] Value get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return Traits::valid(mValue);
  }

  void reset(const Value value = Traits::invalid()) noexcept {
    if (Traits::valid(mValue) && mValue != value) Traits::destroy(mValue);
    mValue = value;
  }

  Value release() noexcept {
    const Value value = mValue;
    mValue = Traits::invalid();
    return value;
  }

 private:
  Value mValue = Traits::invalid();
};

using UniqueKernelHandle = Unique<HandleTraits>;
using UniqueIcon = Unique<IconTraits>;
using UniqueMenu = Unique<MenuTraits>;
using UniqueAccelerator = Unique<AcceleratorTraits>;
using UniqueGdiObject = Unique<GdiObjectTraits>;
using UniqueGlobalMemory = Unique<GlobalMemoryTraits>;
using UniqueRegistryKey = Unique<RegistryKeyTraits>;
using UniqueScreenDc = Unique<ScreenDcTraits>;
/** Owns a COM task allocation (CoTaskMemAlloc); CoTaskMemFree on destruction. */
using UniqueComMemory = Unique<ComMemoryTraits>;

/**
 * A DC borrowed from a window: releasing it needs the window it came from, so it carries both.
 *
 * The DC must be released before the window is destroyed; call `reset()` explicitly in that order
 * (a member would otherwise release after `DestroyWindow`, which Win32 rejects).
 */
class UniqueWindowDc final {
 public:
  UniqueWindowDc() = default;
  UniqueWindowDc(const HWND window, const HDC dc) noexcept : mWindow(window), mValue(dc) {}
  ~UniqueWindowDc() {
    reset();
  }
  UniqueWindowDc(const UniqueWindowDc&) = delete;
  UniqueWindowDc& operator=(const UniqueWindowDc&) = delete;

  [[nodiscard]] HDC get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue != nullptr;
  }

  void reset(const HDC value = nullptr) noexcept {
    if (mValue != nullptr && mValue != value) ReleaseDC(mWindow, mValue);
    mValue = value;
  }

 private:
  HWND mWindow = nullptr;
  HDC mValue = nullptr;
};

} // namespace coral::ui::win32detail

#endif // CORAL_UI_PLATFORM_WIN32_WIN32HANDLES_H
