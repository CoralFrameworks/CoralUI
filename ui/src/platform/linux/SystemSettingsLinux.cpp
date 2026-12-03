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

#include <clocale>
#include <cstdlib>
#include <cstring>

#include <langinfo.h>
#include <locale.h>

#include <array>
#include <string>

namespace coral::ui {

namespace {

std::string fromEnvironment() {
  for (const char* name: { "LC_ALL", "LC_TIME", "LANG" }) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') continue;
    std::string tag(value);
    if (const std::size_t cut = tag.find('.'); cut != std::string::npos) tag.resize(cut);
    if (const std::size_t cut = tag.find('@'); cut != std::string::npos) tag.resize(cut);
    for (char& character: tag) {
      if (character == '_') character = '-';
    }
    if (tag == "C" || tag == "POSIX" || tag.empty()) continue;
    return tag;
  }
  return {};
}

/** First day of the week (1 = Sunday) for the locale's territory, from CLDR's common conventions. */
int firstWeekdayFor(const std::string& identifier) {
  const std::size_t separator = identifier.find('-');
  const std::string country = separator == std::string::npos ? std::string()
    : identifier.substr(separator + 1);
  // Sunday-first territories. Everything else follows the ISO Monday-first convention, which is what
  // the majority of Linux locales use and the least surprising default for a C++ toolkit.
  static constexpr const char* kSundayFirst[] = {
    "US", "CA", "JP", "IL", "KR", "TW", "HK", "MO", "PH", "MX", "BR", "AR", "CO", "PE", "VE",
    "CL", "CN", "IN", "ID", "PK", "BD", "EG", "SA", "AE", "ZA", "AU", "NZ"
  };
  for (const char* candidate: kSundayFirst) {
    if (country == candidate) return 1;
  }
  return 2;
}

bool uses24HourClock(const char* format) {
  if (format == nullptr) return true;
  const std::string pattern(format);
  if (pattern.find("%H") != std::string::npos || pattern.find("%k") != std::string::npos) {
    return true;
  }
  if (pattern.find("%I") != std::string::npos || pattern.find("%l") != std::string::npos) {
    return false;
  }
  // A locale with neither directive still formats times on a 24-hour clock in practice.
  return true;
}

std::string localeString(const locale_t locale, const nl_item item, const char* fallback) {
  const char* value = nl_langinfo_l(item, locale);
  return value != nullptr && *value != '\0' ? std::string(value) : std::string(fallback);
}

} // namespace

SystemLocale currentSystemLocale() {
  SystemLocale result;
  result.identifier = fromEnvironment();
  if (result.identifier.empty()) result.identifier = "en-US";
  result.language = result.identifier.substr(0, result.identifier.find('-'));

  locale_t locale = newlocale(LC_ALL_MASK, "", nullptr);
  if (locale == nullptr) locale = newlocale(LC_ALL_MASK, "C", nullptr);
  if (locale == nullptr) return result;

  result.decimalSeparator = localeString(locale, RADIXCHAR, ".");
  result.groupingSeparator = localeString(locale, THOUSEP, ",");
  result.uses24HourClock = uses24HourClock(nl_langinfo_l(T_FMT, locale));
  result.firstWeekday = firstWeekdayFor(result.identifier);

  static constexpr std::array<nl_item, 12> kMonths = {
    MON_1, MON_2, MON_3, MON_4, MON_5, MON_6,
    MON_7, MON_8, MON_9, MON_10, MON_11, MON_12
  };
  for (std::size_t index = 0; index < kMonths.size(); ++index) {
    result.monthNames[index] = localeString(locale, kMonths[index], result.monthNames[index].c_str());
  }

  static constexpr std::array<nl_item, 7> kWeekdays = {
    ABDAY_1, ABDAY_2, ABDAY_3, ABDAY_4, ABDAY_5, ABDAY_6, ABDAY_7
  };
  for (std::size_t index = 0; index < kWeekdays.size(); ++index) {
    result.weekdayNames[index] = localeString(locale, kWeekdays[index],
      result.weekdayNames[index].c_str());
  }

  freelocale(locale);
  return result;
}

void setSystemLocaleChangedHandler(std::function<void()>) {
  // Linux exposes no standard notification for a locale change. Applications that need one poll
  // `currentSystemLocale()` after their own settings surface reports a change.
}

bool supportsSystemLocaleMonitoring() noexcept {
  return false;
}

} // namespace coral::ui
