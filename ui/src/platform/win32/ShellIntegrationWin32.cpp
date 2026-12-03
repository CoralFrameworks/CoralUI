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

#include <coral/ui/platform/win32/ShellIntegration.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "Win32Handles.h"
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <string>

namespace coral::ui {

namespace {

constexpr const wchar_t* kClassesRoot = L"Software\\Classes\\";

std::wstring utf16(const std::string_view text) {
  if (text.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
    nullptr, 0);
  if (length <= 0) return {};
  std::wstring result(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), length);
  return result;
}

/** A per-user registry key with deterministic closing. */
class RegistryKey final {
 public:
  RegistryKey() = default;
  RegistryKey(const RegistryKey&) = delete;
  RegistryKey& operator=(const RegistryKey&) = delete;

  bool create(const std::wstring& path) {
    if (mKey) return true;
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0,
          KEY_SET_VALUE | KEY_CREATE_SUB_KEY, nullptr, &key, nullptr) != ERROR_SUCCESS) {
      return false;
    }
    mKey.reset(key);
    return true;
  }

  bool setString(const wchar_t* name, const std::wstring& value) {
    if (!mKey) return false;
    return RegSetValueExW(mKey.get(), name, 0, REG_SZ,
      reinterpret_cast<const BYTE*>(value.c_str()),
      static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
  }

 private:
  win32detail::UniqueRegistryKey mKey;
};

std::wstring executablePath() {
  wchar_t path[MAX_PATH]{};
  const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
  return length == 0 || length >= MAX_PATH ? std::wstring{} : std::wstring(path, length);
}

std::wstring quoted(const std::wstring& executable) {
  return L"\"" + executable + L"\"";
}

std::string normalizedExtension(std::string extension) {
  if (extension.empty()) return {};
  if (extension.front() != '.') extension.insert(extension.begin(), '.');
  return extension;
}

std::string defaultProgId(const std::string& extension) {
  std::string name = extension;
  if (!name.empty() && name.front() == '.') name.erase(name.begin());
  for (char& character: name) {
    if (!std::isalnum(static_cast<unsigned char>(character)) && character != '_' &&
        character != '-') {
      character = '_';
    }
  }
  return name.empty() ? "Coral" : "Coral." + name;
}

bool writeAssociation(const ShellAssociation& association, const bool url) {
  const std::wstring id = utf16(url ? association.extension
    : normalizedExtension(association.extension));
  if (id.empty()) return false;
  const std::wstring progId = utf16(association.progId.empty()
    ? defaultProgId(url ? association.extension : normalizedExtension(association.extension))
    : association.progId);
  if (progId.empty()) return false;
  const std::wstring executable = association.executable.empty()
    ? executablePath() : utf16(association.executable);
  if (executable.empty()) return false;
  const std::wstring description = association.description.empty()
    ? id : utf16(association.description);
  const std::wstring arguments = association.arguments.empty()
    ? L"\"%1\"" : utf16(association.arguments);
  const std::wstring icon = association.iconPath.empty()
    ? executable : utf16(association.iconPath);

  RegistryKey extensionKey;
  if (!extensionKey.create(kClassesRoot + id)) return false;
  if (!extensionKey.setString(nullptr, description)) return false;
  if (url && !extensionKey.setString(L"URL Protocol", L"")) return false;

  RegistryKey progKey;
  if (!progKey.create(kClassesRoot + progId)) return false;
  if (!progKey.setString(nullptr, description)) return false;

  RegistryKey iconKey;
  if (!iconKey.create(kClassesRoot + progId + L"\\DefaultIcon")) return false;
  if (!iconKey.setString(nullptr, quoted(icon) + L",0")) return false;

  RegistryKey commandKey;
  if (!commandKey.create(kClassesRoot + progId + L"\\shell\\open\\command")) return false;
  if (!commandKey.setString(nullptr, quoted(executable) + L" " + arguments)) return false;

  if (!url) {
    RegistryKey openWith;
    if (!openWith.create(kClassesRoot + id + L"\\OpenWithProgids")) return false;
    if (!openWith.setString(progId.c_str(), L"")) return false;
  }
  return true;
}

std::wstring associationPath(const std::string_view extension, const bool url) {
  const std::string normalized = url ? std::string(extension) : normalizedExtension(
    std::string(extension));
  return normalized.empty() ? std::wstring{} : utf16(std::string("Software\\Classes\\") + normalized);
}

} // namespace

bool registerFileAssociation(const ShellAssociation& association) {
  return writeAssociation(association, false);
}

bool unregisterFileAssociation(const std::string_view extension,
    const std::string_view progId) {
  const std::wstring path = associationPath(extension, false);
  if (path.empty()) return false;
  const std::string normalized = normalizedExtension(std::string(extension));
  const std::wstring id = utf16(progId.empty() ? defaultProgId(normalized) : progId);
  const bool removedExtension = RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str()) == ERROR_SUCCESS;
  const bool removedProgId = id.empty() ||
    RegDeleteTreeW(HKEY_CURRENT_USER, (kClassesRoot + id).c_str()) == ERROR_SUCCESS;
  return removedExtension && removedProgId;
}

bool registerUrlProtocol(const ShellAssociation& association) {
  return writeAssociation(association, true);
}

bool unregisterUrlProtocol(const std::string_view scheme, const std::string_view progId) {
  const std::wstring path = associationPath(scheme, true);
  if (path.empty()) return false;
  const std::wstring id = utf16(progId.empty() ? defaultProgId(std::string(scheme)) : progId);
  const bool removedScheme = RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str()) == ERROR_SUCCESS;
  const bool removedProgId = id.empty() ||
    RegDeleteTreeW(HKEY_CURRENT_USER, (kClassesRoot + id).c_str()) == ERROR_SUCCESS;
  return removedScheme && removedProgId;
}

void notifyShellAssociationsChanged() {
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

} // namespace coral::ui
