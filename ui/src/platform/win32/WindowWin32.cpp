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

#include "../../WindowPlatform.h"

#include "DropTargetWin32.h"
#include "TsfInput.h"
#include "WgcCapture.h"
#include "Win32Handles.h"
#include "TsfTextStore.h"
#include "UiaProvider.h"
#include "Win32SystemMonitor.h"
#include "ApplicationLifecycleInternal.h"

#include <coral/ui/Clipboard.h>
#include <coral/ui/platform/win32/Win32DragOut.h>
#include <coral/ui/platform/win32/Win32WindowExtension.h>
#include <coral/ui/TextInput.h>

#include <coral/gpu/WindowSurface.h>
#include <coral/graphics/Bitmap.h>

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601 // ITaskbarList3 / TBPFLAG
#endif
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <uiautomationcore.h>
#include <uiautomationcoreapi.h>
#include <windowsx.h>
#include <imm.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <wtsapi32.h>
#include <commdlg.h>
#include <winspool.h>
#include <shobjidl.h>
#include <shobjidl_core.h>
#include <wrl/client.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <optional>
#include <cmath>
#include <iterator>
#include <string>
#include <unordered_map>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace coral::ui::detail {

namespace {
using win32detail::UniqueAccelerator;
using win32detail::UniqueIcon;
using win32detail::UniqueMenu;
using win32detail::UniqueWindowDc;

constexpr const wchar_t* kWindowClass = L"CoralUiWindow";

std::optional<WORD> shortcutVirtualKey(const std::string_view key) {
  if (key.empty()) return std::nullopt;
  if (key.size() == 1) {
    const unsigned char character = static_cast<unsigned char>(key.front());
    if ((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
        (character >= '0' && character <= '9')) {
      return static_cast<WORD>(std::toupper(character));
    }
    return std::nullopt;
  }
  if ((key[0] == 'F' || key[0] == 'f') && key.size() <= 3) {
    const int number = std::atoi(std::string(key.substr(1)).c_str());
    if (number >= 1 && number <= 24) return static_cast<WORD>(VK_F1 + number - 1);
  }
  if (key == "Escape" || key == "Esc") return VK_ESCAPE;
  if (key == "Enter" || key == "Return") return VK_RETURN;
  if (key == "Tab") return VK_TAB;
  if (key == "Space") return VK_SPACE;
  if (key == "Backspace") return VK_BACK;
  if (key == "Delete" || key == "Del") return VK_DELETE;
  if (key == "Insert" || key == "Ins") return VK_INSERT;
  if (key == "Home") return VK_HOME;
  if (key == "End") return VK_END;
  if (key == "PageUp") return VK_PRIOR;
  if (key == "PageDown") return VK_NEXT;
  if (key == "Left") return VK_LEFT;
  if (key == "Right") return VK_RIGHT;
  if (key == "Up") return VK_UP;
  if (key == "Down") return VK_DOWN;
  return std::nullopt;
}

std::optional<ACCEL> parseShortcut(const std::string& shortcut, const UINT command) {
  if (shortcut.empty()) return std::nullopt;
  BYTE modifiers = FVIRTKEY;
  std::size_t start = 0;
  while (start < shortcut.size()) {
    const std::size_t plus = shortcut.find('+', start);
    const std::string_view token(shortcut.data() + start,
      (plus == std::string::npos ? shortcut.size() : plus) - start);
    if (plus == std::string::npos) {
      const auto key = shortcutVirtualKey(token);
      if (!key.has_value()) return std::nullopt;
      ACCEL accelerator{};
      accelerator.fVirt = modifiers;
      accelerator.key = *key;
      accelerator.cmd = static_cast<WORD>(command);
      return accelerator;
    }
    if (token == "Ctrl" || token == "Control") modifiers |= FCONTROL;
    else if (token == "Shift") modifiers |= FSHIFT;
    else if (token == "Alt") modifiers |= FALT;
    else return std::nullopt;
    start = plus + 1;
  }
  return std::nullopt;
}

std::wstring widenUtf8(const std::string& text) {
  if (text.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
    nullptr, 0);
  std::wstring wide(static_cast<size_t>(length), L'\0');
  if (length > 0) {
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
  }
  return wide;
}

std::string narrowUtf16(const std::wstring& text) {
  if (text.empty()) return {};
  const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
    nullptr, 0, nullptr, nullptr);
  std::string narrow(static_cast<size_t>(length), '\0');
  if (length > 0) {
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), narrow.data(), length,
      nullptr, nullptr);
  }
  return narrow;
}

size_t utf16IndexToUtf8(const std::string& utf8, const LONG index) {
  const std::wstring wide = widenUtf8(utf8);
  const size_t clamped = static_cast<size_t>(std::clamp<LONG>(index, 0,
    static_cast<LONG>(wide.size())));
  return narrowUtf16(wide.substr(0, clamped)).size();
}

/** A printer DC chosen by PrintDlg or CreateDC; the destructor closes it once. */
class PrinterDc final {
public:
  explicit PrinterDc(const HDC dc = nullptr) : mDc(dc) {
  }

  ~PrinterDc() {
    if (mDc != nullptr) DeleteDC(mDc);
  }

  PrinterDc(const PrinterDc&) = delete;
  PrinterDc& operator=(const PrinterDc&) = delete;

  [[nodiscard]] HDC get() const noexcept { return mDc; }
  explicit operator bool() const noexcept { return mDc != nullptr; }

private:
  HDC mDc = nullptr;
};

/** Screen/memory DCs and a top-down DIB used only by window capture. */
class CaptureScreenDc final {
public:
  CaptureScreenDc() : mDc(GetDC(nullptr)) {
  }

  ~CaptureScreenDc() { if (mDc != nullptr) ReleaseDC(nullptr, mDc); }
  CaptureScreenDc(const CaptureScreenDc&) = delete;
  CaptureScreenDc& operator=(const CaptureScreenDc&) = delete;
  [[nodiscard]] HDC get() const noexcept { return mDc; }

private:
  HDC mDc = nullptr;
};

class CaptureMemoryDc final {
public:
  explicit CaptureMemoryDc(HDC reference) : mDc(CreateCompatibleDC(reference)) {
  }

  ~CaptureMemoryDc() { if (mDc != nullptr) DeleteDC(mDc); }
  CaptureMemoryDc(const CaptureMemoryDc&) = delete;
  CaptureMemoryDc& operator=(const CaptureMemoryDc&) = delete;
  [[nodiscard]] HDC get() const noexcept { return mDc; }

private:
  HDC mDc = nullptr;
};

class CaptureDib final {
public:
  CaptureDib(HDC dc, const int width, const int height) {
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    mBitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    mPixels = static_cast<uint8_t*>(pixels);
  }

  ~CaptureDib() { if (mBitmap != nullptr) DeleteObject(mBitmap); }
  CaptureDib(const CaptureDib&) = delete;
  CaptureDib& operator=(const CaptureDib&) = delete;
  [[nodiscard]] HBITMAP get() const noexcept { return mBitmap; }
  [[nodiscard]] uint8_t* pixels() const noexcept { return mPixels; }
  explicit operator bool() const noexcept { return mBitmap != nullptr && mPixels != nullptr; }

private:
  HBITMAP mBitmap = nullptr;
  uint8_t* mPixels = nullptr;
};

/** Draw a rendered frame into a printer DC, preserving aspect ratio on a white page. */
bool printBitmap(HDC dc, const graphics::Bitmap& bitmap) {
  if (dc == nullptr || bitmap.isEmpty()) return false;
  const int pageWidth = GetDeviceCaps(dc, HORZRES);
  const int pageHeight = GetDeviceCaps(dc, VERTRES);
  if (pageWidth <= 0 || pageHeight <= 0) return false;
  const graphics::Pixmap pixels = bitmap.makePixmap();
  const void* bytes = pixels.pixels();
  if (bytes == nullptr) return false;
  const double scale = std::min(static_cast<double>(pageWidth) / bitmap.width(),
    static_cast<double>(pageHeight) / bitmap.height());
  const int width = std::max(1, static_cast<int>(bitmap.width() * scale));
  const int height = std::max(1, static_cast<int>(bitmap.height() * scale));
  BITMAPINFO info{};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = bitmap.width();
  info.bmiHeader.biHeight = -bitmap.height(); // Pixmap rows are top-down.
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  SetStretchBltMode(dc, HALFTONE);
  SetBrushOrgEx(dc, 0, 0, nullptr);
  return StretchDIBits(dc, (pageWidth - width) / 2, (pageHeight - height) / 2, width, height,
           0, 0, bitmap.width(), bitmap.height(), bytes, &info, DIB_RGB_COLORS,
           SRCCOPY) != GDI_ERROR;
}

constexpr UINT_PTR kResizeTimerId = 1;

/** Enables per-monitor DPI before the first HWND exists, falling back to system awareness. */
void enableDpiAwareness() {
  using SetDpiAwarenessContext = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
  if (const HMODULE user32 = GetModuleHandleW(L"user32.dll"); user32 != nullptr) {
    const auto setContext = reinterpret_cast<SetDpiAwarenessContext>(
      GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
    if (setContext != nullptr) {
      // -4 is DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2; using the numeric value keeps older SDKs
      // compiling while new Windows versions get per-monitor behaviour.
      if (setContext(reinterpret_cast<DPI_AWARENESS_CONTEXT>(-4)) != FALSE) {
        return;
      }
    }
  }
  SetProcessDPIAware();
}

/** The DPI of the monitor the HWND is on, not the process/system DPI. */
float dpiScaleForWindow(const HWND hwnd) {
  using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
  if (const HMODULE user32 = GetModuleHandleW(L"user32.dll"); user32 != nullptr && hwnd != nullptr) {
    const auto getDpi = reinterpret_cast<GetDpiForWindowFn>(
      GetProcAddress(user32, "GetDpiForWindow"));
    if (getDpi != nullptr) {
      const UINT dpi = getDpi(hwnd);
      if (dpi > 0) {
        return static_cast<float>(dpi) / 96.0f;
      }
    }
  }
  if (const HDC dc = GetDC(hwnd); dc != nullptr) {
    const int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(hwnd, dc);
    if (dpi > 0) {
      return static_cast<float>(dpi) / 96.0f;
    }
  }
  return 1.0f;
}

Key keyFromVirtualKey(const WPARAM key, const LPARAM keyData) {
  // The extended flag and the scan code are the only way Windows tells the twin keys apart: the
  // virtual-key code for the right-hand Ctrl/Alt and the numpad Enter is the generic one.
  const bool extended = (keyData & (1L << 24)) != 0;
  const auto scancode = static_cast<UINT>((keyData >> 16) & 0xFF);
  if (key >= 'A' && key <= 'Z') {
    return static_cast<Key>(static_cast<uint16_t>(Key::A) + static_cast<uint16_t>(key - 'A'));
  }
  if (key >= '0' && key <= '9') {
    return static_cast<Key>(static_cast<uint16_t>(Key::Digit0) + static_cast<uint16_t>(key - '0'));
  }
  if (key >= VK_F1 && key <= VK_F12) {
    return static_cast<Key>(static_cast<uint16_t>(Key::F1) + static_cast<uint16_t>(key - VK_F1));
  }
  switch (key) {
    case VK_ESCAPE:
      return Key::Escape;
    case VK_RETURN:
      // Both the main Return and the keypad Enter submit. Mapping the main key to NumpadEnter
      // silently broke every editor that handles Key::Enter, notably TagInput on Windows.
      return Key::Enter;
    case VK_SPACE:
      return Key::Space;
    case VK_TAB:
      return Key::Tab;
    case VK_BACK:
      return Key::Backspace;
    case VK_LEFT:
      return Key::Left;
    case VK_RIGHT:
      return Key::Right;
    case VK_UP:
      return Key::Up;
    case VK_DOWN:
      return Key::Down;
    case VK_DELETE:
      return Key::Delete;
    case VK_HOME:
      return Key::Home;
    case VK_END:
      return Key::End;
    case VK_PRIOR:
      return Key::PageUp;
    case VK_NEXT:
      return Key::PageDown;
    case VK_INSERT:
      return Key::Insert;
    case VK_OEM_COMMA:
      return Key::Comma;
    case VK_OEM_PERIOD:
      return Key::Period;
    case VK_OEM_2:
      return Key::Slash;
    case VK_OEM_5:
      return Key::Backslash;
    case VK_OEM_1:
      return Key::Semicolon;
    case VK_OEM_7:
      return Key::Apostrophe;
    case VK_OEM_4:
      return Key::LeftBracket;
    case VK_OEM_6:
      return Key::RightBracket;
    case VK_OEM_MINUS:
      return Key::Minus;
    case VK_OEM_PLUS:
      return Key::Equal;
    case VK_OEM_3:
      return Key::Grave;
    case VK_SHIFT:
      return scancode == 0x36 ? Key::RightShift : Key::LeftShift;
    case VK_LSHIFT:
      return Key::LeftShift;
    case VK_RSHIFT:
      return Key::RightShift;
    case VK_CONTROL:
      return extended ? Key::RightControl : Key::LeftControl;
    case VK_LCONTROL:
      return Key::LeftControl;
    case VK_RCONTROL:
      return Key::RightControl;
    case VK_MENU:
      return extended ? Key::RightAlt : Key::LeftAlt;
    case VK_LMENU:
      return Key::LeftAlt;
    case VK_RMENU:
      return Key::RightAlt;
    case VK_LWIN:
      return Key::LeftMeta;
    case VK_RWIN:
      return Key::RightMeta;
    case VK_CAPITAL:
      return Key::CapsLock;
    case VK_NUMLOCK:
      return Key::NumLock;
    case VK_SCROLL:
      return Key::ScrollLock;
    case VK_SNAPSHOT:
      return Key::PrintScreen;
    case VK_PAUSE:
      return Key::Pause;
    case VK_APPS:
      return Key::Menu;
    case VK_NUMPAD0:
    case VK_NUMPAD1:
    case VK_NUMPAD2:
    case VK_NUMPAD3:
    case VK_NUMPAD4:
    case VK_NUMPAD5:
    case VK_NUMPAD6:
    case VK_NUMPAD7:
    case VK_NUMPAD8:
    case VK_NUMPAD9:
      return static_cast<Key>(static_cast<uint16_t>(Key::Numpad0) + static_cast<uint16_t>(key - VK_NUMPAD0));
    case VK_MULTIPLY:
      return Key::NumpadMultiply;
    case VK_ADD:
      return Key::NumpadAdd;
    case VK_SUBTRACT:
      return Key::NumpadSubtract;
    case VK_DECIMAL:
      return Key::NumpadDecimal;
    case VK_DIVIDE:
      return Key::NumpadDivide;
    case VK_OEM_NEC_EQUAL:
      return Key::NumpadEqual;
    default:
      return Key::Unknown;
  }
}

std::string utf16ToUtf8(const std::wstring& wide) {
  const int bytes = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
    nullptr, 0, nullptr, nullptr);
  if (bytes <= 0) return {};
  std::string utf8(static_cast<size_t>(bytes), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), bytes,
    nullptr, nullptr);
  return utf8;
}

