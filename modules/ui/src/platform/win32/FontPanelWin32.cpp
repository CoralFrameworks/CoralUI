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

#include <ui/FontPanel.h>

#include <graphics/Font.h>

#include "Win32FontFile.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <cmath>

namespace coral::ui {

namespace {

/** A screen DC is only used to convert the selected LOGFONT height back to points. */
class ScreenDc final {
 public:
  ScreenDc() : mDc(GetDC(nullptr)) {}
  ~ScreenDc() {
    if (mDc != nullptr) ReleaseDC(nullptr, mDc);
  }
  ScreenDc(const ScreenDc&) = delete;
  ScreenDc& operator=(const ScreenDc&) = delete;

  [[nodiscard]] HDC get() const noexcept { return mDc; }

 private:
  HDC mDc = nullptr;
};

} // namespace anonymous

bool showFontPanel(FontPanelHandler handler) {
  LOGFONTW selection{};
  selection.lfHeight = -12;
  selection.lfWeight = FW_NORMAL;
  wcscpy_s(selection.lfFaceName, L"Segoe UI");

  CHOOSEFONTW dialog{};
  dialog.lStructSize = sizeof(dialog);
  dialog.hwndOwner = GetActiveWindow();
  dialog.lpLogFont = &selection;
  dialog.Flags = CF_SCREENFONTS | CF_INITTOLOGFONTSTRUCT;
  if (ChooseFontW(&dialog) == FALSE) return false;

  float pointSize = 12.0f;
  if (dialog.iPointSize > 0) {
    pointSize = static_cast<float>(dialog.iPointSize) / 10.0f;
  } else if (selection.lfHeight < 0) {
    const ScreenDc screen;
    const int dpi = screen.get() != nullptr ? GetDeviceCaps(screen.get(), LOGPIXELSY) : 96;
    if (dpi > 0) {
      pointSize = static_cast<float>(-selection.lfHeight) * 72.0f / static_cast<float>(dpi);
    }
  }
  if (handler) {
    if (auto font = win32detail::fontForFamily(selection.lfFaceName, std::max(1.0f, pointSize))) {
      handler(std::move(font));
    }
  }
  return true;
}

void hideFontPanel() {}

bool supportsFontPanel() noexcept {
  return true;
}

} // namespace coral::ui
