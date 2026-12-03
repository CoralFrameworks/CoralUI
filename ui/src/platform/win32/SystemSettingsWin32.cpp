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

#include <coral/ui/SystemSettings.h>

#include "Win32SystemMonitor.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <mutex>
#include <string>
#include <utility>

namespace coral::ui {

namespace {

std::wstring localeInfo(const LCTYPE type) {
  wchar_t buffer[256]{};
  const int length = GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, type, buffer,
    static_cast<int>(std::size(buffer)));
  return length > 1 ? std::wstring(buffer, static_cast<size_t>(length - 1)) : std::wstring();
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

std::mutex gHandlerMutex;
std::function<void()> gHandler;

} // namespace anonymous

SystemLocale currentSystemLocale() {
  SystemLocale info;
  wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
  if (GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) > 1) {
    info.identifier = utf8(name);
  }
  info.language = utf8(localeInfo(LOCALE_SISO639LANGNAME));
  const std::wstring timeFormat = localeInfo(LOCALE_STIMEFORMAT);
  info.uses24HourClock = timeFormat.find(L'H') != std::wstring::npos ||
    timeFormat.find(L'k') != std::wstring::npos;

  // Windows: 0 = Monday ... 6 = Sunday. SystemLocale: 1 = Sunday ... 7 = Saturday.
  wchar_t firstDay[8]{};
  if (GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK, firstDay,
        static_cast<int>(std::size(firstDay))) > 1) {
    wchar_t* end = nullptr;
    const long parsed = std::wcstol(firstDay, &end, 10);
    if (end != firstDay) {
      const int windowsFirst = std::clamp(static_cast<int>(parsed), 0, 6);
      info.firstWeekday = (windowsFirst + 1) % 7 + 1;
    }
  }

  const std::string decimal = utf8(localeInfo(LOCALE_SDECIMAL));
  const std::string grouping = utf8(localeInfo(LOCALE_STHOUSAND));
  if (!decimal.empty()) info.decimalSeparator = decimal;
  if (!grouping.empty()) info.groupingSeparator = grouping;

  for (size_t index = 0; index < info.monthNames.size(); ++index) {
    const std::string month = utf8(localeInfo(static_cast<LCTYPE>(LOCALE_SMONTHNAME1 + index)));
    if (!month.empty()) info.monthNames[index] = month;
  }
  // LOCALE_SABBREVDAYNAME1 is Monday; the public struct is Sunday-first.
  for (size_t index = 0; index < info.weekdayNames.size(); ++index) {
    const LCTYPE type = static_cast<LCTYPE>(
      index == 0 ? LOCALE_SABBREVDAYNAME7 : LOCALE_SABBREVDAYNAME1 + index - 1);
    const std::string day = utf8(localeInfo(type));
    if (!day.empty()) info.weekdayNames[index] = day;
  }
  return info;
}

void setSystemLocaleChangedHandler(std::function<void()> handler) {
  const std::lock_guard<std::mutex> lock(gHandlerMutex);
  gHandler = std::move(handler);
}

bool supportsSystemLocaleMonitoring() noexcept {
  return true;
}

namespace detail {

void notifySystemLocaleChanged() {
  std::function<void()> handler;
  {
    const std::lock_guard<std::mutex> lock(gHandlerMutex);
    handler = gHandler;
  }
  if (handler) handler();
}

} // namespace detail

} // namespace coral::ui