std::wstring utf8ToUtf16(const std::string& utf8) {
  if (utf8.empty()) return {};
  const int chars = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
    nullptr, 0);
  if (chars <= 0) return {};
  std::wstring wide(static_cast<size_t>(chars), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), chars);
  return wide;
}

} // namespace anonymous

[[nodiscard]] HCURSOR loadCursor(const Window::Cursor cursor) {
  // Numeric IDs: the IDC_* macros are ANSI unless the build defines UNICODE, while the window layer
  // always calls the W APIs.
  int id = 32512; // IDC_ARROW
  switch (cursor) {
    case Window::Cursor::IBeam:
      id = 32513;
      break;
    case Window::Cursor::Wait:
      id = 32514;
      break;
    case Window::Cursor::Crosshair:
      id = 32515;
      break;
    case Window::Cursor::ResizeHorizontal:
      id = 32644;
      break;
    case Window::Cursor::ResizeVertical:
      id = 32645;
      break;
    case Window::Cursor::Move:
      id = 32646;
      break;
    case Window::Cursor::NotAllowed:
      id = 32648;
      break;
    case Window::Cursor::Hand:
      id = 32649;
      break;
    case Window::Cursor::Arrow:
    default:
      id = 32512;
      break;
  }
  return LoadCursorW(nullptr, MAKEINTRESOURCEW(id));
}

class Win32Platform final : public WindowPlatform {
public:
  Win32Platform(Window::Options options, backend::Device* sharedDevice)
    : mOptions(std::move(options)), mSharedDevice(sharedDevice), mWidth(mOptions.width),
      mHeight(mOptions.height) {
  }

  ~Win32Platform() override {
    if (mSessionNotificationRegistered && mHwnd != nullptr) {
      WTSUnRegisterSessionNotification(mHwnd);
    }
    // COM objects have to be released while the apartment is still initialized. Member destruction
    // runs *after* this body, so a `ComPtr` left alive here would be released after CoUninitialize --
    // an access violation inside the COM runtime (a multi-window smoke test hit exactly this).
    mTsf.reset();
    mTaskbar.Reset();
    mDropTarget.reset();
    if (mOwnsComApartment) {
      ::CoUninitialize();
    }
    // Handles are owned by their wrappers; the menu has to leave the window before the window goes.
    if (mHwnd != nullptr) SetMenu(mHwnd, nullptr);
    mThumbnailIcons.clear();
    if (mHwnd != nullptr) {
      KillTimer(mHwnd, kResizeTimerId);
      if (mDropTargetReady) RemoveClipboardFormatListener(mHwnd);
    }
    mSurface.reset();
    mHdc.reset();
    if (mHwnd != nullptr) {
      SetWindowLongPtrW(mHwnd, GWLP_USERDATA, 0);
      DestroyWindow(mHwnd);
      mHwnd = nullptr;
    }
  }

  bool initialize(std::string* diagnostics) {
    enableDpiAwareness();
    // Read before the window exists: the first WM_NCCALCSIZE arrives during creation, and a window
    // that starts system-decorated would paint a native frame for a frame before the app's header.
    mClientDecorations = mOptions.decorations == Window::Decorations::Client;
    // UI Automation answers WM_GETOBJECT through the COM-hosted UIA service, so the UI thread has to
    // be in an apartment before UiaReturnRawElementProvider is called; a platform that never initialised
    // COM makes the client wait for a response that can never arrive. S_FALSE means this thread was
    // already in an STA, and RPC_E_CHANGED_MODE means it is in an MTA -- in both cases the apartment is
    // not ours to uninitialized.
    const HRESULT comResult = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    mComInitialized = comResult == S_OK || comResult == S_FALSE;
    mOwnsComApartment = comResult == S_OK;
    static bool registered = false;
    if (!registered) {
      WNDCLASSEXW description{};
      description.cbSize = sizeof(description);
      description.style = CS_HREDRAW | CS_VREDRAW;
      description.lpfnWndProc = &Win32Platform::windowProc;
      description.hInstance = GetModuleHandleW(nullptr);
      description.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
      description.lpszClassName = kWindowClass;
      if (RegisterClassExW(&description) == 0) {
        if (diagnostics != nullptr) *diagnostics = "the UI window class could not be registered";
        return false;
      }
      registered = true;
    }
    // The caption bit stays on even for a client-decorated window: DWM only animates minimize and
    // maximize for a window it treats as a standard one, and dropping WS_CAPTION made maximize jump.
    // What changes is the geometry -- the client covers the whole window (WM_NCCALCSIZE) and the
    // non-client painting is suppressed -- so no title bar is drawn, and the window is sized without
    // the caption reserve (AdjustWindowRectEx) so the client is exactly the requested size.
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_THICKFRAME |
                  WS_MAXIMIZEBOX;
    RECT rectangle{ 0, 0, mOptions.width, mOptions.height };
    if (!mClientDecorations) {
      AdjustWindowRectEx(&rectangle, style, FALSE, 0);
    }
    const std::wstring title = utf8ToUtf16(mOptions.title);
    // A borderless-HDR acceptance run has to open on the HDR display, so the position is honoured when
    // the caller names one; CW_USEDEFAULT keeps the previous behaviour for every other window.
    const int windowX = mOptions.position.has_value() ? static_cast<int>(mOptions.position->x) : CW_USEDEFAULT;
    const int windowY = mOptions.position.has_value() ? static_cast<int>(mOptions.position->y) : CW_USEDEFAULT;
    mHwnd = CreateWindowExW(0, kWindowClass, title.c_str(), style, windowX, windowY,
      rectangle.right - rectangle.left, rectangle.bottom - rectangle.top, nullptr, nullptr,
      GetModuleHandleW(nullptr), this);
    if (mHwnd == nullptr) {
      if (diagnostics != nullptr) *diagnostics = "the UI window could not be created";
      return false;
    }
    SetWindowLongPtrW(mHwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    mSessionNotificationRegistered =
      WTSRegisterSessionNotification(mHwnd, NOTIFY_FOR_THIS_SESSION) != FALSE;
    GESTURECONFIG gestureConfig{};
    gestureConfig.dwWant = GC_ALLGESTURES;
    SetGestureConfig(mHwnd, 0, 1, &gestureConfig, sizeof(gestureConfig));
    mBackdrop = mOptions.backdrop;
    applyDwmAppearance();
    DragAcceptFiles(mHwnd, TRUE);
    // The window stays hidden until the first frame has been presented. Showing it here would let
    // DWM paint the uninitialised client area (white) for a few frames before the swapchain image
    // arrives.
    // The monitor DPI is authoritative; GetDeviceCaps on the window DC can still report the system
    // DPI on a per-monitor-aware process that was created on a secondary monitor.
    mDpiScale = dpiScaleForWindow(mHwnd);
    if (mOptions.renderHost != RenderHostKind::RenderThread && !createSurface()) {
      if (diagnostics != nullptr) *diagnostics = "the GPU window surface could not be created";
      return false;
    }
    return true;
  }

  [[nodiscard]] Window::NativePlatform kind() const override {
    return Window::NativePlatform::Win32;
  }

  [[nodiscard]] bool headless() const override {
    return false;
  }

  [[nodiscard]] int width() const override {
    return mWidth;
  }

  [[nodiscard]] int height() const override {
    return mHeight;
  }

  [[nodiscard]] float dpiScale() const override {
    return mDpiScale;
  }

  /** TSF reads and writes the focused TextInput through this adapter. */
  class TsfTarget final : public win32detail::TsfTextTarget {
  public:
    explicit TsfTarget(Win32Platform* owner) : mOwner(owner) {
    }

    [[nodiscard]] std::wstring text() const override {
      const auto* input = focusedInput();
      return input != nullptr ? widenUtf8(input->text()) : std::wstring{};
    }

    void replaceText(const std::wstring text) override {
      if (auto* input = focusedInput()) input->setText(narrowUtf16(text));
    }

    void setSelection(const LONG start, const LONG end) override {
      if (auto* input = focusedInput()) {
        input->setSelection(utf16IndexToUtf8(input->text(), start),
          utf16IndexToUtf8(input->text(), end));
      }
    }

    [[nodiscard]] Rect caretRect() const override {
      if (mOwner == nullptr || mOwner->mHost == nullptr || mOwner->mHwnd == nullptr) return {};
      Rect caret = mOwner->mHost->imeCursorRect();
      POINT origin{ 0, 0 };
      ClientToScreen(mOwner->mHwnd, &origin);
      const float scale = mOwner->mDpiScale;
      return Rect::MakeLTRB(origin.x + caret.getLeft() * scale,
        origin.y + caret.getTop() * scale, origin.x + caret.getRight() * scale,
        origin.y + caret.getBottom() * scale);
    }

  private:
    [[nodiscard]] TextInput* focusedInput() const {
      if (mOwner == nullptr || mOwner->mHost == nullptr) return nullptr;
      return dynamic_cast<TextInput*>(mOwner->mHost->focusedLayer());
    }

    Win32Platform* mOwner = nullptr;
  };

  void setWindowHost(WindowHost& host) override {
    mHost = &host;
  }

  bool pump(WindowHost& host) override {
    mHost = &host;
    const bool envTsf = std::getenv("CORAL_UI_TSF") != nullptr &&
                        std::string(std::getenv("CORAL_UI_TSF")) != "0";
    if (mTsf == nullptr && (mOptions.textServices || envTsf)) {
      auto tsf = std::make_unique<win32detail::TsfInput>();
      if (tsf->initialize(mHwnd, std::make_shared<TsfTarget>(this))) {
        mTsf = std::move(tsf);
        mTsf->setCompositionCallback([this](std::wstring text) {
          if (mHost != nullptr) mHost->dispatchComposition(narrowUtf16(text));
        });
        onFocusChanged(host.focusedLayer());
      }
    }
    if (!mDropTargetReady) {
      // OLE drag/drop and clipboard notifications need the window host, which only exists once the
      // window is being pumped; register them on the first pump.
      mDropTargetReady = true;
      mDropTarget = detail::createWin32DropTarget(mHwnd, &host);
      AddClipboardFormatListener(mHwnd);
    }
    MSG message{};
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
      if (message.message == WM_QUIT) return false;
      if (mMenuAccelerators &&
          TranslateAcceleratorW(mHwnd, mMenuAccelerators.get(), &message) != 0) {
        continue;
      }
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
    return true;
  }

  void waitForEvents(const int timeoutMs) override {
    if (mHwnd == nullptr) return;
    MsgWaitForMultipleObjectsEx(0, nullptr, static_cast<DWORD>(timeoutMs), QS_ALLINPUT, 0);
  }

  void wake() override {
    if (mHwnd != nullptr) {
      // A message no handler owns: it exists only to make the wait return, and DefWindowProc ignores it.
      PostMessageW(mHwnd, WM_APP + 0x4D, 0, 0);
    }
  }

  /**
   * Applies the window's *current* client rectangle to the frame that is about to be drawn.
   *
   * `WM_SIZE`'s lParam is the size the window server proposed when it sent the message. During a
   * live resize the window can already be larger by the time the timer's frame runs, so sizing the
   * drawable from the message leaves the newly grown strip uncovered -- the black band. The frame
   * has to be sized from the rectangle it is about to cover, which is what `GetClientRect` answers.
   */
  void syncClientSize() {
    if (mHwnd == nullptr) return;
    RECT client{};
    if (GetClientRect(mHwnd, &client) == FALSE) return;
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) return;
    if (width == mWidth && height == mHeight) return;
    if (std::getenv("CORAL_UI_RESIZE_DEBUG") != nullptr) {
      std::fprintf(stderr, "[resize] client %dx%d -> %dx%d\n", mWidth, mHeight, width, height);
      std::fflush(stderr);
    }
    mWidth = width;
    mHeight = height;
    if (mHost != nullptr) mHost->platformResized(width, height);
  }

