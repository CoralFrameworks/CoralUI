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

/**
 * @file NotificationWin32.cpp
 *
 * Windows notifications through the notification-area API. The notifier owns one hidden message
 * window and one NOTIFYICONDATA entry for the process lifetime; the destructor removes the icon and
 * destroys the window, so a shutdown or a failed initialisation leaves no tray residue.
 *
 * This is the notification-area route rather than a WinRT toast because an unpackaged desktop app
 * needs a registered AppUserModelID + Start-menu shortcut for ToastNotificationManager. The tray
 * path works for any desktop process and still appears in the Windows notification surface.
 */

#include <coral/ui/Notification.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <objbase.h>

#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.UI.Notifications.h>

#include <algorithm>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

namespace coral::ui {

namespace {

constexpr const wchar_t* kNotifierClass = L"CoralUiNotificationWindow";
constexpr UINT kNotifierMessage = WM_APP + 0x51;
constexpr UINT kNotifierId = 1;

std::mutex gActivationMutex;
NotificationActivationHandler gActivationHandler;

std::wstring utf16(const std::string_view text) {
  if (text.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
    static_cast<int>(text.size()), nullptr, 0);
  if (length <= 0) return {};
  std::wstring result(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), length);
  return result;
}

void copyText(wchar_t* destination, const size_t capacity, const std::wstring& text) {
  if (capacity == 0) return;
  const size_t length = std::min(text.size(), capacity - 1);
  std::copy_n(text.data(), length, destination);
  destination[length] = L'\0';
}

/** Process-wide notification-area owner. */
class TrayNotifier final {
 public:
  TrayNotifier() {
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = &TrayNotifier::windowProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = kNotifierClass;
    if (RegisterClassExW(&windowClass) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
    mWindow = CreateWindowExW(0, kNotifierClass, L"", WS_OVERLAPPED, 0, 0, 0, 0, nullptr,
      nullptr, instance, nullptr);
    if (mWindow == nullptr) return;
    SetWindowLongPtrW(mWindow, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    mData.cbSize = sizeof(mData);
    mData.hWnd = mWindow;
    mData.uID = kNotifierId;
    mData.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    mData.uCallbackMessage = kNotifierMessage;
    mData.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32516)); // IDI_INFORMATION
  }

  ~TrayNotifier() {
    if (mWindow != nullptr) {
      if (mInstalled) Shell_NotifyIconW(NIM_DELETE, &mData);
      DestroyWindow(mWindow);
    }
  }

  TrayNotifier(const TrayNotifier&) = delete;
  TrayNotifier& operator=(const TrayNotifier&) = delete;

  static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<TrayNotifier*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self != nullptr && message == kNotifierMessage) {
      const UINT event = LOWORD(lParam);
      if (event == NIN_BALLOONUSERCLICK || event == NIN_SELECT || event == WM_LBUTTONUP) {
        self->activate();
      }
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
  }

  void activate() {
    NotificationActivationHandler handler;
    {
      std::lock_guard lock(gActivationMutex);
      handler = gActivationHandler;
    }
    if (handler) handler();
  }

  bool post(const std::string_view title, const std::string_view body,
      NotificationActivationHandler onActivate) {
    if (mWindow == nullptr || title.empty()) return false;
    {
      std::lock_guard lock(gActivationMutex);
      gActivationHandler = std::move(onActivate);
    }
    const std::wstring wideTitle = utf16(title);
    const std::wstring wideBody = utf16(body);
    copyText(mData.szInfoTitle, std::size(mData.szInfoTitle), wideTitle);
    copyText(mData.szInfo, std::size(mData.szInfo), wideBody);
    copyText(mData.szTip, std::size(mData.szTip), wideTitle);
    mData.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    mData.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_INFO;
    if (!mInstalled) {
      if (Shell_NotifyIconW(NIM_ADD, &mData) == FALSE) return false;
      mInstalled = true;
    }
    return Shell_NotifyIconW(NIM_MODIFY, &mData) != FALSE;
  }

 private:
  HWND mWindow = nullptr;
  NOTIFYICONDATAW mData{};
  bool mInstalled = false;
};

/** Try the WinRT toast path first; false lets the notification-area fallback take over. */
bool tryToast(const std::string_view title, const std::string_view body,
    NotificationActivationHandler onActivate) {
  using namespace winrt::Windows::UI::Notifications;
  try {
    // WindowWin32 normally owns an STA; reuse it. A failed initialisation still lets the tray
    // fallback run, so this is deliberately best-effort.
    try { winrt::init_apartment(winrt::apartment_type::single_threaded); } catch (...) {}

    // A packaged process has an app identity; an unpackaged one must have set an explicit AUMID
    // and registered a Start-menu shortcut for ToastNotificationManager to deliver.
    winrt::hstring appId;
    PWSTR explicitId = nullptr;
    if (GetCurrentProcessExplicitAppUserModelID(&explicitId) == S_OK && explicitId != nullptr) {
      appId = explicitId;
      CoTaskMemFree(explicitId);
    }
    if (appId.empty()) {
      try {
        appId = winrt::Windows::ApplicationModel::Package::Current().Id().Name();
      } catch (...) {
        return false;
      }
    }
    if (appId.empty()) return false;

    const auto xml = ToastNotificationManager::GetTemplateContent(ToastTemplateType::ToastText02);
    const auto text = xml.GetElementsByTagName(L"text");
    if (text.Length() < 2) return false;
    text.Item(0).InnerText(winrt::to_hstring(title));
    text.Item(1).InnerText(winrt::to_hstring(body));
    ToastNotification notification(xml);
    if (onActivate) {
      static std::mutex liveMutex;
      static std::vector<ToastNotification> live;
      notification.Activated([handler = std::move(onActivate)](auto const&, auto const&) {
        if (handler) handler();
      });
      std::lock_guard lock(liveMutex);
      live.push_back(notification);
      if (live.size() > 8) live.erase(live.begin());
    }
    auto notifier = ToastNotificationManager::CreateToastNotifier(appId);
    notifier.Show(notification);
    return true;
  } catch (...) {
    return false;
  }
}
TrayNotifier& notifier() {
  static TrayNotifier instance;
  return instance;
}

} // namespace

bool postUserNotification(const std::string_view title, const std::string_view body,
    NotificationActivationHandler onActivate) {
  if (tryToast(title, body, onActivate)) return true;
  return notifier().post(title, body, std::move(onActivate));
}

bool requestNotificationAuthorization(NotificationAuthorizationHandler handler) {
  // Windows has no per-app alert permission gate for a desktop notification-area icon.
  if (handler) handler(NotificationAuthorization::Authorized);
  return true;
}

void queryNotificationAuthorization(NotificationAuthorizationHandler handler) {
  if (handler) handler(NotificationAuthorization::Authorized);
}

bool supportsUserNotifications() noexcept {
  return true;
}

} // namespace coral::ui
