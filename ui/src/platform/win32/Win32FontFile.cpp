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

#include "Win32FontFile.h"

#include <coral/graphics/Font.h>
#include <coral/graphics/Typeface.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <string>
#include <vector>

namespace coral::ui::win32detail {

namespace {

/** RAII for a registry key; fonts are the only registry data this file reads. */
class RegistryKey final {
 public:
  explicit RegistryKey(const HKEY key) noexcept : mKey(key) {}
  ~RegistryKey() {
    if (mKey != nullptr) RegCloseKey(mKey);
  }
  RegistryKey(const RegistryKey&) = delete;
  RegistryKey& operator=(const RegistryKey&) = delete;

  [[nodiscard]] HKEY get() const noexcept { return mKey; }

 private:
  HKEY mKey = nullptr;
};

std::wstring lower(std::wstring value) {
  std::transform(value.begin(), value.end(), value.begin(),
    [](const wchar_t character) { return static_cast<wchar_t>(std::towlower(character)); });
  return value;
}

std::wstring windowsFontsDirectory() {
  std::wstring buffer(MAX_PATH, L'\0');
  for (;;) {
    const UINT length = GetWindowsDirectoryW(buffer.data(), static_cast<UINT>(buffer.size()));
    if (length == 0) return {};
    if (length < buffer.size()) {
      buffer.resize(length);
      break;
    }
    buffer.resize(length + 1);
  }
  return buffer + L"\\Fonts\\";
}

std::wstring joinFontsPath(const std::wstring& file) {
  if (file.empty()) return {};
  // Registry data is normally a bare filename, but a full path is legal.
  if (file.find(L":\\") != std::wstring::npos || file.rfind(L"\\\\", 0) == 0) return file;
  return windowsFontsDirectory() + file;
}

std::wstring valueNameFamily(std::wstring name) {
  // The Fonts key normally stores "Segoe UI (TrueType)" / "Segoe UI (OpenType)".
  if (const auto suffix = name.find(L" ("); suffix != std::wstring::npos) name.resize(suffix);
  return name;
}

std::string utf8(const std::wstring& text) {
  if (text.empty()) return {};
  const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
    nullptr, 0, nullptr, nullptr);
  if (size <= 0) return {};
  std::string result(static_cast<size_t>(size), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size,
    nullptr, nullptr);
  return result;
}

} // namespace anonymous

std::wstring fontFilePathForFamily(const std::wstring_view family) {
  const std::wstring wanted = lower(std::wstring(family));
  if (wanted.empty()) return {};

  HKEY raw = nullptr;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", 0,
        KEY_READ | KEY_WOW64_64KEY, &raw) == ERROR_SUCCESS) {
    RegistryKey key(raw);
    DWORD index = 0;
    std::wstring valueName(512, L'\0');
    std::wstring valueData(1024, L'\0');
    for (;;) {
      DWORD nameLength = static_cast<DWORD>(valueName.size());
      DWORD dataLength = static_cast<DWORD>(valueData.size() * sizeof(wchar_t));
      DWORD type = 0;
      const LSTATUS status = RegEnumValueW(key.get(), index++, valueName.data(), &nameLength,
        nullptr, &type, reinterpret_cast<BYTE*>(valueData.data()), &dataLength);
      if (status == ERROR_NO_MORE_ITEMS) break;
      if (status != ERROR_SUCCESS) {
        if (status == ERROR_MORE_DATA) continue;
        break;
      }
      if (type != REG_SZ && type != REG_EXPAND_SZ) continue;
      valueName.resize(nameLength);
      valueData.resize(dataLength / sizeof(wchar_t));
      if (!valueData.empty() && valueData.back() == L'\0') valueData.pop_back();

      const std::wstring candidate = lower(valueNameFamily(valueName));
      if (candidate == wanted || candidate.rfind(wanted + L" ", 0) == 0) {
        const std::wstring path = joinFontsPath(valueData);
        std::error_code error;
        if (!path.empty() && std::filesystem::exists(std::filesystem::path(path), error) && !error) {
          return path;
        }
      }
    }
  }

  // A system without the Fonts key (or a renamed value) still has the default UI face.
  static constexpr const wchar_t* kFallbacks[] = {
    L"segoeui.ttf", L"tahoma.ttf", L"arial.ttf", L"segoeuib.ttf",
  };
  for (const wchar_t* fallback: kFallbacks) {
    const std::wstring path = windowsFontsDirectory() + fallback;
    std::error_code error;
    if (std::filesystem::exists(std::filesystem::path(path), error) && !error) return path;
  }
  return {};
}

std::shared_ptr<const graphics::Font> fontForFamily(const std::wstring_view family,
    const float pointSize) {
  if (pointSize <= 0.0f) return {};
  const std::wstring path = fontFilePathForFamily(family);
  if (path.empty()) return {};
  auto typeface = graphics::Typeface::fromFile(utf8(path));
  if (typeface == nullptr) return {};
  return graphics::Font::create(std::move(typeface), pointSize);
}

} // namespace coral::ui::win32detail