  [[nodiscard]] graphics::Canvas* beginFrame() override {
    // A message-driven size can be older than the window by the time the frame starts; reconcile
    // against the real client rectangle before the drawable is sized.
    syncClientSize();
    if (mSurface == nullptr) {
      return nullptr;
    }
    // WM_SIZE only records the new client size. The swapchain is reconciled once per frame, after
    // the modal sizing loop has had a chance to coalesce several resize messages into one frame.
    if (mSurface->width() != static_cast<uint32_t>(mWidth) ||
        mSurface->height() != static_cast<uint32_t>(mHeight)) {
      if (!mSurface->resize(static_cast<uint32_t>(mWidth), static_cast<uint32_t>(mHeight))) {
        mDiagnostics = mSurface->diagnostics();
        return nullptr;
      }
    }
    return mSurface->beginFrame();
  }

  /**
   * The window surface can present a frame built from several lists, but that path changes how the frame
   * reaches the swapchain, so it stays behind a flag until a windowed run verifies it.
   */
  [[nodiscard]] bool supportsBoundarySubmission() const override {
    static const bool enabled = std::getenv("CORAL_UI_FRAME_PLAN_WINDOW") != nullptr;
    return enabled && mSurface != nullptr;
  }

  bool presentBoundaries(const std::vector<graphics::gpu::Surface::ListItem>& items) override {
    if (mSurface == nullptr) return false;
    // ## The window path honours each item's translation and clip
    //
    // This used to take `item.list` and drop the rest, which drew a scrolled viewport's band wherever
    // the content happened to be and without its viewport clip -- the reason the plan path could not be
    // enabled on Windows (`CORAL_UI_FRAME_PLAN_WINDOW`). The window surface now bakes a whole-pixel
    // translation and the clip into the list and submits every list of the frame in one command buffer.
    std::vector<graphics::gpu::WindowSurface::ListItem> windowItems;
    windowItems.reserve(items.size());
    for (const graphics::gpu::Surface::ListItem& item: items) {
      graphics::gpu::WindowSurface::ListItem windowItem;
      windowItem.list = item.list;
      windowItem.clip = item.clip;
      windowItem.translation = item.translation;
      windowItem.opacity = item.opacity;
      windowItems.push_back(std::move(windowItem));
    }
    const bool presented = mSurface->presentListItems(windowItems);
    if (presented) showAfterFirstPresent();
    return presented;
  }

  [[nodiscard]] uint32_t lastFrameCommandBuffers() const override {
    return mSurface != nullptr ? mSurface->lastFrameSubmitCount() : 0;
  }

  [[nodiscard]] graphics::gpu::FrameStages lastFrameStages() const override {
    return mSurface != nullptr ? mSurface->lastFrameStages() : graphics::gpu::FrameStages{};
  }

  [[nodiscard]] uint32_t lastFrameDrawCalls() const override {
    return mSurface != nullptr ? mSurface->lastFrameDrawCallCount() : 0;
  }

  [[nodiscard]] uint32_t lastFrameBatches() const override {
    return mSurface != nullptr ? mSurface->lastFrameBatchCount() : 0;
  }

  bool present() override {
    if (mSurface == nullptr) return false;
    const bool ok = mSurface->present();
    if (!ok) mDiagnostics = mSurface->diagnostics();
    if (ok) showAfterFirstPresent();
    return ok;
  }

  [[nodiscard]] bool supportsRetainedFrames() const override { return true; }

  bool presentRetained() override {
    const bool ok = mSurface != nullptr && mSurface->presentRetained();
    if (ok) showAfterFirstPresent();
    return ok;
  }

  DragEffect beginDragOut(const DragPayload& payload, const DragEffect allowed) override {
    return runWin32Drag(payload, allowed);
  }

  [[nodiscard]] bool supportsDamageRects() const override { return true; }

  bool presentDamage(const Rect& damage) override {
    const bool ok = mSurface != nullptr && mSurface->presentDamage(damage);
    if (ok) showAfterFirstPresent();
    return ok;
  }

  /**
   * The window was created hidden so the first visible image is a rendered frame. Showing it once
   * the first present succeeds avoids the white client area DWM displays in between.
   */
  void showAfterFirstPresent() override {
    if (mShown || mHwnd == nullptr) return;
    mShown = true;
    ShowWindow(mHwnd, SW_SHOW);
    UpdateWindow(mHwnd);
    // A hidden swapchain can discard or defer the image it presented; ask for one visible frame so
    // the window never comes up on a stale/empty surface.
    if (mHost != nullptr) mHost->requestFrame();
  }

  bool printWindow() override {
    PRINTDLGW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = mHwnd;
    dialog.Flags = PD_RETURNDC | PD_NOPAGENUMS | PD_NOSELECTION;
    if (PrintDlgW(&dialog) == FALSE) return false;
    PrinterDc printer(dialog.hDC);
    if (!printer) return false;
    graphics::Bitmap bitmap;
    if (!captureForPrint(&bitmap)) return false;
    DOCINFOW document{};
    document.cbSize = sizeof(document);
    document.lpszDocName = L"CoralUI";
    if (StartDocW(printer.get(), &document) <= 0) return false;
    if (StartPage(printer.get()) <= 0) {
      EndDoc(printer.get());
      return false;
    }
    const bool painted = printBitmap(printer.get(), bitmap);
    if (painted) {
      EndPage(printer.get());
      EndDoc(printer.get());
    } else {
      AbortDoc(printer.get());
    }
    return painted;
  }

  bool printToFile(const std::string_view path) override {
    if (path.empty()) return false;
    graphics::Bitmap bitmap;
    if (!captureForPrint(&bitmap)) return false;
    const std::wstring widePath = utf8ToUtf16(std::string(path));
    if (widePath.empty()) return false;
    HDC raw = CreateDCW(L"WINSPOOL", L"Microsoft Print to PDF", nullptr, nullptr);
    if (raw == nullptr) {
      // A machine without the PDF driver still gets the system's default printer for the file
      // output; the document path is what makes it a file rather than a page.
      wchar_t printer[512]{};
      DWORD length = static_cast<DWORD>(std::size(printer));
      if (GetDefaultPrinterW(printer, &length) == FALSE) return false;
      raw = CreateDCW(nullptr, printer, nullptr, nullptr);
    }
    PrinterDc printer(raw);
    if (!printer) return false;
    DOCINFOW document{};
    document.cbSize = sizeof(document);
    document.lpszDocName = L"CoralUI";
    document.lpszOutput = widePath.c_str();
    if (StartDocW(printer.get(), &document) <= 0) return false;
    if (StartPage(printer.get()) <= 0) {
      EndDoc(printer.get());
      return false;
    }
    const bool painted = printBitmap(printer.get(), bitmap);
    if (painted) {
      EndPage(printer.get());
      EndDoc(printer.get());
    } else {
      AbortDoc(printer.get());
    }
    return painted;
  }

  [[nodiscard]] bool supportsPrinting() const override { return true; }

  [[nodiscard]] bool captureForPrint(graphics::Bitmap* out) {
    if (out == nullptr) return false;
    if (mHost != nullptr) mHost->renderFrameNow();
    return snapshot(out);
  }

  bool captureWindow(graphics::Bitmap* out) override {
    if (mHwnd == nullptr || out == nullptr) return false;
    if (captureWindowWithGraphicsCapture(mHwnd, out)) return true;
    RECT client{};
    if (GetClientRect(mHwnd, &client) == FALSE) return false;
    const int width = client.right - client.left;
    const int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) return false;

    const CaptureScreenDc screen;
    if (screen.get() == nullptr) return false;
    const CaptureMemoryDc memory(screen.get());
    if (memory.get() == nullptr) return false;
    const CaptureDib dib(memory.get(), width, height);
    if (!dib) return false;
    const HGDIOBJ previous = SelectObject(memory.get(), dib.get());
    if (previous == nullptr || previous == HGDI_ERROR) return false;

    // PrintWindow captures the client, including child HWNDs, without requiring the window to be
    // foreground. A driver that refuses the render path still gets a BitBlt fallback.
    BOOL captured = PrintWindow(mHwnd, memory.get(), PW_CLIENTONLY | PW_RENDERFULLCONTENT);
    if (captured == FALSE) {
      POINT origin{ 0, 0 };
      ClientToScreen(mHwnd, &origin);
      captured = BitBlt(memory.get(), 0, 0, width, height, screen.get(), origin.x, origin.y, SRCCOPY);
    }
    SelectObject(memory.get(), previous);
    if (captured == FALSE) return false;

