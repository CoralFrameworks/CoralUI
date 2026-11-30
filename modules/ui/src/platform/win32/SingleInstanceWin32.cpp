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

#include <ui/SingleInstance.h>

#include "ApplicationLifecycleInternal.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <cwctype>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace coral::ui {

namespace {

constexpr const wchar_t* kWindowClass = L"CoralUiSingleInstance";
constexpr DWORD kMagic = 0x53494E47u; // "SING"
constexpr DWORD kVersion = 1;
constexpr DWORD kOpenFiles = 0;
constexpr DWORD kReopen = 1;

struct ActivationHeader {
  DWORD magic = kMagic;
  DWORD version = kVersion;
  DWORD kind = kOpenFiles;
  DWORD length = 0;
};

/** Owns a kernel handle; the destructor closes it exactly once. */
class UniqueHandle final {
 public:
  explicit UniqueHandle(HANDLE value = nullptr) : mValue(value) {}
  ~UniqueHandle() {
    if (mValue != nullptr) CloseHandle(mValue);
  }
  UniqueHandle(const UniqueHandle&) = delete;
  UniqueHandle& operator=(const UniqueHandle&) = delete;
  UniqueHandle(UniqueHandle&& other) noexcept : mValue(other.release()) {}
  UniqueHandle& operator=(UniqueHandle&& other) noexcept {
    if (this != &other) {
      if (mValue != nullptr) CloseHandle(mValue);
      mValue = other.release();
    }
    return *this;
  }

  [[nodiscard]] HANDLE get() const noexcept { return mValue; }
  [[nodiscard]] HANDLE release() noexcept {
    const HANDLE value = mValue;
    mValue = nullptr;
    return value;
  }

 private:
  HANDLE mValue = nullptr;
};

std::wstring utf16(const std::string_view text) {
  if (text.empty()) return {};
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
    static_cast<int>(text.size()), nullptr, 0);
  if (length <= 0) return {};
  std::wstring result(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), length);
  return result;
}

std::string utf8(const std::wstring& text) {
  if (text.empty()) return {};
  const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
    nullptr, 0, nullptr, nullptr);
  if (length <= 0) return {};
  std::string result(static_cast<size_t>(length), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), length,
    nullptr, nullptr);
  return result;
}

std::wstring safeInstanceName(const std::string_view id) {
  std::wstring result = utf16(id);
  for (wchar_t& character: result) {
    if (!std::iswalnum(character) && character != L'.' && character != L'-' && character != L'_') {
      character = L'_';
    }
  }
  if (result.empty()) result = L"default";
  return result;
}

struct Activation {
  std::vector<std::string> files;
  bool reopen = false;
};

LRESULT CALLBACK instanceProc(HWND hwnd, const UINT message, const WPARAM wParam,
    const LPARAM lParam) {
  if (message != WM_COPYDATA) return DefWindowProcW(hwnd, message, wParam, lParam);
  const auto* data = reinterpret_cast<const COPYDATASTRUCT*>(lParam);
  if (data == nullptr || data->dwData != kMagic || data->cbData < sizeof(ActivationHeader) ||
      data->lpData == nullptr) {
    return FALSE;
  }
  ActivationHeader header{};
  std::memcpy(&header, data->lpData, sizeof(header));
  if (header.magic != kMagic || header.version != kVersion ||
      header.length > data->cbData - sizeof(ActivationHeader)) {
    return FALSE;
  }
  const auto* payload = static_cast<const char*>(data->lpData) + sizeof(ActivationHeader);
  if (header.kind == kReopen) {
    detail::dispatchReopen();
    return TRUE;
  }
  std::vector<std::string> files;
  size_t offset = 0;
  while (offset < header.length) {
    const size_t end = std::min<size_t>(header.length, offset + 1);
    if (payload[offset] == '\n') {
      ++offset;
      continue;
    }
    size_t next = offset;
    while (next < header.length && payload[next] != '\n') ++next;
    files.emplace_back(payload + offset, next - offset);
    offset = next < header.length ? next + 1 : next;
  }
  detail::dispatchOpenFiles(std::move(files));
  return TRUE;
}

void registerWindowClass() {
  static std::once_flag once;
  std::call_once(once, [] {
    WNDCLASSEXW description{};
    description.cbSize = sizeof(description);
    description.lpfnWndProc = &instanceProc;
    description.hInstance = GetModuleHandleW(nullptr);
    description.lpszClassName = kWindowClass;
    RegisterClassExW(&description);
  });
}

} // namespace

struct SingleInstance::Impl {
  std::wstring name;
  UniqueHandle mutex;
  HWND window = nullptr;
  bool primary = false;

  ~Impl() {
    if (window != nullptr) DestroyWindow(window);
  }
};

SingleInstance::SingleInstance(std::unique_ptr<Impl> impl) : mImpl(std::move(impl)) {}

SingleInstance::~SingleInstance() = default;

std::unique_ptr<SingleInstance> SingleInstance::acquire(const std::string_view id) {
  const std::wstring name = safeInstanceName(id);
  if (name.empty()) return nullptr;
  const std::wstring mutexName = L"Local\\CoralUI.SingleInstance." + name;
  UniqueHandle mutex(CreateMutexW(nullptr, FALSE, mutexName.c_str()));
  if (mutex.get() == nullptr) return nullptr;
  const bool alreadyExists = GetLastError() == ERROR_ALREADY_EXISTS;

  auto impl = std::make_unique<Impl>();
  impl->name = name;
  impl->mutex = std::move(mutex);
  impl->primary = !alreadyExists;
  if (impl->primary) {
    registerWindowClass();
    impl->window = CreateWindowExW(0, kWindowClass, name.c_str(), WS_OVERLAPPED, 0, 0, 0, 0,
      nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (impl->window == nullptr) return nullptr;
  }
  return std::unique_ptr<SingleInstance>(new SingleInstance(std::move(impl)));
}

bool SingleInstance::isPrimary() const noexcept {
  return mImpl != nullptr && mImpl->primary;
}

bool SingleInstance::activate(const std::vector<std::string>& files) {
  if (mImpl == nullptr) return false;
  if (mImpl->primary) {
    return files.empty() ? detail::dispatchReopen() : detail::dispatchOpenFiles(files);
  }

  HWND window = nullptr;
  for (int attempt = 0; attempt < 50 && window == nullptr; ++attempt) {
    window = FindWindowW(kWindowClass, mImpl->name.c_str());
    if (window == nullptr) Sleep(10);
  }
  if (window == nullptr) return false;

  std::string payload;
  for (const std::string& file: files) {
    payload += file;
    payload.push_back('\n');
  }
  ActivationHeader header;
  header.kind = files.empty() ? kReopen : kOpenFiles;
  header.length = static_cast<DWORD>(payload.size());
  std::vector<char> message(sizeof(header) + payload.size());
  std::memcpy(message.data(), &header, sizeof(header));
  if (!payload.empty()) std::memcpy(message.data() + sizeof(header), payload.data(), payload.size());

  COPYDATASTRUCT data{};
  data.dwData = kMagic;
  data.cbData = static_cast<DWORD>(message.size());
  data.lpData = message.data();
  DWORD_PTR result = 0;
  return SendMessageTimeoutW(window, WM_COPYDATA, 0, reinterpret_cast<LPARAM>(&data),
           SMTO_ABORTIFHUNG, 2000, &result) != 0 && result != 0;
}

} // namespace coral::ui
