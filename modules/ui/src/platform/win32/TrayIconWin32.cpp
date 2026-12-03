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

#include <ui/TrayIcon.h>

#include "Win32Handles.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <iterator>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coral::ui {

namespace {

constexpr const wchar_t* kTrayWindowClass = L"CoralUiTrayIcon";
constexpr UINT kTrayMessage = WM_APP + 0x61;
constexpr UINT kTrayId = 1;

std::wstring utf16(const std::string_view text) {
  if (text.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
    static_cast<int>(text.size()), nullptr, 0);
  if (length <= 0) return {};
  std::wstring result(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), length);
  return result;
}

HICON loadTrayIcon(const std::string_view path) {
  if (path.empty()) return LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
  const std::wstring wide = utf16(path);
  return static_cast<HICON>(LoadImageW(nullptr, wide.c_str(), IMAGE_ICON, 0, 0,
    LR_LOADFROMFILE | LR_DEFAULTSIZE));
}

} // namespace

struct TrayIcon::Impl {
  HWND window = nullptr;
  NOTIFYICONDATAW data{};
  /** Owns an icon loaded from a file; the shared system icon below must not be destroyed. */
  win32detail::UniqueIcon ownedIcon;
  HICON sharedIcon = nullptr;
  bool visible = false;
  HMENU menu = nullptr;
  std::unordered_map<UINT, uint32_t> menuIds;
  std::function<void(uint32_t)> menuHandler;
  std::function<void()> clickHandler;

  ~Impl() {
    if (visible && window != nullptr) Shell_NotifyIconW(NIM_DELETE, &data);
    if (menu != nullptr) DestroyMenu(menu);
    // `ownedIcon` releases itself after this body; the shared icon was never ours.
    if (window != nullptr) DestroyWindow(window);
  }

  static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self == nullptr) return DefWindowProcW(hwnd, message, wParam, lParam);
    if (message == kTrayMessage) {
      switch (LOWORD(lParam)) {
        case WM_LBUTTONUP:
        case NIN_SELECT:
        case NIN_KEYSELECT:
          if (self->clickHandler) self->clickHandler();
          return 0;
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
          self->showMenu();
          return 0;
        default:
          return 0;
      }
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
  }

  void showMenu() {
    if (menu == nullptr) return;
    POINT point{};
    GetCursorPos(&point);
    SetForegroundWindow(window);
    const UINT command = TrackPopupMenuEx(menu,
      TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
      point.x, point.y, window, nullptr);
    PostMessageW(window, WM_NULL, 0, 0);
    if (command != 0 && menuHandler) {
      const auto found = menuIds.find(command);
      if (found != menuIds.end()) menuHandler(found->second);
    }
  }

  bool createWindow() {
    static std::once_flag once;
    std::call_once(once, [] {
      WNDCLASSEXW description{};
      description.cbSize = sizeof(description);
      description.lpfnWndProc = &Impl::windowProc;
      description.hInstance = GetModuleHandleW(nullptr);
      description.lpszClassName = kTrayWindowClass;
      RegisterClassExW(&description);
    });
    window = CreateWindowExW(0, kTrayWindowClass, L"", WS_OVERLAPPED, 0, 0, 0, 0, nullptr,
      nullptr, GetModuleHandleW(nullptr), nullptr);
    if (window == nullptr) return false;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    data.cbSize = sizeof(data);
    data.hWnd = window;
    data.uID = kTrayId;
    data.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    data.uCallbackMessage = kTrayMessage;
    return true;
  }

  bool add() {
    if (visible) return true;
    if (window == nullptr) return false;
    data.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    if (Shell_NotifyIconW(NIM_ADD, &data) == FALSE) return false;
    visible = true;
    data.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &data);
    return true;
  }

  void update(const UINT flags) {
    if (!visible) return;
    data.uFlags = flags;
    Shell_NotifyIconW(NIM_MODIFY, &data);
  }
};

TrayIcon::TrayIcon(std::unique_ptr<Impl> impl) : mImpl(std::move(impl)) {}

TrayIcon::~TrayIcon() = default;

std::unique_ptr<TrayIcon> TrayIcon::create(const std::string_view iconPath,
    const std::string_view tooltip) {
  auto impl = std::make_unique<Impl>();
  if (!impl->createWindow()) return nullptr;
  const HICON loaded = loadTrayIcon(iconPath);
  if (loaded == nullptr) return nullptr;
  // An icon loaded from a file is ours to destroy; the fallback is the process-wide system icon.
  if (iconPath.empty()) {
    impl->sharedIcon = loaded;
  } else {
    impl->ownedIcon.reset(loaded);
  }
  impl->data.hIcon = loaded;
  const std::wstring tip = utf16(tooltip);
  wcsncpy_s(impl->data.szTip, tip.c_str(), _TRUNCATE);
  if (!impl->add()) return nullptr;
  return std::unique_ptr<TrayIcon>(new TrayIcon(std::move(impl)));
}

bool TrayIcon::setIcon(const std::string_view iconPath) {
  if (mImpl == nullptr) return false;
  const HICON loaded = loadTrayIcon(iconPath);
  if (loaded == nullptr) return false;
  if (iconPath.empty()) {
    mImpl->ownedIcon.reset();
    mImpl->sharedIcon = loaded;
  } else {
    mImpl->sharedIcon = nullptr;
    mImpl->ownedIcon.reset(loaded);
  }
  mImpl->data.hIcon = loaded;
  mImpl->update(NIF_ICON);
  return true;
}

bool TrayIcon::setTooltip(const std::string_view tooltip) {
  if (mImpl == nullptr) return false;
  const std::wstring tip = utf16(tooltip);
  wcsncpy_s(mImpl->data.szTip, tip.c_str(), _TRUNCATE);
  mImpl->update(NIF_TIP);
  return true;
}

bool TrayIcon::setMenu(std::vector<TrayMenuItem> items,
    std::function<void(uint32_t)> handler) {
  if (mImpl == nullptr) return false;
  if (mImpl->menu != nullptr) {
    DestroyMenu(mImpl->menu);
    mImpl->menu = nullptr;
  }
  mImpl->menuIds.clear();
  mImpl->menuHandler = std::move(handler);
  if (items.empty()) return true;
  mImpl->menu = CreatePopupMenu();
  if (mImpl->menu == nullptr) return false;
  UINT nextId = 30000;
  for (const TrayMenuItem& item: items) {
    if (item.separator) {
      AppendMenuW(mImpl->menu, MF_SEPARATOR, 0, nullptr);
      continue;
    }
    if (item.label.empty()) continue;
    const UINT id = nextId++;
    mImpl->menuIds.emplace(id, item.id);
    UINT flags = MF_STRING;
    if (!item.enabled) flags |= MF_GRAYED;
    if (item.checked) flags |= MF_CHECKED;
    AppendMenuW(mImpl->menu, flags, id, utf16(item.label).c_str());
  }
  return true;
}

void TrayIcon::setClickHandler(std::function<void()> handler) {
  if (mImpl != nullptr) mImpl->clickHandler = std::move(handler);
}

void TrayIcon::setVisible(const bool visible) {
  if (mImpl == nullptr) return;
  if (visible) {
    mImpl->add();
  } else if (mImpl->visible) {
    Shell_NotifyIconW(NIM_DELETE, &mImpl->data);
    mImpl->visible = false;
  }
}

} // namespace coral::ui
