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

#include <coral/ui/SystemFonts.h>

#include "Win32FontFile.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace coral::ui {

std::shared_ptr<const graphics::Font> systemUIFont(const float pointSize) {
  if (pointSize <= 0.0f) return {};
  NONCLIENTMETRICSW metrics{};
  metrics.cbSize = sizeof(metrics);
  std::wstring family = L"Segoe UI";
  if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0) != FALSE) {
    const std::wstring configured = metrics.lfMessageFont.lfFaceName;
    if (!configured.empty()) family = configured;
  }
  if (auto font = win32detail::fontForFamily(family, pointSize)) return font;
  // A stripped system may not have the configured face; Segoe UI is present on every supported
  // Windows version and is the documented shell UI face.
  return win32detail::fontForFamily(L"Segoe UI", pointSize);
}

} // namespace coral::ui

#include "../../SystemFontsPaths.h"

#include <cstdlib>

namespace coral::ui::detail {

std::vector<std::string> systemFontDirectories() {
  std::vector<std::string> directories;
  if (const char* windows = std::getenv("WINDIR")) {
    directories.emplace_back(std::string(windows) + "\\Fonts");
  }
  if (const char* local = std::getenv("LOCALAPPDATA")) {
    directories.emplace_back(std::string(local) + "\\Microsoft\\Windows\\Fonts");
  }
  return directories;
}

} // namespace coral::ui::detail