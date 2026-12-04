/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef CORAL_UI_ICONBUTTON_H
#define CORAL_UI_ICONBUTTON_H

#include <coral/ui/Button.h>
#include <coral/ui/Types.h>
#include <coral/ui/Layer.h>

#include <functional>
#include <memory>
#include <string>

namespace coral::ui {

struct Theme;
class IconTheme;

enum class IconButtonSize {
  Compact,
  Regular,
  Large,
};

enum class IconButtonVariant {
  Standard,
  Ghost,
};

/**
 * A compact, focusable icon button: `Button` with an icon, no label and a fixed square side.
 *
 * The accessible name is separate from the pixels: an icon-only control still needs a name for
 * screen readers and tests. The button owns no image data; callers keep the `Image` alive.
 *
 * Everything else -- hover, press, focus, keyboard activation, the theme colours and the accessible
 * actions -- comes from `Button`; this class only maps a size preset onto the icon box and padding,
 * and the ghost variant onto `Button::setGhost()`.
 */
class IconButton final : public Button {
 public:
  IconButton(std::shared_ptr<const Image> icon, std::string accessibleName = {},
    IconButtonSize size = IconButtonSize::Regular,
    IconButtonVariant variant = IconButtonVariant::Standard);
  ~IconButton() override;

  void setSize(IconButtonSize size);
  void setVariant(IconButtonVariant variant);

  Size measure(const Size& available) override;

 protected:
  void applyTheme(const Theme& theme) override;

 private:
  IconButtonSize mSize = IconButtonSize::Regular;
  IconButtonVariant mVariant = IconButtonVariant::Standard;
  float mSide = 32.0f;
  float mPresetPadding = 8.0f;
};
} // namespace coral::ui

#endif // CORAL_UI_ICONBUTTON_H
