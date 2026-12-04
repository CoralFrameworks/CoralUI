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

#ifndef CORAL_UI_BUTTON_H
#define CORAL_UI_BUTTON_H

#include <coral/ui/Types.h>

#include <coral/ui/Layer.h>


#include <functional>
#include <memory>
#include <string>

namespace coral::ui {

struct Theme;
class TextPainter;
class IconTheme;

/**
 * A focusable, clickable button: centred label, optional leading icon.
 *
 * An icon-only button is a `Button` with an empty label; `IconButton` is the preset that fixes a
 * square size and draws no surface until it is hovered (the ghost variant).
 */
class Button : public Layer {
 public:
  Button(std::string label, std::shared_ptr<const Font> font);
  ~Button() override;

  void setLabel(std::string label);
  [[nodiscard]] const std::string& label() const noexcept {
    return mLabel;
  }

  void setFont(std::shared_ptr<const Font> font);
  void setColors(Color background, Color foreground);
  void setOnClick(std::function<void()> callback);

  /**
   * Optional leading icon. With an empty label the icon is centred and the control is icon-only;
   * with a label the icon leads it and `setIconGap()` decides the space between them.
   */
  void setIcon(std::shared_ptr<const Image> icon);
  [[nodiscard]] const std::shared_ptr<const Image>& icon() const noexcept {
    return mIcon;
  }
  /** Optional glyph from an icon set, used when no raster icon is set. */
  void setIconTheme(std::shared_ptr<const IconTheme> theme, std::string name);
  [[nodiscard]] const std::shared_ptr<const IconTheme>& iconTheme() const noexcept {
    return mIconTheme;
  }
  [[nodiscard]] const std::string& iconName() const noexcept {
    return mIconName;
  }
  /** The box the icon is scaled into, in logical units. */
  void setIconSize(float size);
  [[nodiscard]] float iconSize() const noexcept {
    return mIconSize;
  }
  void setIconGap(float gap);
  [[nodiscard]] float iconGap() const noexcept {
    return mIconGap;
  }

  /** Horizontal and vertical padding; the icon-aware measure uses them on both axes. */
  void setPadding(float horizontal, float vertical);

  /**
   * A ghost button paints no background or border until it is hovered, pressed or focused.
   *
   * `IconButton`'s ghost variant is this flag; a caption control uses it so the bar's own background
   * shows through.
   */
  void setGhost(bool ghost);
  [[nodiscard]] bool ghost() const noexcept {
    return mGhost;
  }
  [[nodiscard]] bool hovered() const noexcept {
    return mHover;
  }

  /** Disabled buttons ignore pointer/key activation and draw a dimmed label. */
  /** A disabled button drops its pressed state (the base class stores the flag). */
  void onEnabledChanged(bool enabled) override;

  [[nodiscard]] bool focusable() const override {
    return true;
  }

  Size measure(const Size& available) override;
  /**
   * The label is one line and never reflows, so the button refuses to be squeezed below it: a row
   * that cannot fit the button lets it overflow instead of drawing the label outside the frame.
   */
  [[nodiscard]] Size minimumSize() const override;
  void drawSelf(RenderContext& context) override;
  bool onPointerDown(const PointerEvent& event) override;
  bool onPointerUp(const PointerEvent& event) override;
  bool onPointerMove(const PointerEvent& event) override;
  bool onPointerLeave() override;
  [[nodiscard]] StateMask styleStates() const override;
  [[nodiscard]] const char* defaultStyleName() const override { return "button"; }
  bool onKeyDown(const KeyEvent& event) override;
  void onFocusChanged(bool focused) override;

  [[nodiscard]] int activationCount() const noexcept {
    return mActivations;
  }

 protected:
  void applyTheme(const Theme& theme) override;

  bool performAccessibilityAction(AccessibilityAction action, std::string_view value) override;

 private:
  void activate();

  /** Scales the icon into `mIconSize` and returns the drawn size, or {0,0} when there is none. */
  [[nodiscard]] Size iconExtent() const;
  [[nodiscard]] const Image* resolveIcon() const;

  std::string mLabel;
  std::shared_ptr<const Font> mFont;
  std::shared_ptr<const Image> mIcon;
  std::shared_ptr<const IconTheme> mIconTheme;
  std::string mIconName;
  float mIconSize = 16.0f;
  float mIconGap = 8.0f;
  bool mGhost = false;
  Color mBackground = Color::MakeRGBA8(52, 56, 66, 255);
  Color mPressedBackground = Color::MakeRGBA8(75, 85, 99, 255);
  Color mBorder = Color::MakeRGBA8(62, 67, 78, 255);
  Color mFocus = Color::MakeRGBA8(86, 156, 255, 255);
  Color mForeground = Color::MakeRGBA8(226, 232, 240, 255);
  std::function<void()> mOnClick;
  float mPaddingX = 16.0f;
  float mPaddingY = 10.0f;
  float mRadius = 4.0f;
  bool mHover = false;
  bool mPressed = false;
  bool mFocused = false;
  int mActivations = 0;
  std::unique_ptr<TextPainter> mTextPainter;
};

} // namespace coral::ui

#endif // CORAL_UI_BUTTON_H
