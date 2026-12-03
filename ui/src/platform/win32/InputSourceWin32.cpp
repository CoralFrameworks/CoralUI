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

#include <coral/ui/InputSource.h>

#include "Win32SystemMonitor.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <mutex>
#include <string>
#include <utility>

namespace coral::ui {

namespace {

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

std::mutex gHandlerMutex;
std::function<void()> gHandler;

} // namespace anonymous

KeyboardInputSource currentKeyboardInputSource() {
  KeyboardInputSource info;
  const HKL layout = GetKeyboardLayout(0);
  if (layout == nullptr) return info;
  wchar_t klid[KL_NAMELENGTH]{};
  if (GetKeyboardLayoutNameW(klid) != FALSE) info.id = utf8(klid);

  wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
  const LCID lcid = MAKELCID(LOWORD(reinterpret_cast<UINT_PTR>(layout)), SORT_DEFAULT);
  if (GetLocaleInfoW(lcid, LOCALE_SLOCALIZEDLANGUAGENAME, name,
        static_cast<int>(std::size(name))) > 1) {
    info.name = utf8(name);
  }
  if (info.name.empty()) info.name = info.id;
  return info;
}

void setInputSourceChangedHandler(std::function<void()> handler) {
  const std::lock_guard<std::mutex> lock(gHandlerMutex);
  gHandler = std::move(handler);
}

bool supportsInputSourceMonitoring() noexcept {
  return true;
}

namespace detail {

void notifyInputSourceChanged() {
  std::function<void()> handler;
  {
    const std::lock_guard<std::mutex> lock(gHandlerMutex);
    handler = gHandler;
  }
  if (handler) handler();
}

} // namespace detail

} // namespace coral::ui
