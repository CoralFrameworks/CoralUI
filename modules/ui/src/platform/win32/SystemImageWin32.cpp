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
 * @file SystemImageWin32.cpp
 *
 * Segoe MDL2 Assets / Segoe Fluent Icons as ordinary Coral images. GDI rasterises one glyph into a
 * 32-bit DIB; the DIB is converted to the same ARGB32 bitmap that `Image::fromBitmap` consumes, so no
 * HWND or platform drawing state escapes this file.
 */

#include <ui/SystemImage.h>

#include <graphics/Bitmap.h>
#include <graphics/Image.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <unordered_map>

namespace coral::ui {

namespace {

/** RAII for the screen DC borrowed while creating the compatible memory DC. */
class ScreenDc final {
 public:
  ScreenDc() : mValue(GetDC(nullptr)) {}
  ~ScreenDc() {
    if (mValue != nullptr) ReleaseDC(nullptr, mValue);
  }
  ScreenDc(const ScreenDc&) = delete;
  ScreenDc& operator=(const ScreenDc&) = delete;

  [[nodiscard]] HDC get() const noexcept { return mValue; }
  explicit operator bool() const noexcept { return mValue != nullptr; }

 private:
  HDC mValue = nullptr;
};
/** RAII for a GDI DC. */
class MemoryDc final {
 public:
  explicit MemoryDc(HDC reference) : mValue(CreateCompatibleDC(reference)) {}
  ~MemoryDc() {
    if (mValue != nullptr) DeleteDC(mValue);
  }
  MemoryDc(const MemoryDc&) = delete;
  MemoryDc& operator=(const MemoryDc&) = delete;

  [[nodiscard]] HDC get() const noexcept { return mValue; }
  explicit operator bool() const noexcept { return mValue != nullptr; }

 private:
  HDC mValue = nullptr;
};

/** RAII for the DIB selected into a memory DC. */
class DibSection final {
 public:
  DibSection(HDC dc, const int width, const int height) : mWidth(width), mHeight(height) {
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height; // top-down, matching Pixmap row order
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* pixels = nullptr;
    mBitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    mPixels = static_cast<uint8_t*>(pixels);
    if (mBitmap != nullptr) {
      std::memset(mPixels, 0, static_cast<size_t>(width) * height * 4);
    }
  }
  ~DibSection() {
    if (mBitmap != nullptr) DeleteObject(mBitmap);
  }
  DibSection(const DibSection&) = delete;
  DibSection& operator=(const DibSection&) = delete;

  [[nodiscard]] HBITMAP bitmap() const noexcept { return mBitmap; }
  [[nodiscard]] uint8_t* pixels() const noexcept { return mPixels; }
  explicit operator bool() const noexcept { return mBitmap != nullptr && mPixels != nullptr; }

 private:
  int mWidth = 0;
  int mHeight = 0;
  HBITMAP mBitmap = nullptr;
  uint8_t* mPixels = nullptr;
};

/** RAII for a GDI font. */
class GdiFont final {
 public:
  GdiFont(const int height, const wchar_t* family) : mValue(CreateFontW(-height, 0, 0, 0,
    FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
    ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, family)) {}
  ~GdiFont() {
    if (mValue != nullptr) DeleteObject(mValue);
  }
  GdiFont(const GdiFont&) = delete;
  GdiFont& operator=(const GdiFont&) = delete;

  [[nodiscard]] HFONT get() const noexcept { return mValue; }
  explicit operator bool() const noexcept { return mValue != nullptr; }

 private:
  HFONT mValue = nullptr;
};

/** RAII for selecting an object into a DC and restoring the previous object. */
class SelectedObject final {
 public:
  SelectedObject(HDC dc, HGDIOBJ object) : mDc(dc), mPrevious(SelectObject(dc, object)) {}
  ~SelectedObject() {
    if (mPrevious != nullptr && mPrevious != HGDI_ERROR) SelectObject(mDc, mPrevious);
  }
  SelectedObject(const SelectedObject&) = delete;
  SelectedObject& operator=(const SelectedObject&) = delete;

