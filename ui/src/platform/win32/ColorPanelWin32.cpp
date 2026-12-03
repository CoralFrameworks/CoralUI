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

#include <coral/ui/ColorPanel.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <cmath>

namespace coral::ui {

namespace {

COLORREF toColorRef(const graphics::Color color) {
  const auto channel = [](const float value) {
    return static_cast<BYTE>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
  };
  return RGB(channel(color.red), channel(color.green), channel(color.blue));
}

} // namespace anonymous

bool showColorPanel(const graphics::Color initial, ColorPanelHandler handler) {
  static COLORREF customColors[16]{};
  CHOOSECOLORW dialog{};
  dialog.lStructSize = sizeof(dialog);
  dialog.hwndOwner = GetActiveWindow();
  dialog.rgbResult = toColorRef(initial);
  dialog.lpCustColors = customColors;
  dialog.Flags = CC_FULLOPEN | CC_RGBINIT;
  if (ChooseColorW(&dialog) == FALSE) return false;
  if (handler) {
    handler(graphics::Color(static_cast<float>(GetRValue(dialog.rgbResult)) / 255.0f,
      static_cast<float>(GetGValue(dialog.rgbResult)) / 255.0f,
      static_cast<float>(GetBValue(dialog.rgbResult)) / 255.0f, 1.0f));
  }
  return true;
}

void hideColorPanel() {}

bool supportsColorPanel() noexcept {
  return true;
}

} // namespace coral::ui
