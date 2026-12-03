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

#include <coral/ui/ColorDialog.h>

#include "Win32Handles.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

namespace coral::ui {

namespace {

COLORREF toColorRef(const Color color) {
  const auto channel = [](const float value) {
    return static_cast<BYTE>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
  };
  return RGB(channel(color.red), channel(color.green), channel(color.blue));
}

Color fromColorRef(const COLORREF value, const float alpha) {
  return Color::MakeRGBA8(GetRValue(value), GetGValue(value), GetBValue(value),
    static_cast<uint8_t>(std::lround(std::clamp(alpha, 0.0f, 1.0f) * 255.0f)));
}

} // namespace anonymous

ColorDialogResult showColorDialog(const Color initial, const ColorDialogOptions& options) {
  ColorDialogResult result;
  result.color = initial;
  static COLORREF customColors[16] = {};
  CHOOSECOLORW chooser{};
  chooser.lStructSize = sizeof(CHOOSECOLORW);
  chooser.hwndOwner = GetActiveWindow();
  chooser.rgbResult = toColorRef(initial);
  chooser.lpCustColors = customColors;
  chooser.Flags = CC_FULLOPEN | CC_RGBINIT;
  if (options.title.empty()) chooser.Flags &= ~CC_FULLOPEN;
  if (!ChooseColorW(&chooser)) return result;
  result.accepted = true;
  result.color = fromColorRef(chooser.rgbResult,
    options.preserveAlpha ? initial.alpha : 1.0f);
  return result;
}

bool pickScreenColor(Color& out, std::string* error) {
  POINT point{};
  if (!GetCursorPos(&point)) {
    if (error != nullptr) *error = "GetCursorPos failed";
    return false;
  }
  // One release for every way out of the sampling loop: the escape key, a failed read and the click
  // that returns the colour all used to repeat `ReleaseDC` by hand.
  win32detail::UniqueScreenDc screen;
  if (!screen) {
    if (error != nullptr) *error = "GetDC failed";
    return false;
  }
  bool wasDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
  for (;;) {
    if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0) {
      if (error != nullptr) *error = "cancelled";
      return false;
    }
    const bool down = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    if (GetCursorPos(&point) && down && !wasDown) {
      const COLORREF pixel = GetPixel(screen.get(), point.x, point.y);
      if (pixel == CLR_INVALID) {
        if (error != nullptr) *error = "GetPixel failed";
        return false;
      }
      out = Color::MakeRGBA8(GetRValue(pixel), GetGValue(pixel), GetBValue(pixel), 255);
      return true;
    }
    wasDown = down;
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
}

} // namespace coral::ui