 private:
  HDC mDc = nullptr;
  HGDIOBJ mPrevious = nullptr;
};

wchar_t glyphFor(const std::string_view name) {
  // Explicit Segoe codepoint escape: "u:E713", "U+E713" or "0xE713". This lets an application use
  // any Fluent/MDL2 glyph even when it has no curated SF-name mapping.
  if (name.size() >= 3) {
    std::string_view digits;
    if ((name[0] == 'u' || name[0] == 'U') && (name[1] == ':' || name[1] == '+')) {
      digits = name.substr(2);
    } else if (name.size() >= 3 && name[0] == '0' && (name[1] == 'x' || name[1] == 'X')) {
      digits = name.substr(2);
    }
    if (!digits.empty()) {
      char* end = nullptr;
      const std::string text(digits);
      const unsigned long value = std::strtoul(text.c_str(), &end, 16);
      if (end != text.c_str() && *end == '\0' && value > 0 && value <= 0x10FFFF) {
        return static_cast<wchar_t>(value);
      }
    }
  }
  static const std::unordered_map<std::string, wchar_t> kGlyphs = {
    { "gear", 0xE713 }, { "gearshape", 0xE713 }, { "settings", 0xE713 },
    { "trash", 0xE74D }, { "trash.fill", 0xE74D },
    { "plus", 0xE710 }, { "plus.circle", 0xE710 }, { "minus", 0xE738 },
    { "checkmark", 0xE73E }, { "xmark", 0xE711 }, { "close", 0xE711 },
    { "chevron.left", 0xE76B }, { "chevron.right", 0xE76C },
    { "chevron.up", 0xE70E }, { "chevron.down", 0xE70D },
    { "magnifyingglass", 0xE721 }, { "search", 0xE721 },
    { "folder", 0xE8B7 }, { "folder.fill", 0xE8B7 },
    { "doc", 0xE8A5 }, { "document", 0xE8A5 },
    { "play", 0xE768 }, { "play.fill", 0xE768 }, { "pause", 0xE769 }, { "stop", 0xE71A },
    { "house", 0xE80F }, { "home", 0xE80F },
    { "person", 0xE77B }, { "person.fill", 0xE77B },
    { "star", 0xE735 }, { "star.fill", 0xE735 },
    { "heart", 0xEB51 }, { "heart.fill", 0xEB51 },
    { "info", 0xE946 }, { "info.circle", 0xE946 },
    { "warning", 0xE7BA }, { "exclamationmark.triangle", 0xE7BA },
    { "error", 0xEA39 }, { "xmark.octagon", 0xEA39 },
    { "bell", 0xEA8F }, { "bell.fill", 0xEA8F },
    { "calendar", 0xE787 }, { "clock", 0xE823 },
    { "arrow.down", 0xE896 }, { "download", 0xE896 },
    { "arrow.up", 0xE898 }, { "upload", 0xE898 },
    { "square.and.arrow.up", 0xE72D }, { "share", 0xE72D },
    { "link", 0xE71B }, { "pencil", 0xE70F },
    { "doc.on.doc", 0xE8C8 }, { "copy", 0xE8C8 },
    { "clipboard", 0xE77F }, { "paste", 0xE77F },
    { "ellipsis", 0xE712 }, { "more", 0xE712 },
    { "menu", 0xE700 }, { "line.3.horizontal", 0xE700 },
    { "gearshape.fill", 0xE713 }, { "trash.fill", 0xE74D },
    { "checkmark.circle", 0xE73E }, { "checkmark.circle.fill", 0xE73E },
    { "xmark.circle", 0xE711 }, { "xmark.circle.fill", 0xE711 },
    { "arrow.clockwise", 0xE72C }, { "arrow.triangle.2.circlepath", 0xE72C },
    { "square.and.arrow.down", 0xE896 }, { "square.and.arrow.up.fill", 0xE72D },
    { "rectangle.portrait.and.arrow.right", 0xE8A7 },
    { "sidebar.left", 0xE700 }, { "sidebar.right", 0xE701 },
    { "house.fill", 0xE80F }, { "doc.fill", 0xE8A5 }, { "folder.fill", 0xE8B7 },
    { "person.fill", 0xE77B }, { "star.fill", 0xE735 }, { "heart.fill", 0xEB51 },
    { "bell.fill", 0xEA8F }, { "clock.fill", 0xE823 }, { "calendar.fill", 0xE787 },
    { "play.circle", 0xE768 }, { "play.circle.fill", 0xE768 },
    { "pause.circle", 0xE769 }, { "pause.circle.fill", 0xE769 },
    { "stop.circle", 0xE71A }, { "stop.circle.fill", 0xE71A },
    { "arrow.left", 0xE72B }, { "arrow.right", 0xE72A },
    { "arrow.up", 0xE74A }, { "arrow.down", 0xE74B },
    { "checkmark.circle.fill", 0xE73E }, { "exclamationmark.triangle.fill", 0xE7BA },
    { "info.circle.fill", 0xE946 }, { "plus.circle.fill", 0xE710 },
    { "minus.circle.fill", 0xE738 }, { "xmark.circle.fill", 0xE711 },
    { "ellipsis.circle.fill", 0xE712 }, { "list.bullet", 0xE8FD },
    { "wrench", 0xE90F }, { "hammer", 0xE90F }, { "scissors", 0xE8C6 },
    { "paperclip", 0xE723 }, { "wifi", 0xE701 }, { "bluetooth", 0xE702 },
    { "battery", 0xE83F }, { "power", 0xE7E8 }, { "sun.max.fill", 0xE706 },
    { "moon.fill", 0xE708 }, { "cloud.fill", 0xE753 }, { "flag.fill", 0xE7C1 },
    { "tag.fill", 0xE8EC }, { "bookmark.fill", 0xE8A4 }, { "book.fill", 0xE8A5 },
    { "map.fill", 0xE707 }, { "mappin", 0xE707 }, { "paperplane.fill", 0xE724 },
    { "envelope.fill", 0xE715 }, { "phone.fill", 0xE717 }, { "message.fill", 0xE8BD },
    { "printer.fill", 0xE749 }, { "display", 0xE7F4 }, { "keyboard", 0xE765 },
    { "gamecontroller.fill", 0xE7FC }, { "headphones", 0xE7F6 }, { "iphone", 0xE8EA },
    { "apps", 0xE71D }, { "arrow.uturn.left", 0xE7A7 }, { "arrow.uturn.right", 0xE7A6 },
    { "arrow.up.arrow.down", 0xE70D }, { "chevron.left.2", 0xE76B },
    { "chevron.right.2", 0xE76C }, { "chevron.up.chevron.down", 0xE70D },
  };
  const auto found = kGlyphs.find(std::string(name));
  return found != kGlyphs.end() ? found->second : L'\0';
}

bool systemIconFontFileExists(std::wstring* family) {
  wchar_t windows[MAX_PATH]{};
  const UINT length = GetWindowsDirectoryW(windows, MAX_PATH);
  if (length == 0) return false;
  const std::filesystem::path fonts = std::filesystem::path(windows) / L"Fonts";
  for (const auto& entry: { std::make_pair(L"SegoeIcons.ttf", L"Segoe Fluent Icons"),
         std::make_pair(L"segmdl2.ttf", L"Segoe MDL2 Assets") }) {
    std::error_code error;
    if (std::filesystem::exists(fonts / entry.first, error) && !error) {
      if (family != nullptr) *family = entry.second;
      return true;
    }
  }
  return false;
}

} // namespace anonymous

graphics::Image systemSymbolImage(const std::string_view name, const SystemImageOptions& options) {
  const wchar_t glyph = glyphFor(name);
  if (glyph == L'\0') return {};
  std::wstring family;
  if (!systemIconFontFileExists(&family)) return {};
  const float scale = options.scale > 0.0f ? options.scale : 2.0f;
  const int size = std::clamp(static_cast<int>(std::lround(options.pointSize * scale)), 1, 256);
  if (size <= 0) return {};

  const ScreenDc screen;
  if (!screen) return {};
  const MemoryDc dc(screen.get());
  if (!dc) return {};
  const DibSection dib(dc.get(), size, size);
  if (!dib) return {};
  const GdiFont font(size, family.c_str());
  if (!font) return {};
  {
    const SelectedObject selectDib(dc.get(), dib.bitmap());
    const SelectedObject selectFont(dc.get(), font.get());
    SetBkMode(dc.get(), TRANSPARENT);
    SetTextColor(dc.get(), RGB(255, 255, 255));
    RECT rectangle{ 0, 0, size, size };
    const wchar_t text[] = { glyph, L'\0' };
    DrawTextW(dc.get(), text, 1, &rectangle,
      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
  }

  graphics::Color tint = graphics::Color::White();
  if (options.tint.has_value()) tint = *options.tint;
  graphics::Bitmap bitmap = graphics::Bitmap::allocate(size, size);
  if (bitmap.isEmpty()) return {};
  graphics::Pixmap pixels = bitmap.makePixmap();
  const uint8_t* source = dib.pixels();
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const size_t offset = (static_cast<size_t>(y) * size + x) * 4;
      const uint8_t blue = source[offset + 0];
      const uint8_t green = source[offset + 1];
      const uint8_t red = source[offset + 2];
      const uint8_t alpha = std::max({ red, green, blue });
      if (alpha == 0) continue;
      const auto channel = [&](const float value) {
        return static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
      };
      pixels.setPixelARGB32(x, y, (static_cast<uint32_t>(alpha) << 24) |
          (static_cast<uint32_t>(channel(tint.red)) << 16) |
          (static_cast<uint32_t>(channel(tint.green)) << 8) |
          static_cast<uint32_t>(channel(tint.blue)));
    }
  }
  return graphics::Image::fromBitmap(bitmap);
}

bool supportsSystemSymbols() noexcept {
  return systemIconFontFileExists(nullptr);
}

} // namespace coral::ui