    graphics::Bitmap bitmap = graphics::Bitmap::allocate(width, height);
    if (bitmap.isEmpty()) return false;
    graphics::Pixmap pixels = bitmap.makePixmap();
    const uint8_t* source = dib.pixels();
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        const size_t offset = (static_cast<size_t>(y) * width + x) * 4;
        pixels.setPixelARGB32(x, y, 0xFF000000u |
                                    (static_cast<uint32_t>(source[offset + 2]) << 16) |
                                    (static_cast<uint32_t>(source[offset + 1]) << 8) |
                                    static_cast<uint32_t>(source[offset + 0]));
      }
    }
    *out = std::move(bitmap);
    return true;
  }

  [[nodiscard]] bool snapshot(graphics::Bitmap* out) override {
    return mSurface != nullptr && mSurface->readback(out);
  }

  bool resize(uint32_t width, uint32_t height) override {
    mWidth = static_cast<int>(width);
    mHeight = static_cast<int>(height);
    if (mOptions.renderHost != RenderHostKind::RenderThread && mSurface == nullptr) {
      mDiagnostics = "no window surface";
      return false;
    }
    if (mHwnd != nullptr) {
      // `SetWindowPos` takes the *outer* rectangle, and on a DPI-scaled window it is expressed in
      // logical units. Convert once, then correct from the real client rectangle: the surface and
      // swapchain must match the client size, or the next present returns OutOfDate.
      const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(mHwnd, GWL_STYLE));
      const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(mHwnd, GWL_EXSTYLE));
      RECT rectangle{ 0, 0, mWidth, mHeight };
      AdjustWindowRectEx(&rectangle, style, FALSE, exStyle);
      SetWindowPos(mHwnd, nullptr, 0, 0, rectangle.right - rectangle.left,
        rectangle.bottom - rectangle.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);

      RECT client{};
      GetClientRect(mHwnd, &client);
      const int targetWidth = mWidth;
      const int targetHeight = mHeight;
      // DPI virtualization can make one correction land a few pixels off. Iterate against the real
      // client rectangle so `resize` means device pixels; if the window manager clamps (a minimum
      // track size), the actual size is what `width()`/`height()` report.
      for (int attempt = 0; attempt < 4; ++attempt) {
        const int clientWidth = client.right - client.left;
        const int clientHeight = client.bottom - client.top;
        if (clientWidth == targetWidth && clientHeight == targetHeight) break;
        RECT outer{};
        GetWindowRect(mHwnd, &outer);
        SetWindowPos(mHwnd, nullptr, 0, 0,
          (outer.right - outer.left) + (targetWidth - clientWidth),
          (outer.bottom - outer.top) + (targetHeight - clientHeight),
          SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        GetClientRect(mHwnd, &client);
      }
      mWidth = client.right - client.left;
      mHeight = client.bottom - client.top;
    }
    if (mOptions.renderHost == RenderHostKind::RenderThread) {
      // The render thread owns the swapchain; `Window::resize` forwards the final client size to
      // the host, which resizes the surface there.
      return true;
    }
    if (!mSurface->resize(static_cast<uint32_t>(mWidth), static_cast<uint32_t>(mHeight))) {
      mDiagnostics = mSurface->diagnostics();
      return false;
    }
    return true;
  }

  bool recreate() override {
    mSurface.reset();
    return createSurface();
  }

  bool takeStaleFrameRetry() override {
    if (mSurface == nullptr) return false;
    if (mSurface->lastPresentResult() != backend::Result::OutOfDate) return false;
    // The compositor reconfigured the surface between the acquire and the swap. Rebuild the
    // swapchain for the size the platform currently reports; the window renders the frame again.
    // When even that is refused, start from a fresh surface rather than ending the run.
    if (mSurface->resize(static_cast<uint32_t>(std::max(1, mWidth)),
          static_cast<uint32_t>(std::max(1, mHeight)))) {
      return true;
    }
    mSurface.reset();
    return createSurface();
  }

  void setTitle(std::string_view title) override {
    if (mHwnd == nullptr) return;
    const std::wstring wide = utf8ToUtf16(std::string(title));
    SetWindowTextW(mHwnd, wide.c_str());
  }

  void setIcon(const std::string_view path) override {
    if (mHwnd == nullptr) return;
    HICON icon = nullptr;
    if (!path.empty()) {
      const std::wstring wide = utf8ToUtf16(std::string(path));
      icon = static_cast<HICON>(LoadImageW(nullptr, wide.c_str(), IMAGE_ICON, 0, 0,
        LR_LOADFROMFILE | LR_DEFAULTSIZE));
      if (icon == nullptr) return;
    }
    mIcon.reset(icon);
    SendMessageW(mHwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(mIcon.get()));
    SendMessageW(mHwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(mIcon.get()));
  }

  void setPosition(const int x, const int y) override {
    if (mHwnd == nullptr) return;
    SetWindowPos(mHwnd, nullptr, x, y, 0, 0,
      SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
  }

  void setMinimumSize(const int width, const int height) override {
    mMinWidth = std::max(0, width);
    mMinHeight = std::max(0, height);
  }

  void setNativeMenuBar(std::vector<Window::NativeMenuItem> items,
    std::function<void(std::string_view)> handler) override {
    if (mHwnd == nullptr) return;
    mMenuAccelerators.reset();
    if (mMenuBar) {
      SetMenu(mHwnd, nullptr);
      mMenuBar.reset();
    }
    mMenuBarIds.clear();
    mMenuBarHandler = std::move(handler);
    if (items.empty()) {
      DrawMenuBar(mHwnd);
      return;
    }
    mMenuBar.reset(CreateMenu());
    if (!mMenuBar) return;
    std::vector<ACCEL> accelerators;
    UINT nextId = 20000;
    const auto append = [&](auto&& self, HMENU parent, const auto& entries) -> void {
      for (const auto& item: entries) {
        if (item.separator) {
          AppendMenuW(parent, MF_SEPARATOR, 0, nullptr);
          continue;
        }
        const std::wstring title = utf8ToUtf16(item.title);
        if (!item.children.empty()) {
          HMENU submenu = CreatePopupMenu();
          if (submenu == nullptr) continue;
          self(self, submenu, item.children);
          UINT flags = MF_POPUP | MF_STRING;
          if (!item.enabled) flags |= MF_GRAYED;
          if (item.checked) flags |= MF_CHECKED;
          if (AppendMenuW(parent, flags, reinterpret_cast<UINT_PTR>(submenu),
                title.c_str()) == FALSE) {
            DestroyMenu(submenu);
          }
          continue;
        }
        if (item.id.empty()) continue;
        const UINT id = nextId++;
        mMenuBarIds.emplace(id, item.id);
        UINT flags = MF_STRING;
        if (!item.enabled) flags |= MF_GRAYED;
        if (item.checked) flags |= MF_CHECKED;
        std::wstring display = title;
        if (!item.shortcut.empty()) {
          if (const auto accelerator = parseShortcut(item.shortcut, id); accelerator.has_value()) {
            accelerators.push_back(*accelerator);
          }
          display += L"\\t" + utf8ToUtf16(item.shortcut);
        }
        AppendMenuW(parent, flags, id, display.c_str());
      }
    };
    append(append, mMenuBar.get(), items);
    if (!accelerators.empty()) {
      mMenuAccelerators.reset(CreateAcceleratorTableW(accelerators.data(),
        static_cast<int>(accelerators.size())));
    }
    SetMenu(mHwnd, mMenuBar.get());
    DrawMenuBar(mHwnd);
  }

  bool handleMenuCommand(const UINT id) {
    const auto found = mMenuBarIds.find(id);
    if (found == mMenuBarIds.end()) return false;
    if (mMenuBarHandler) mMenuBarHandler(found->second);
    return true;
  }

  void showNativeContextMenu(std::vector<Window::NativeMenuItem> items, const Point position,
    std::function<void(std::string_view)> handler) override {
    if (mHwnd == nullptr || items.empty()) return;
    HMENU menu = CreatePopupMenu();
    if (menu == nullptr) return;
    struct MenuOwner {
      HMENU value;
      ~MenuOwner() { if (value != nullptr) DestroyMenu(value); }
    } owner{ menu };

    std::unordered_map<UINT, std::string> ids;
    UINT nextId = 1;
    const auto append = [&](auto&& self, HMENU parent, const auto& entries) -> void {
      for (const auto& item: entries) {
        if (item.separator) {
          AppendMenuW(parent, MF_SEPARATOR, 0, nullptr);
          continue;
        }
        const std::wstring title = utf8ToUtf16(item.title);
        if (!item.children.empty()) {
          HMENU submenu = CreatePopupMenu();
          if (submenu == nullptr) continue;
          self(self, submenu, item.children);
          if (AppendMenuW(parent, MF_POPUP | MF_STRING | (item.enabled ? 0u : MF_GRAYED),
                reinterpret_cast<UINT_PTR>(submenu), title.c_str()) == FALSE) {
            DestroyMenu(submenu);
          }
          continue;
        }
        const UINT id = nextId++;
        ids.emplace(id, item.id);
        UINT flags = MF_STRING;
        if (!item.enabled) flags |= MF_GRAYED;
        if (item.checked) flags |= MF_CHECKED;
        AppendMenuW(parent, flags, id, title.c_str());
      }
    };
    append(append, menu, items);

    POINT point{ static_cast<LONG>(std::lround(position.x * mDpiScale)),
                 static_cast<LONG>(std::lround(position.y * mDpiScale)) };
    ClientToScreen(mHwnd, &point);
    SetForegroundWindow(mHwnd);
    const UINT command = TrackPopupMenuEx(menu,
      TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
      point.x, point.y, mHwnd, nullptr);
    // The documented TrackPopupMenu requirement: post a benign message so the next click dismisses
    // the menu instead of being swallowed by its owner.
    PostMessageW(mHwnd, WM_NULL, 0, 0);
    if (command != 0 && handler) {
      const auto found = ids.find(command);
      if (found != ids.end()) handler(found->second);
    }
  }

  // ================================================================================================
  // NativeViewLayer host
  // ================================================================================================
  // A native control is a real child HWND. The layer tree only supplies its logical rectangle and
  // visibility: the child paints itself through USER32 and always sits above the GPU content, the
  // same airspace model as an NSView above the Cocoa/Metal view. The `ui/win32` wrapper owns the
  // HWND; this backend only positions, shows, hides and detaches it.
  void setNativeViewBounds(void* nativeView, const Rect bounds, const bool visible) override {
    HWND child = static_cast<HWND>(nativeView);
    if (child == nullptr || !::IsWindow(child) || mHwnd == nullptr) return;

    if (::GetParent(child) != mHwnd) {
      const LONG_PTR style = ::GetWindowLongPtrW(child, GWL_STYLE);
      if ((style & WS_CHILD) == 0) {
        ::SetWindowLongPtrW(child, GWL_STYLE, (style | WS_CHILD) & ~WS_POPUP);
      }
      ::SetParent(child, mHwnd);
      mNativeViews.erase(child);
    }

    const int x = static_cast<int>(std::lround(bounds.getLeft() * mDpiScale));
    const int y = static_cast<int>(std::lround(bounds.getTop() * mDpiScale));
    const int width = std::max(1, static_cast<int>(std::lround(bounds.getWidth() * mDpiScale)));
    const int height = std::max(1, static_cast<int>(std::lround(bounds.getHeight() * mDpiScale)));
    const RECT target{ x, y, x + width, y + height };

    NativeViewState& state = mNativeViews[child];
    if (state.epoch == mNativeViewEpoch && state.visible == visible &&
        state.bounds.left == target.left && state.bounds.top == target.top &&
        state.bounds.right == target.right && state.bounds.bottom == target.bottom) {
      return;
    }
    state.bounds = target;
    state.visible = visible;
    state.epoch = mNativeViewEpoch;
    ::SetWindowPos(child, HWND_TOP, x, y, width, height,
      SWP_NOACTIVATE | SWP_NOOWNERZORDER |
      (visible ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
  }

  // The layer borrows the HWND; its owner (the `ui/win32` wrapper) destroys it. Win32 only hides and
  // detaches the child here so a wrapper that outlives the window can still tear it down, and a
  // headless window (whose platform has no native-view hook) does not leak a desktop child.
  void removeNativeView(void* nativeView) override {
    HWND child = static_cast<HWND>(nativeView);
    if (child == nullptr) return;
    mNativeViews.erase(child);
    if (::IsWindow(child)) {
      ::ShowWindow(child, SW_HIDE);
      ::SetParent(child, ::GetDesktopWindow());
    }
  }

  void setMaximized(bool maximized) override {
    if (mHwnd != nullptr) ShowWindow(mHwnd, maximized ? SW_MAXIMIZE : SW_RESTORE);
  }

  void setMinimized(bool minimized) override {
    if (mHwnd != nullptr) ShowWindow(mHwnd, minimized ? SW_MINIMIZE : SW_RESTORE);
  }

  void setDecorations(Window::Decorations decorations) override {
    mClientDecorations = decorations == Window::Decorations::Client;
    if (mHwnd == nullptr) return;
    // The caption bit stays on (DWM uses it to animate minimize/maximize); only the non-client area
    // changes, and WM_NCCALCSIZE / the NC painting suppression decide what is drawn.
    SetWindowPos(mHwnd, nullptr, 0, 0, 0, 0,
      SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  }

  void setCursor(Window::Cursor cursor) override {
    mCursor = loadCursor(cursor);
    if (mHwnd != nullptr && mCursor != nullptr) ::SetCursor(mCursor);
  }

  void setOpacity(float opacity) override {
    mOpacity = std::clamp(opacity, 0.0f, 1.0f);
    if (mHwnd == nullptr) return;
    const LONG_PTR style = GetWindowLongPtrW(mHwnd, GWL_EXSTYLE);
    if (mOpacity >= 1.0f) {
      if (mLayered) {
        SetWindowLongPtrW(mHwnd, GWL_EXSTYLE, style & ~WS_EX_LAYERED);
        mLayered = false;
      }
      return;
    }
    if ((style & WS_EX_LAYERED) == 0) {
      SetWindowLongPtrW(mHwnd, GWL_EXSTYLE, style | WS_EX_LAYERED);
      mLayered = true;
    }
    SetLayeredWindowAttributes(mHwnd, 0,
      static_cast<BYTE>(std::lround(mOpacity * 255.0f)), LWA_ALPHA);
  }

  [[nodiscard]] bool supportsBackdrop(const Window::Backdrop backdrop) const override {
    return backdrop == Window::Backdrop::None || backdrop == Window::Backdrop::Mica ||
           backdrop == Window::Backdrop::Acrylic;
  }

  void setBackdrop(Window::Backdrop backdrop) override {
    mBackdrop = backdrop;
    applyDwmAppearance();
  }

  void applyDwmAppearance() {
    if (mHwnd == nullptr) return;
    // DWMWA_USE_IMMERSIVE_DARK_MODE is Windows 10 1809+; older systems simply ignore the call.
    const BOOL dark = prefersDarkAppearance() ? TRUE : FALSE;
    DwmSetWindowAttribute(mHwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    // Rounded corners are a Windows 11 preference; a custom client frame still draws its own radius.
    const DWORD corner = 2 /*DWMWCP_ROUND*/;
    DwmSetWindowAttribute(mHwnd, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &corner, sizeof(corner));
    // DWMWA_SYSTEMBACKDROP_TYPE is Windows 11 22H2+; a failed call is the documented no-op.
    const int backdrop = mBackdrop == Window::Backdrop::Mica
                           ? 2
                           : (mBackdrop == Window::Backdrop::Acrylic ? 3 : 1);
    DwmSetWindowAttribute(mHwnd, 38 /*DWMWA_SYSTEMBACKDROP_TYPE*/, &backdrop, sizeof(backdrop));
  }

  [[nodiscard]] static UINT taskbarButtonCreatedMessage() {
    static const UINT message = RegisterWindowMessageW(L"TaskbarButtonCreated");
    return message;
  }

  bool ensureTaskbar() {
    if (mTaskbar != nullptr) return true;
    if (mHwnd == nullptr) return false;
    ComPtr<ITaskbarList3> taskbar;
    if (FAILED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
      IID_PPV_ARGS(&taskbar))) || taskbar == nullptr) {
      return false;
    }
    if (FAILED(taskbar->HrInit())) return false;
    mTaskbar = std::move(taskbar);
    return true;
  }

  void applyThumbnailButtons() {
    if (mTaskbar == nullptr || mHwnd == nullptr) return;
    std::vector<THUMBBUTTON> buttons;
    buttons.reserve(mThumbnailButtons.size());
    for (size_t index = 0; index < mThumbnailButtons.size(); ++index) {
      THUMBBUTTON button{};
      button.dwMask = THB_ICON | THB_TOOLTIP;
      button.iId = mThumbnailButtons[index].id;
      button.hIcon = mThumbnailIcons[index].get();
      const std::wstring tooltip = utf8ToUtf16(mThumbnailButtons[index].tooltip);
      wcsncpy_s(button.szTip, tooltip.c_str(), _TRUNCATE);
      button.dwFlags = THBF_ENABLED;
      buttons.push_back(button);
    }
    if (buttons.empty()) {
      if (mThumbnailAdded) mTaskbar->ThumbBarAddButtons(mHwnd, 0, nullptr);
      mThumbnailAdded = false;
      return;
    }
    if (!mThumbnailAdded) {
      if (SUCCEEDED(mTaskbar->ThumbBarAddButtons(mHwnd, static_cast<UINT>(buttons.size()),
        buttons.data()))) {
        mThumbnailAdded = true;
      }
      return;
    }
    mTaskbar->ThumbBarUpdateButtons(mHwnd, static_cast<UINT>(buttons.size()), buttons.data());
  }

  void applyTaskbarProgress() {
    if (mTaskbar == nullptr || mHwnd == nullptr) return;
    TBPFLAG flag = TBPF_NOPROGRESS;
    switch (mTaskbarState) {
      case Window::TaskbarProgressState::Normal:
        flag = TBPF_NORMAL;
        break;
      case Window::TaskbarProgressState::Indeterminate:
        flag = TBPF_INDETERMINATE;
        break;
      case Window::TaskbarProgressState::Paused:
        flag = TBPF_PAUSED;
        break;
      case Window::TaskbarProgressState::Error:
        flag = TBPF_ERROR;
        break;
      case Window::TaskbarProgressState::None:
      default:
        flag = TBPF_NOPROGRESS;
        break;
    }
    if (FAILED(mTaskbar->SetProgressState(mHwnd, flag))) return;
    if (flag == TBPF_NORMAL || flag == TBPF_PAUSED || flag == TBPF_ERROR) {
      mTaskbar->SetProgressValue(mHwnd, static_cast<ULONGLONG>(std::lround(mTaskbarValue * 1000.0f)),
        1000);
    }
  }

  [[nodiscard]] bool prefersDarkAppearance() const override {
    DWORD value = 1;
    DWORD size = sizeof(value);
    DWORD type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER,
          L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
          L"AppsUseLightTheme", RRF_RT_REG_DWORD, &type, &value, &size) != ERROR_SUCCESS) {
      return false;
    }
    return value == 0;
  }

  [[nodiscard]] SystemAppearance systemAppearance() const override {
    SystemAppearance appearance;
    appearance.valid = true;
    appearance.preferDark = prefersDarkAppearance();
    // High contrast is a system-wide switch with its own palette; `SPI_GETHIGHCONTRAST` is what the
    // shell's own controls read, and `GetSysColor` returns the palette that goes with it.
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) != FALSE) {
      appearance.highContrast = (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
    }
    // "Animation effects" off means animations should snap, not play. The window applies this
    // process-wide, because an animation starts from a layer that does not know its window.
    BOOL animations = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0) != FALSE) {
      appearance.reduceMotion = animations == FALSE;
    }
    if (appearance.highContrast) {
      const auto toArgb = [](const COLORREF color) noexcept {
        return 0xFF000000u | (static_cast<uint32_t>(GetRValue(color)) << 16) |
               (static_cast<uint32_t>(GetGValue(color)) << 8) | static_cast<uint32_t>(GetBValue(color));
      };
      SystemColors& colors = appearance.colors;
      colors.valid = true;
      colors.window = toArgb(GetSysColor(COLOR_WINDOW));
      colors.windowText = toArgb(GetSysColor(COLOR_WINDOWTEXT));
      colors.buttonFace = toArgb(GetSysColor(COLOR_BTNFACE));
      colors.buttonText = toArgb(GetSysColor(COLOR_BTNTEXT));
      colors.highlight = toArgb(GetSysColor(COLOR_HIGHLIGHT));
      colors.highlightText = toArgb(GetSysColor(COLOR_HIGHLIGHTTEXT));
      colors.grayText = toArgb(GetSysColor(COLOR_GRAYTEXT));
    }
    return appearance;
  }

  void setTaskbarThumbnailButtons(std::vector<Window::TaskbarThumbnailButton> buttons,
    std::function<void(uint32_t)> handler) override {
    mThumbnailIcons.clear();
    mThumbnailButtons.clear();
    mThumbnailHandler = std::move(handler);
    for (const auto& button: buttons) {
      if (button.iconPath.empty()) continue;
      const std::wstring path = utf8ToUtf16(button.iconPath);
      HICON icon = static_cast<HICON>(LoadImageW(nullptr, path.c_str(), IMAGE_ICON, 0, 0,
        LR_LOADFROMFILE | LR_DEFAULTSIZE));
      if (icon == nullptr) continue;
      mThumbnailIcons.emplace_back(icon);
      mThumbnailButtons.push_back(button);
    }
    if (ensureTaskbar()) applyThumbnailButtons();
  }

  void setTaskbarOverlayIcon(std::string_view path, std::string_view description) override {
    if (mHwnd == nullptr || !ensureTaskbar()) return;
    HICON icon = nullptr;
    if (!path.empty()) {
      const std::wstring wide = utf8ToUtf16(std::string(path));
      icon = static_cast<HICON>(LoadImageW(nullptr, wide.c_str(), IMAGE_ICON, 0, 0,
        LR_LOADFROMFILE | LR_DEFAULTSIZE));
      if (icon == nullptr) return;
    }
    mOverlayIcon.reset(icon);
    const std::wstring tip = utf8ToUtf16(std::string(description));
    mTaskbar->SetOverlayIcon(mHwnd, mOverlayIcon.get(), tip.empty() ? nullptr : tip.c_str());
  }

  void setTaskbarProgress(Window::TaskbarProgressState state, float value) override {
    mTaskbarState = state;
    mTaskbarValue = std::clamp(value, 0.0f, 1.0f);
    if (ensureTaskbar()) applyTaskbarProgress();
  }

  void requestUserAttention(const bool critical) override {
    if (mHwnd == nullptr) return;
    FLASHWINFO info{};
    info.cbSize = sizeof(info);
    info.hwnd = mHwnd;
    info.dwFlags = FLASHW_TRAY | (critical ? FLASHW_TIMERNOFG : 0);
    info.uCount = critical ? 0 : 3;
    info.dwTimeout = 0;
    FlashWindowEx(&info);
  }

  void setAlwaysOnTop(bool onTop) override {
    if (mHwnd == nullptr) return;
    SetWindowPos(mHwnd, onTop ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
      SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  }

  void setFullscreen(const bool fullscreen) override {
    if (mHwnd == nullptr) return;
    if (fullscreen && !mFullscreen) {
      GetWindowRect(mHwnd, &mRestoreRect);
      mRestoreStyle = GetWindowLongPtrW(mHwnd, GWL_STYLE);
      MONITORINFO monitor{};
      monitor.cbSize = sizeof(monitor);
      GetMonitorInfoW(MonitorFromWindow(mHwnd, MONITOR_DEFAULTTONEAREST), &monitor);
      SetWindowLongPtrW(mHwnd, GWL_STYLE, (mRestoreStyle & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
      SetWindowPos(mHwnd, HWND_TOP, monitor.rcMonitor.left, monitor.rcMonitor.top,
        monitor.rcMonitor.right - monitor.rcMonitor.left,
        monitor.rcMonitor.bottom - monitor.rcMonitor.top,
        SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
      mFullscreen = true;
    } else if (!fullscreen && mFullscreen) {
      SetWindowLongPtrW(mHwnd, GWL_STYLE, mRestoreStyle);
      SetWindowPos(mHwnd, nullptr, mRestoreRect.left, mRestoreRect.top,
        mRestoreRect.right - mRestoreRect.left, mRestoreRect.bottom - mRestoreRect.top,
        SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
      mFullscreen = false;
    }
  }

  [[nodiscard]] Rect screenBounds() const override {
    if (mHwnd == nullptr) return Rect{};
    RECT rectangle{};
    GetWindowRect(mHwnd, &rectangle);
    return Rect::MakeLTRB(static_cast<float>(rectangle.left), static_cast<float>(rectangle.top),
      static_cast<float>(rectangle.right), static_cast<float>(rectangle.bottom));
  }

  /** The key window of the thread, which is what `WM_ACTIVATE` reports. */
  [[nodiscard]] bool isActive() const override {
    return mHwnd != nullptr && GetActiveWindow() == mHwnd;
  }

  /** True between WM_ENTERSIZEMOVE and WM_EXITSIZEMOVE, the platform's interactive drag loop. */
  [[nodiscard]] bool isInteractivelyResizing() const override {
    return mInSizeMove;
  }

  /**
   * True when the cursor is anywhere inside the window rectangle, client or non-client.
   *
   * The non-client band matters for a client-decorated window: its caption is the application's own
   * chrome even though Win32 answers `HTCAPTION` there, so moving onto it must not count as leaving.
   */
  [[nodiscard]] bool cursorInsideWindow() const {
    if (mHwnd == nullptr) return false;
    POINT point{};
    RECT rectangle{};
    return GetCursorPos(&point) != FALSE && GetWindowRect(mHwnd, &rectangle) != FALSE &&
           PtInRect(&rectangle, point) != FALSE;
  }

  /** Reports window-level pointer presence once per transition; the window deduplicates as well. */
  void setPointerInside(const bool inside, WindowHost& host) {
    if (mPointerInside == inside) return;
    mPointerInside = inside;
    if (inside) {
      host.platformPointerEntered();
    } else {
      host.platformPointerLeft();
    }
  }

  void raise() override {
    if (mHwnd == nullptr) return;
    SetWindowPos(mHwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOOWNERZORDER);
    SetForegroundWindow(mHwnd);
    SetActiveWindow(mHwnd);
  }

  [[nodiscard]] std::string diagnostics() const override {
    return mDiagnostics;
  }

  [[nodiscard]] graphics::gpu::NativeDisplay nativeDisplay() const override {
    graphics::gpu::NativeDisplay native;
    native.kind = graphics::gpu::NativeDisplayKind::Windows;
    native.display = mHwnd;
    return native;
  }

  [[nodiscard]] void* nativeWindow() const override { return mHwnd; }

  [[nodiscard]] backend::Device* device() const override {
    return mSurface != nullptr ? mSurface->device() : nullptr;
  }

  [[nodiscard]] backend::Device* releaseDevice() override {
    return mSurface != nullptr ? mSurface->releaseDevice() : nullptr;
  }

  [[nodiscard]] uint32_t sampleCount() const override {
    return mSurface != nullptr ? mSurface->sampleCount() : 1;
  }

  /** The renderer's last-frame stages; the window surface owns the renderer that produced them. */
  [[nodiscard]] FrameRenderTiming lastFrameRenderTiming() const override {
    if (mSurface == nullptr) return {};
    const graphics::gpu::FrameStages stages = mSurface->lastFrameStages();
    return FrameRenderTiming{ stages.record, stages.execute, mSurface->lastFrameGpuMilliseconds(),
                              stages.total, mSurface->residentBytes() };
  }

  /** True when the granted swapchain presents PQ numbers rather than sRGB. */
  [[nodiscard]] bool outputIsHdr() const override {
    return mSurface != nullptr &&
           mSurface->displayColorSpace() == backend::SwapchainColorSpace::Hdr10Pq;
  }

  [[nodiscard]] bool textServicesActive() const override { return mTsf != nullptr; }

  std::unique_ptr<platform::WindowExtension> createExtension(Window& window) override {
    return std::make_unique<win32::Win32WindowExtension>(window);
  }

  bool setCaptureExclusion(const bool enabled) override {
    if (mHwnd == nullptr) return false;
    DWORD affinity = enabled ? 0x00000011u /* WDA_EXCLUDEFROMCAPTURE */ : WDA_NONE;
    if (SetWindowDisplayAffinity(mHwnd, affinity) == FALSE && enabled) {
      affinity = WDA_MONITOR;
      if (SetWindowDisplayAffinity(mHwnd, affinity) == FALSE) return false;
    }
    return true;
  }

  [[nodiscard]] bool captureExclusion() const override {
    if (mHwnd == nullptr) return false;
    DWORD affinity = WDA_NONE;
    if (GetWindowDisplayAffinity(mHwnd, &affinity) == FALSE) return false;
    return affinity != WDA_NONE;
  }

  void announceAccessibility(const std::string_view message) override {
    if (mHwnd == nullptr || mAccessibilityProvider == nullptr || message.empty()) return;
    if (UiaClientsAreListening() == FALSE) return;
    IRawElementProviderSimple* provider = nullptr;
    if (FAILED(UiaHostProviderFromHwnd(mHwnd, &provider)) || provider == nullptr) return;
    const std::wstring wide = utf8ToUtf16(std::string(message));
    BSTR display = SysAllocStringLen(wide.data(), static_cast<UINT>(wide.size()));
    BSTR activity = SysAllocString(L"CoralUI");
    if (display != nullptr) {
      UiaRaiseNotificationEvent(provider, NotificationKind_ActionCompleted,
        NotificationProcessing_ImportantMostRecent, display, activity);
    }
    if (activity != nullptr) SysFreeString(activity);
    if (display != nullptr) SysFreeString(display);
    provider->Release();
  }

  void setPowerEventHandler(Window::PowerEventHandler handler) override {
    mPowerEventHandler = std::move(handler);
  }

  void onFocusChanged(Layer* focused) override {
    if (mTsf != nullptr) {
      const bool text = dynamic_cast<TextInput*>(focused) != nullptr;
      if (text) mTsf->syncFromTarget();
      mTsf->setFocus(text);
    }
    WindowPlatform::onFocusChanged(focused);
  }

  void updateImeCursorRect(const Rect& rect) override {
    if (mHwnd == nullptr || rect.getWidth() <= 0.0f || rect.getHeight() <= 0.0f) {
      return;
    }
    const HIMC context = ImmGetContext(mHwnd);
    if (context == nullptr) {
      return;
    }
    const LONG x = static_cast<LONG>(std::lround(rect.getLeft() * mDpiScale));
    const LONG y = static_cast<LONG>(std::lround(rect.getTop() * mDpiScale));
    COMPOSITIONFORM composition{};
    composition.dwStyle = CFS_POINT;
    composition.ptCurrentPos = { x, y };
    ImmSetCompositionWindow(context, &composition);
    CANDIDATEFORM candidate{};
    candidate.dwStyle = CFS_CANDIDATEPOS;
    candidate.ptCurrentPos = { x, y };
    ImmSetCandidateWindow(context, &candidate);
    ImmReleaseContext(mHwnd, context);
  }

private:
  bool createSurface() {
    graphics::gpu::WindowSurface::Configuration configuration;
    configuration.jobSystem = mOptions.jobSystem;
    configuration.hdrOutput = mOptions.hdrOutput;
    configuration.nativeWindow = mHwnd;
    // The WGL backend needs the window's device context as well as its HWND. Without it the
    // OpenGL platform reports InvalidArgument and a Vulkan-less build cannot create a native window.
    if (!mHdc) {
      mHdc.reset(GetDC(mHwnd));
    }
    configuration.nativeDisplay = mHdc.get();
    configuration.width = static_cast<uint32_t>(mWidth);
    configuration.height = static_cast<uint32_t>(mHeight);
    configuration.sampleCount = 1;
    configuration.presentMode = backend::PresentMode::Mailbox;
    configuration.preferred = toBackend(mOptions.rendererApi);
    configuration.enableValidation = mOptions.enableValidation;
    // A failure here used to leave only 'no window surface' behind; keep the reason so a dropped
    // surface (a compositor that will not configure a second window, a backend without support)
    // reports what actually refused it.
    std::string reason;
    // The device's own messages are where the VkResult/EGL error code lands; collect them so a surface
    // that fails to come back says why instead of only that it is gone.
    configuration.diagnosticsCallback = [](backend::MessageSeverity severity, const char* message, void* data) {
      if (severity < backend::MessageSeverity::Error || message == nullptr) return;
      auto* sink = static_cast<std::string*>(data);
      if (!sink->empty()) *sink += "; ";
      *sink += message;
    };
    configuration.diagnosticsUserData = &reason;
    mSurface = mSharedDevice != nullptr
      ? graphics::gpu::WindowSurface::makeOn(mSharedDevice, configuration, &reason)
      : graphics::gpu::WindowSurface::make(configuration, &reason);
    if (mSurface == nullptr) mDiagnostics = reason;
    return mSurface != nullptr;
  }

  void setAccessibilityTreeProvider(std::function<AccessibilityNode()> provider,
    AccessibilityActionInvoker invoker) override {
    mAccessibilityProvider = std::move(provider);
    mAccessibilityInvoker = std::move(invoker);
  }

  void raiseAccessibilityFocusEvent() override {
    if (!mAccessibilityProvider || mHwnd == nullptr) return;
    const bool uiaLog = std::getenv("CORAL_UI_UIA_LOG") != nullptr;
    AccessibilityNode snapshot = mAccessibilityProvider();
    std::string path;
    const auto findFocused = [&path](const auto& self, const AccessibilityNode& node) -> void {
      if (node.focused) {
        path = node.path;
        return;
      }
      for (const AccessibilityNode& child: node.children) self(self, child);
    };
    findFocused(findFocused, snapshot);
    if (path.empty()) return;
    auto* element = static_cast<IRawElementProviderSimple*>(
      createUiaElementProvider(mHwnd, std::move(snapshot), path));
    if (element != nullptr) {
      // UIA_AutomationFocusChangedEventId, defined in the client header rather than the provider one.\n      UiaRaiseAutomationEvent(element, 20005);
      element->Release();
    }
    ::NotifyWinEvent(EVENT_OBJECT_FOCUS, mHwnd, OBJID_CLIENT, 0);
    if (uiaLog) std::fprintf(stderr, "[uia] focus event path=%s\n", path.c_str());
  }

  void raiseAccessibilityPropertyEvent(const std::string_view path, const AccessibilityEvent event) override {
    if (!mAccessibilityProvider || mHwnd == nullptr) return;
    if (event == AccessibilityEvent::ChildrenAdded || event == AccessibilityEvent::ChildrenRemoved) {
      // A structure change is raised on the parent element: the new/removed child does not exist in the
      // previous snapshot, so it cannot be addressed as an element yet.
      AccessibilityNode snapshot = mAccessibilityProvider();
      auto* element = static_cast<IRawElementProviderSimple*>(
        createUiaElementProvider(mHwnd, std::move(snapshot), std::string(path)));
      if (element == nullptr) return;
      const StructureChangeType change = event == AccessibilityEvent::ChildrenAdded
                                           ? StructureChangeType_ChildAdded
                                           : StructureChangeType_ChildRemoved;
      UiaRaiseStructureChangedEvent(element, change, nullptr, 0);
      element->Release();
      if (std::getenv("CORAL_UI_UIA_LOG")) {
        std::fprintf(stderr, "[uia] structure event path=%s added=%d\n", std::string(path).c_str(),
          event == AccessibilityEvent::ChildrenAdded ? 1 : 0);
      }
      return;
    }
    AccessibilityNode snapshot = mAccessibilityProvider();
    const AccessibilityNode* node = nullptr;
    const auto findNode = [&node, &path](const auto& self, const AccessibilityNode& current) -> void {
      if (current.path == path) {
        node = &current;
        return;
      }
      for (const AccessibilityNode& child: current.children) {
        if (node == nullptr) self(self, child);
      }
    };
    findNode(findNode, snapshot);
    if (node == nullptr) return;
    auto* element = static_cast<IRawElementProviderSimple*>(
      createUiaElementProvider(mHwnd, snapshot, std::string(path)));
    if (element == nullptr) return;

    VARIANT oldValue;
    VARIANT newValue;
    VariantInit(&oldValue);
    VariantInit(&newValue);
    PROPERTYID propertyId = 30045; // UIA_ValueValuePropertyId
    if (event == AccessibilityEvent::ToggleChanged) {
      propertyId = 30086; // UIA_ToggleToggleStatePropertyId
      newValue.vt = VT_I4;
      newValue.lVal = node->selected ? 1 : 0;
    } else if (event == AccessibilityEvent::Selected) {
      propertyId = 30079; // UIA_SelectionItemIsSelectedPropertyId
      newValue.vt = VT_BOOL;
      newValue.boolVal = node->selected ? VARIANT_TRUE : VARIANT_FALSE;
    } else if (event == AccessibilityEvent::EnabledChanged) {
      propertyId = 30010; // UIA_IsEnabledPropertyId
      newValue.vt = VT_BOOL;
      newValue.boolVal = node->enabled ? VARIANT_TRUE : VARIANT_FALSE;
    } else {
      const int wideLength = ::MultiByteToWideChar(CP_UTF8, 0, node->value.c_str(),
        static_cast<int>(node->value.size()), nullptr, 0);
      std::wstring wide(static_cast<std::size_t>(wideLength), L'\0');
      if (wideLength > 0) {
        ::MultiByteToWideChar(CP_UTF8, 0, node->value.c_str(),
          static_cast<int>(node->value.size()), wide.data(), wideLength);
      }
      newValue.vt = VT_BSTR;
      newValue.bstrVal = ::SysAllocStringLen(wide.data(), static_cast<UINT>(wide.size()));
    }
    UiaRaiseAutomationPropertyChangedEvent(element, propertyId, oldValue, newValue);
    VariantClear(&newValue);
    element->Release();
    if (std::getenv("CORAL_UI_UIA_LOG")) {
      std::fprintf(stderr, "[uia] property event path=%s property=%ld\n", std::string(path).c_str(),
        static_cast<long>(propertyId));
    }
  }

  /**
   * The frame geometry, answered before the host exists.
   *
   * Win32 asks for the non-client area while `CreateWindowExW` runs and again for every
   * `SWP_FRAMECHANGED`; neither needs the layer tree, and at that point the window procedure cannot even
   * see the platform during creation. Answering here is what makes a client-decorated window keep the
   * frame the application asked for instead of the native title bar DefWindowProc computed.
   */
  [[nodiscard]] static std::optional<LRESULT> clientFrameMessage(Win32Platform* platform, HWND hwnd,
      const UINT message, const WPARAM wParam, const LPARAM lParam) {
    if (platform == nullptr || !platform->mClientDecorations) return std::nullopt;
    // The themed non-client painting. Explorer asks a window to draw a caption and frame through
    // these undocumented messages when activation or the theme changes, and a client-decorated window
    // that lets DefWindowProc paint them gets a native title bar drawn on top of its own header.
    constexpr UINT kDrawCaption = 0x00AE;  // WM_NCUAHDRAWCAPTION
    constexpr UINT kDrawFrame = 0x00AF;    // WM_NCUAHDRAWFRAME
    if (message == kDrawCaption || message == kDrawFrame) return 0;
    if (message == WM_NCPAINT) return 0;
    if (message == WM_NCACTIVATE) return TRUE;
    if (message != WM_NCCALCSIZE || wParam == FALSE) return std::nullopt;
    // A maximized window is inflated by the resize border on every side, so a client area that covers
    // the whole window loses those pixels off-screen. Inflate the client rect back by the border, which
    // is what every custom-chrome application does.
    if (IsZoomed(hwnd)) {
      auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
      const int borderX = GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
      const int borderY = GetSystemMetrics(SM_CYSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER);
      params->rgrc[0].left += borderX;
      params->rgrc[0].right -= borderX;
      params->rgrc[0].top += borderY;
      params->rgrc[0].bottom -= borderY;
    }
    return 0;
  }

  static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    // Adopt the platform from the creation parameter before any other message: the first
    // WM_NCCALCSIZE arrives inside CreateWindowExW, before the creation call returns and before the
    // explicit GWLP_USERDATA store below it.
    if (message == WM_NCCREATE) {
      const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* platform = reinterpret_cast<Win32Platform*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (const auto frame = clientFrameMessage(platform, hwnd, message, wParam, lParam)) {
      return *frame;
    }
    if (platform == nullptr || platform->mHost == nullptr) {
      return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    WindowHost& host = *platform->mHost;
    if (message == taskbarButtonCreatedMessage()) {
      if (platform->ensureTaskbar()) {
        platform->applyTaskbarProgress();
        platform->applyThumbnailButtons();
      }
      return 0;
    }
    if (message == WM_DROPFILES) {
      const auto drop = reinterpret_cast<HDROP>(wParam);
      const UINT count = DragQueryFileW(drop, 0xFFFFFFFFu, nullptr, 0);
      POINT point{};
      DragQueryPoint(drop, &point);
      DropEvent event;
      event.position = { static_cast<float>(point.x), static_cast<float>(point.y) };
      for (UINT index = 0; index < count; ++index) {
        const UINT length = DragQueryFileW(drop, index, nullptr, 0);
        if (length == 0) continue;
        std::wstring path(static_cast<size_t>(length) + 1, L'\0');
        DragQueryFileW(drop, index, path.data(), length + 1);
        path.resize(length);
        event.paths.push_back(utf16ToUtf8(path));
      }
      DragFinish(drop);
      host.dispatchDrop(event);
      return 0;
    }
    switch (message) {
      case WM_GETOBJECT: {
        // UI Automation asks for its root object with UiaRootObjectId; the snapshot is taken here, on
        // the UI thread, and the provider keeps an immutable copy for the calls that follow.
        // On by default: the client handshake is verified (AutomationElement.FromHandle reads the tree
        // and its names/bounds). CORAL_UI_UIA=0 opts out for a product that does not want to expose a
        // provider, e.g. one that ships its own accessibility bridge.
        const char* uiaSetting = std::getenv("CORAL_UI_UIA");
        const bool uiaEnabled = uiaSetting == nullptr || std::string(uiaSetting) != "0";
        const bool uiaLog = std::getenv("CORAL_UI_UIA_LOG") != nullptr;
        if (uiaLog)
          std::fprintf(stderr, "[uia] WM_GETOBJECT lParam=%ld provider=%d\n",
            static_cast<long>(lParam), platform->mAccessibilityProvider ? 1 : 0);
        if (uiaEnabled && static_cast<LONG>(lParam) == UiaRootObjectId && platform->mAccessibilityProvider) {
          auto* provider = static_cast<IRawElementProviderSimple*>(
            createUiaRootProvider(hwnd, platform->mAccessibilityProvider(),
              platform->mAccessibilityInvoker));
          if (provider != nullptr) {
            const LRESULT result = UiaReturnRawElementProvider(hwnd, wParam, lParam, provider);
            provider->Release();
            if (uiaLog)
              std::fprintf(stderr, "[uia] provider=%p result=%lld\n", static_cast<void*>(provider),
                static_cast<long long>(result));
            return result;
          }
        }
        break;
      }
      case WM_GETMINMAXINFO: {
        if (platform->mMinWidth > 0 || platform->mMinHeight > 0) {
          auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
          RECT minimum{ 0, 0, std::max(1, platform->mMinWidth), std::max(1, platform->mMinHeight) };
          AdjustWindowRectEx(&minimum, static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_STYLE)), FALSE, 0);
          if (platform->mMinWidth > 0) info->ptMinTrackSize.x = minimum.right - minimum.left;
          if (platform->mMinHeight > 0) info->ptMinTrackSize.y = minimum.bottom - minimum.top;
          return 0;
        }
        break;
      }
      case WM_COMMAND: {
        if (HIWORD(wParam) == THBN_CLICKED) {
          if (platform->mThumbnailHandler) {
            platform->mThumbnailHandler(static_cast<uint32_t>(LOWORD(wParam)));
          }
          return 0;
        }
        if (lParam == 0 && platform->handleMenuCommand(LOWORD(wParam))) return 0;
        break;
      }
      case WM_POWERBROADCAST:
        if (wParam == PBT_APMSUSPEND) {
          if (platform->mPowerEventHandler) platform->mPowerEventHandler(Window::PowerEvent::Suspend);
          return TRUE;
        }
        if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
          if (platform->mPowerEventHandler) platform->mPowerEventHandler(Window::PowerEvent::Resume);
          return TRUE;
        }
        break;
      case WM_WTSSESSION_CHANGE:
        if (wParam == WTS_SESSION_LOCK) {
          if (platform->mPowerEventHandler) platform->mPowerEventHandler(Window::PowerEvent::SessionLock);
        } else if (wParam == WTS_SESSION_UNLOCK) {
          if (platform->mPowerEventHandler) platform->mPowerEventHandler(Window::PowerEvent::SessionUnlock);
        }
        return 0;
      case WM_DISPLAYCHANGE:
        if (platform->mPowerEventHandler) platform->mPowerEventHandler(Window::PowerEvent::DisplayChange);
        break;
      case WM_QUERYENDSESSION:
        return detail::dispatchShouldTerminate() ? TRUE : FALSE;
      case WM_CLOSE:
        host.requestClose();
        return 0;
      case WM_DESTROY:
        host.requestClose();
        PostQuitMessage(0);
        return 0;
      case WM_ERASEBKGND:
        return 1;
      case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(hwnd, &paint);
        EndPaint(hwnd, &paint);
        return 0;
      }
      case WM_SYSCOLORCHANGE:
      case WM_THEMECHANGED:
      case WM_SETTINGCHANGE: {
        // High contrast, the app theme and the animation policy are all system settings: report the
        // event and let the window re-read `systemAppearance()` and apply it. Re-reading is cheap and
        // idempotent, so the many unrelated `WM_SETTINGCHANGE` broadcasts need no filtering by name.
        platform->applyDwmAppearance();
        host.systemAppearanceChanged();
        detail::notifySystemLocaleChanged();
        host.requestFrame();
        return 0;
      }
      case WM_INPUTLANGCHANGE: {
        detail::notifyInputSourceChanged();
        break;
      }
      case WM_DPICHANGED: {
        const UINT dpi = HIWORD(wParam);
        platform->mDpiScale = dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
        // Native child frames are cached in device pixels; force the next sync to reposition them at
        // the new scale even when the logical rectangle did not change.
        ++platform->mNativeViewEpoch;
        platform->mNativeViews.clear();
        const auto* suggested = reinterpret_cast<const RECT*>(lParam);
        if (suggested != nullptr) {
          SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
            suggested->right - suggested->left, suggested->bottom - suggested->top,
            SWP_NOZORDER | SWP_NOACTIVATE);
        }
        // A monitor move can change the DPI without changing the client size, so WM_SIZE is not a
        // reliable place to refresh the UI scale. Re-run layout and present once at the new scale.
        if (platform->mWidth > 0 && platform->mHeight > 0) {
          host.platformResized(platform->mWidth, platform->mHeight);
          host.renderFrameNow();
        }
        return 0;
      }
      case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) {
          // The message's size is a proposal from the window server; read the real client rectangle
          // so the next frame is sized for the window as it is now.
          platform->syncClientSize();
        }
        // Dragging the window to an edge, the native maximize button and ShowWindow() all end up
        // here, so this is the one place that reports the state. X11, Wayland and Cocoa already do.
        host.platformStateChanged(IsZoomed(hwnd) != FALSE, IsIconic(hwnd) != FALSE,
          platform->mFullscreen);
        return 0;
      case WM_ENTERSIZEMOVE:
        SetTimer(hwnd, kResizeTimerId, 16, nullptr);
        platform->mInSizeMove = true;
        host.platformMoveResizeBegan();
        return 0;
      case WM_TIMER:
        if (wParam == kResizeTimerId) {
          host.renderFrameNow();
          return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
      case WM_EXITSIZEMOVE:
        KillTimer(hwnd, kResizeTimerId);
        platform->syncClientSize();
        platform->mInSizeMove = false;
        host.platformMoveResizeEnded();
        host.requestFrame();
        return 0;
      case WM_MOVE:
        // The rectangle the window moved to; the size is unchanged, so this is the only place the
        // application learns about a window drag that does not resize.
        host.platformMoved(platform->screenBounds());
        break;
      case WM_ACTIVATE:
        // LOWORD carries WA_INACTIVE/WA_ACTIVE/WA_CLICKACTIVE; the last two mean the window is key.
        host.platformActiveChanged(LOWORD(wParam) != WA_INACTIVE);
        break;
      case WM_GESTURE: {
        GESTUREINFO info{};
        info.cbSize = sizeof(info);
        if (GetGestureInfo(reinterpret_cast<HGESTUREINFO>(lParam), &info) == FALSE) return 0;
        struct GestureOwner {
          HGESTUREINFO value;
          ~GestureOwner() { if (value != nullptr) CloseGestureInfoHandle(value); }
        } gestureOwner{ reinterpret_cast<HGESTUREINFO>(lParam) };

        GestureEvent event;
        POINT point{ info.ptsLocation.x, info.ptsLocation.y };
        ScreenToClient(hwnd, &point);
        event.position = { static_cast<float>(point.x), static_cast<float>(point.y) };
        if ((info.dwFlags & GF_BEGIN) != 0) event.phase = GesturePhase::Began;
        else if ((info.dwFlags & GF_END) != 0) event.phase = GesturePhase::Ended;
        else event.phase = GesturePhase::Changed;

        switch (info.dwID) {
          case GID_ZOOM:
            event.kind = GestureKind::Magnify;
            if (event.phase == GesturePhase::Began || platform->mGestureZoomStart == 0) {
              platform->mGestureZoomStart = info.ullArguments;
            }
            if (platform->mGestureZoomStart != 0 && info.ullArguments != 0) {
              event.magnitude = static_cast<float>(
                static_cast<double>(info.ullArguments) / platform->mGestureZoomStart - 1.0);
            }
            if (event.phase == GesturePhase::Ended || event.phase == GesturePhase::Cancelled) {
              platform->mGestureZoomStart = 0;
            }
            break;
          case GID_ROTATE:
            event.kind = GestureKind::Rotate;
            event.magnitude = static_cast<float>(
              GID_ROTATE_ANGLE_FROM_ARGUMENT(info.ullArguments) * 180.0 / 3.14159265358979323846);
            break;
          case GID_PAN: {
            event.kind = GestureKind::Swipe;
            if (event.phase == GesturePhase::Began) {
              platform->mGesturePanStart = point;
              event.deltaX = 0.0f;
              event.deltaY = 0.0f;
            } else {
              const float dx = static_cast<float>(point.x - platform->mGesturePanStart.x);
              const float dy = static_cast<float>(point.y - platform->mGesturePanStart.y);
              event.deltaX = std::abs(dx) > 8.0f ? (dx > 0.0f ? 1.0f : -1.0f) : 0.0f;
              event.deltaY = std::abs(dy) > 8.0f ? (dy > 0.0f ? 1.0f : -1.0f) : 0.0f;
            }
            break;
          }
          default:
            return 0;
        }
        if (host.dispatchGesture(event)) return 0;
        return 0;
      }
      case WM_POINTERDOWN:
      case WM_POINTERUPDATE:
      case WM_POINTERUP: {
        // ## Touch and pen arrive as pointer messages, mouse stays on WM_MOUSE
        //
        // With `EnableMouseInPointer` off (the default) the system sends WM_POINTER for touch and pen
        // and WM_MOUSE for a mouse, so the two paths do not double-deliver. Handling WM_POINTER here
        // also stops the system from promoting a touch contact into a synthetic mouse click.
        const UINT32 pointerId = GET_POINTERID_WPARAM(wParam);
        POINTER_INPUT_TYPE pointerType = PT_POINTER;
        if (::GetPointerType(pointerId, &pointerType) == FALSE) return 0;
        POINTER_INFO info{};
        if (::GetPointerInfo(pointerId, &info) == FALSE) return 0;
        if ((info.pointerFlags & POINTER_FLAG_INRANGE) == 0) return 0;
        POINT point = info.ptPixelLocation;
        ScreenToClient(hwnd, &point);
        PointerEvent event;
        event.position = { static_cast<float>(point.x), static_cast<float>(point.y) };
        event.kind = pointerType == PT_TOUCH
                       ? PointerKind::Touch
                       : (pointerType == PT_PEN ? PointerKind::Pen : PointerKind::Mouse);
        event.pointerId = pointerId;
        // Pressure lives on the pen/touch structs, not on the shared pointer info; a mouse has none.
        // A touch contact that reports no pressure is a full contact, while an idle pen reports 0 and
        // that is a real hover.
        event.pressure = 1.0f;
        if (pointerType == PT_PEN) {
          POINTER_PEN_INFO pen{};
          event.pressure = ::GetPointerPenInfo(pointerId, &pen) != FALSE
                             ? std::min(1.0f, static_cast<float>(pen.pressure) / 1024.0f)
                             : 0.0f;
        } else if (pointerType == PT_TOUCH) {
          POINTER_TOUCH_INFO touch{};
          event.pressure = ::GetPointerTouchInfo(pointerId, &touch) != FALSE && touch.pressure > 0
                             ? std::min(1.0f, static_cast<float>(touch.pressure) / 1024.0f)
                             : 1.0f;
        }
        if (message == WM_POINTERDOWN) event.button = PointerButton::Primary;
        host.dispatchPointer(event, message == WM_POINTERDOWN ? 1 : (message == WM_POINTERUP ? 2 : 0));
        return 0;
      }
      case WM_MOUSEMOVE: {
        if (!platform->mTrackingLeave) {
          // Ask Win32 for a WM_MOUSELEAVE: without it a hovered control keeps its hover state after
          // the pointer leaves the window.
          TRACKMOUSEEVENT tracking{ sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0 };
          if (TrackMouseEvent(&tracking) != FALSE) platform->mTrackingLeave = true;
        }
        // A button-held drag captures the pointer and keeps delivering moves outside the client
        // rectangle; presence must not flicker mid-gesture.
        if (GetCapture() != hwnd) {
          platform->setPointerInside(platform->cursorInsideWindow(), host);
        }
        PointerEvent event;
        event.position = { static_cast<float>(GET_X_LPARAM(lParam)),
                           static_cast<float>(GET_Y_LPARAM(lParam)) };
        platform->mLastPointer = event.position;
        host.dispatchPointer(event, 0);
        return 0;
      }
      case WM_MOUSELEAVE: {
        platform->mTrackingLeave = false;
        platform->setPointerInside(platform->cursorInsideWindow(), host);
        PointerEvent event;
        event.position = platform->mLastPointer;
        event.inside = false;
        host.dispatchPointer(event, 0);
        return 0;
      }
      case WM_NCMOUSEMOVE: {
        // ## Caption hover
        //
        // Win32 sends WM_NCMOUSEMOVE, not WM_MOUSEMOVE, while the pointer is over a non-client
        // answer. In a client-decorated window the caption band and the three native button zones
        // are that non-client area, so an application that leaves them empty would never learn the
        // pointer is there and could not draw a hover state. Forward the position to the layer tree
        // exactly like a normal move; a caption that draws its own controls is HTCLIENT there and
        // receives the ordinary WM_MOUSEMOVE path instead, so the native press is never stolen.
        //
        // Presence is tracked before the decoration check: a system-decorated window also has to
        // know that the pointer is on its native caption rather than outside the window.
        platform->setPointerInside(true, host);
        if (!platform->mNcTrackingLeave) {
          // TME_NONCLIENT asks for WM_NCMOUSELEAVE instead of WM_MOUSELEAVE, which is the message
          // that tells the window the pointer left the caption/button area.
          TRACKMOUSEEVENT tracking{ sizeof(TRACKMOUSEEVENT), TME_LEAVE | TME_NONCLIENT, hwnd, 0 };
          if (TrackMouseEvent(&tracking) != FALSE) platform->mNcTrackingLeave = true;
        }
        if (!platform->mClientDecorations) break;
        if (wParam == HTCAPTION || wParam == HTMINBUTTON || wParam == HTMAXBUTTON ||
            wParam == HTCLOSE) {
          POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
          ScreenToClient(hwnd, &point);
          PointerEvent event;
          event.position = { static_cast<float>(point.x), static_cast<float>(point.y) };
          platform->mLastNcPointer = event.position;
          host.dispatchPointer(event, 0);
        }
        return 0;
      }
      case WM_NCMOUSELEAVE: {
        platform->mNcTrackingLeave = false;
        platform->setPointerInside(platform->cursorInsideWindow(), host);
        if (!platform->mClientDecorations) break;
        // The pointer may have crossed into the client area, where the ordinary WM_MOUSEMOVE path
        // owns hover. Only clear it when the cursor is really outside the client rectangle.
        POINT point{};
        RECT client{};
        if (GetCursorPos(&point) != FALSE && ScreenToClient(hwnd, &point) != FALSE &&
            GetClientRect(hwnd, &client) != FALSE && PtInRect(&client, point)) {
          PointerEvent event;
          event.position = { static_cast<float>(point.x), static_cast<float>(point.y) };
          platform->mLastPointer = event.position;
          host.dispatchPointer(event, 0);
          return 0;
        }
        PointerEvent event;
        event.position = platform->mLastNcPointer;
        event.inside = false;
        host.dispatchPointer(event, 0);
        return 0;
      }
      case WM_MOUSEWHEEL:
      case WM_MOUSEHWHEEL: {
        POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        ScreenToClient(hwnd, &point);
        ScrollEvent event;
        event.position = { static_cast<float>(point.x), static_cast<float>(point.y) };
        const float delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA * 48.0f;
        if (message == WM_MOUSEHWHEEL) {
          event.deltaX = delta;
        } else {
          event.deltaY = delta;
        }
        event.timestamp = std::chrono::steady_clock::time_point(
          std::chrono::milliseconds(static_cast<uint64_t>(GetMessageTime())));
        host.dispatchScroll(event);
        return 0;
      }
      case WM_CLIPBOARDUPDATE:
        Clipboard::notifySystemChanged();
        return 0;

      case WM_NCHITTEST: {
        if (!platform->mClientDecorations) break;
        POINT client{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
        ScreenToClient(platform->mHwnd, &client);
        const WindowHit hit = platform->mHost != nullptr
                                ? platform->mHost->dispatchHitTest(
                                  Point{ static_cast<float>(client.x), static_cast<float>(client.y) })
                                : WindowHit::Client;
        switch (hit) {
          case WindowHit::None:
            return HTNOWHERE;
          case WindowHit::Caption:
            return HTCAPTION;
          case WindowHit::Minimize:
            return HTMINBUTTON;
          case WindowHit::Maximize:
            return HTMAXBUTTON;
          case WindowHit::Close:
            return HTCLOSE;
          case WindowHit::ResizeLeft:
            return HTLEFT;
          case WindowHit::ResizeRight:
            return HTRIGHT;
          case WindowHit::ResizeTop:
            return HTTOP;
          case WindowHit::ResizeBottom:
            return HTBOTTOM;
          case WindowHit::ResizeTopLeft:
            return HTTOPLEFT;
          case WindowHit::ResizeTopRight:
            return HTTOPRIGHT;
          case WindowHit::ResizeBottomLeft:
            return HTBOTTOMLEFT;
          case WindowHit::ResizeBottomRight:
            return HTBOTTOMRIGHT;
          case WindowHit::Client:
          default:
            return HTCLIENT;
        }
      }
      case WM_NCRBUTTONUP:
        // A client-decorated window draws the caption itself, so the window menu Windows would show
        // for a native title bar has to be asked for explicitly.
        if (platform->mClientDecorations && wParam == HTCAPTION) {
          HMENU menu = GetSystemMenu(platform->mHwnd, FALSE);
          if (menu != nullptr) {
            SetForegroundWindow(platform->mHwnd);
            POINT point{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            const UINT command = TrackPopupMenuEx(menu,
              TPM_RETURNCMD | TPM_LEFTBUTTON | TPM_RIGHTBUTTON, point.x, point.y,
              platform->mHwnd, nullptr);
            if (command != 0) PostMessageW(platform->mHwnd, WM_SYSCOMMAND, command, 0);
          }
          return 0;
        }
        break;
      case WM_NCLBUTTONDOWN:
        if (platform->mClientDecorations) {
          if (wParam == HTCLOSE) {
            PostMessageW(platform->mHwnd, WM_CLOSE, 0, 0);
            return 0;
          }
          if (wParam == HTMINBUTTON) {
            ShowWindow(platform->mHwnd, SW_MINIMIZE);
            return 0;
          }
          if (wParam == HTMAXBUTTON) {
            ShowWindow(platform->mHwnd, IsZoomed(platform->mHwnd) ? SW_RESTORE : SW_MAXIMIZE);
            return 0;
          }
        }
        break;
      case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && platform->mCursor != nullptr) {
          ::SetCursor(platform->mCursor);
          return TRUE;
        }
        break;
      case WM_CHAR: {
        // WM_CHAR carries one UTF-16 code unit. A non-BMP character arrives as a surrogate pair,
        // so buffer the high half and combine it; an unpaired surrogate is dropped instead of being
        // encoded as an illegal UTF-8 sequence.
        const auto unit = static_cast<uint32_t>(wParam);
        if (unit >= 0xD800u && unit <= 0xDBFFu) {
          platform->mHighSurrogate = static_cast<wchar_t>(unit);
          return 0;
        }
        if (unit >= 0xDC00u && unit <= 0xDFFFu) {
          if (platform->mHighSurrogate != 0) {
            const auto high = static_cast<char32_t>(platform->mHighSurrogate) - 0xD800u;
            const auto low = static_cast<char32_t>(unit) - 0xDC00u;
            platform->mHighSurrogate = 0;
            host.dispatchText(0x10000u + ((high << 10) | low));
          }
          return 0;
        }
        platform->mHighSurrogate = 0;
        if (unit >= 32u && unit != 127u) host.dispatchText(static_cast<char32_t>(unit));
        return 0;
      }
      case WM_UNICHAR:
        if (wParam == UNICODE_NOCHAR) return TRUE;
        if (wParam >= 32u && wParam != 127u) host.dispatchText(static_cast<char32_t>(wParam));
        return 0;
      case WM_IME_STARTCOMPOSITION:
      case WM_IME_ENDCOMPOSITION:
        host.dispatchComposition(std::string());
        return 0;
      case WM_IME_COMPOSITION: {
        const HIMC context = ImmGetContext(hwnd);
        if (context == nullptr) return 0;
        const auto read = [&](const DWORD flag) -> std::string {
          const LONG bytes = ImmGetCompositionStringW(context, flag, nullptr, 0);
          if (bytes <= 0) return {};
          std::wstring wide(static_cast<size_t>(bytes) / sizeof(wchar_t), L'\0');
          ImmGetCompositionStringW(context, flag, wide.data(), bytes);
          return utf16ToUtf8(wide);
        };
        if ((lParam & GCS_RESULTSTR) != 0) host.dispatchCommit(read(GCS_RESULTSTR));
        if ((lParam & GCS_COMPSTR) != 0) host.dispatchComposition(read(GCS_COMPSTR));
        ImmReleaseContext(hwnd, context);
        return 0;
      }
      case WM_LBUTTONDOWN:
      case WM_MBUTTONDOWN:
      case WM_RBUTTONDOWN: {
        PointerEvent event;
        event.position = { static_cast<float>(GET_X_LPARAM(lParam)),
                           static_cast<float>(GET_Y_LPARAM(lParam)) };
        event.button = message == WM_LBUTTONDOWN
                         ? PointerButton::Primary
                         : (message == WM_MBUTTONDOWN
                              ? PointerButton::Middle
                              : PointerButton::Secondary);
        event.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        SetCapture(hwnd);
        host.dispatchPointer(event, 1);
        return 0;
      }
      case WM_LBUTTONUP:
      case WM_MBUTTONUP:
      case WM_RBUTTONUP: {
        PointerEvent event;
        event.position = { static_cast<float>(GET_X_LPARAM(lParam)),
                           static_cast<float>(GET_Y_LPARAM(lParam)) };
        event.button = message == WM_LBUTTONUP
                         ? PointerButton::Primary
                         : (message == WM_MBUTTONUP
                              ? PointerButton::Middle
                              : PointerButton::Secondary);
        host.dispatchPointer(event, 2);
        ReleaseCapture();
        return 0;
      }
      case WM_KEYDOWN:
      case WM_SYSKEYDOWN:
      case WM_KEYUP:
      case WM_SYSKEYUP: {
        KeyEvent event;
        event.key = keyFromVirtualKey(wParam, lParam);
        event.repeat = (lParam & (1 << 30)) != 0;
        event.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        event.control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        event.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        host.dispatchKey(event, message == WM_KEYDOWN || message == WM_SYSKEYDOWN);
        return 0;
      }
      default:
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
    // A case that only breaks (WM_GETOBJECT without a provider, WM_GETMINMAXINFO without minimums)
    // still has to answer the message; falling off the end of a window procedure is undefined.
    return DefWindowProcW(hwnd, message, wParam, lParam);
  }

  Window::Options mOptions;
  backend::Device* mSharedDevice = nullptr;
  HWND mHwnd = nullptr;
  UniqueWindowDc mHdc;
  bool mShown = false;
  bool mComInitialized = false;
  bool mOwnsComApartment = false;
  /** Built by Window so the bridge never walks the layer tree itself; called on the UI thread. */
  std::function<AccessibilityNode()> mAccessibilityProvider;
  AccessibilityActionInvoker mAccessibilityInvoker;
  std::unique_ptr<graphics::gpu::WindowSurface> mSurface;
  WindowHost* mHost = nullptr;
  Window::PowerEventHandler mPowerEventHandler;
  bool mSessionNotificationRegistered = false;
  std::unique_ptr<win32detail::TsfInput> mTsf;
  HCURSOR mCursor = nullptr;
  bool mClientDecorations = false;
  std::shared_ptr<detail::Win32DropTarget> mDropTarget;
  bool mDropTargetReady = false;
  int mWidth = 0;
  int mHeight = 0;
  bool mTrackingLeave = false;
  bool mPointerInside = false;
  Point mLastPointer{};
  /** True while the non-client area asked for WM_NCMOUSELEAVE. */
  bool mNcTrackingLeave = false;
  /** Last non-client pointer position, in client pixels, for the leave event. */
  Point mLastNcPointer{};
  wchar_t mHighSurrogate = 0;
  int mMinWidth = 0;
  int mMinHeight = 0;
  bool mFullscreen = false;
  /** True while the platform is inside its interactive size/move loop (`WM_ENTERSIZEMOVE`). */
  bool mInSizeMove = false;
  bool mLayered = false;
  UniqueIcon mIcon;
  UniqueIcon mOverlayIcon;
  std::vector<UniqueIcon> mThumbnailIcons;
  std::vector<Window::TaskbarThumbnailButton> mThumbnailButtons;
  std::function<void(uint32_t)> mThumbnailHandler;
  bool mThumbnailAdded = false;
  UniqueMenu mMenuBar;
  UniqueAccelerator mMenuAccelerators;
  Window::Backdrop mBackdrop = Window::Backdrop::None;
  std::unordered_map<UINT, std::string> mMenuBarIds;
  std::function<void(std::string_view)> mMenuBarHandler;
  ULONGLONG mGestureZoomStart = 0;
  POINT mGesturePanStart{};
  ComPtr<ITaskbarList3> mTaskbar;
  Window::TaskbarProgressState mTaskbarState = Window::TaskbarProgressState::None;
  float mTaskbarValue = 0.0f;
  float mOpacity = 1.0f;
  LONG_PTR mRestoreStyle = 0;
  RECT mRestoreRect{};
  float mDpiScale = 1.0f;

  struct NativeViewState {
    RECT bounds{};
    bool visible = false;
    UINT epoch = 0;
  };

  std::unordered_map<HWND, NativeViewState> mNativeViews;
  UINT mNativeViewEpoch = 1;
  std::string mDiagnostics;
};

std::unique_ptr<WindowPlatform>
createWin32Platform(const Window::Options& options, backend::Device* sharedDevice, std::string* diagnostics) {
  auto platform = std::make_unique<Win32Platform>(options, sharedDevice);
  if (!platform->initialize(diagnostics)) return nullptr;
  return platform;
}

} // namespace coral::ui::detail
