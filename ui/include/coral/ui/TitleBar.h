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

#ifndef CORAL_UI_TITLEBAR_H
#define CORAL_UI_TITLEBAR_H

#include <coral/ui/Layer.h>
#include <coral/ui/Types.h>

#include <functional>
#include <memory>
#include <string>

namespace coral::ui {

class Button;
class Flex;
class TextLayer;

/**
 * A client-side title bar for `Window::Decorations::Client`.
 *
 * The framework already maps a press in the caption band and the resize border to the platform's
 * native move/resize. What it deliberately does not do is choose a title-bar design for the product:
 * this widget is the reusable default. Put it at the top of the window (y = 0) and set
 * `Window::setChromeMetrics({.titleBarHeight = 40, ...})`; the window's hit test then treats the
 * caption and the three buttons exactly like a native frame, while the buttons deliver their own
 * clicks to the callbacks.
 *
 * A window whose platform draws the controls itself (a system-decorated window, and every macOS
 * window because the window server owns the traffic lights) hides the three controls this bar would
 * otherwise draw, and indents its title by `Window::safeAreaInsets().left` so it starts after the
 * native controls instead of underneath them. The bar stays passive in the macOS titlebar band, so
 * an application toolbar placed beside it in the band is clickable while the bar's own background
 * keeps dragging the window.
 */
class TitleBar final : public Layer {
 public:
  TitleBar(std::string title, std::shared_ptr<const Font> font,
    Color titleColor = Color::MakeRGBA8(226, 232, 240, 255));

  void setTitle(std::string title);
  [[nodiscard]] const std::string& title() const noexcept;

  void setOnMinimize(std::function<void()> callback);
  void setOnMaximize(std::function<void()> callback);
  void setOnClose(std::function<void()> callback);

  /** Hides a control that the window does not offer (for example a fixed-size dialog). */
  void setShowMinimize(bool show);
  void setShowMaximize(bool show);
  void setShowClose(bool show);

  /**
   * Height of the bar, in logical units. Keep it equal to `WindowChromeMetrics::titleBarHeight` so
   * the caption band the window hit-tests is the band this widget draws.
   */
  void setHeight(float height);
  [[nodiscard]] float height() const noexcept;

  /**
   * Width of each window control. Keep it equal to `WindowChromeMetrics::buttonWidth`: the three
   * native button zones are that wide, and a bar whose controls are a different size either leaves
   * dead space or overlaps the zones.
   */
  void setButtonWidth(float width);
  [[nodiscard]] float buttonWidth() const noexcept;

  /**
   * Whether the window is maximized, so the middle control shows the restore glyph instead of the
   * maximize one. Feed it from `Window::setStateChangedHandler()`. The labels themselves come from
   * `setGlyphs()`, because the font the bar was built with decides which characters exist.
   */
  void setMaximized(bool maximized);
  [[nodiscard]] bool maximized() const noexcept;

  /**
   * The four labels, in the order minimize, maximize, restore, close.
   *
   * The defaults are `"-"`, `"[]"`, `"[ ]"` and `"x"`: they exist in any font, and a product with an
   * icon font passes its own glyphs here. The close button is the one most products want to restyle.
   */
  void setGlyphs(std::string minimize, std::string maximize, std::string restore, std::string close);

  /**
   * The accessible names of the four controls, in the same order. English by default: a product with
   * a translation table passes its own strings, and a screen reader never announces a glyph.
   */
  void setControlNames(std::string minimize, std::string maximize, std::string restore,
    std::string close);

  Size measure(const Size& available) override;
  void layout() override;

  /**
   * The bar is a decoration: its empty area and its title drag the window, while the controls
   * inside stay actionable because they keep the default `false` and win the layer-first hit test.
   */
  [[nodiscard]] bool passive() const override {
    return true;
  }

  [[nodiscard]] const char* defaultStyleName() const override {
    return "titlebar";
  }

 protected:
  void applyTheme(const Theme& theme) override;

 private:
  /** Shows or hides a control, unless the window draws the buttons itself (system decorations). */
  void applyVisibility();

  /**
   * Indents the bar past whatever native window controls the platform draws.
   *
   * Called from measure/layout rather than only from the setters, because the window (and therefore
   * its safe area) is only known once the bar is attached; the applied value is cached so a layout
   * pass that changes nothing does not schedule another.
   */
  void applyChromeInsets();

  std::shared_ptr<Flex> mBar;
  std::shared_ptr<TextLayer> mTitle;
  std::shared_ptr<Button> mMinimize;
  std::shared_ptr<Button> mMaximize;
  std::shared_ptr<Button> mClose;

  float mHeight = 40.0f;
  float mButtonWidth = 46.0f;
  /** The leading inset last applied to the bar, so the padding is only touched when it changes. */
  float mAppliedLeadingInset = -1.0f;
  bool mMaximized = false;
  bool mShowMinimize = true;
  bool mShowMaximize = true;
  bool mShowClose = true;
  std::string mMinimizeGlyph = "-";
  std::string mMaximizeGlyph = "[]";
  std::string mRestoreGlyph = "[ ]";
  std::string mCloseGlyph = "x";
  std::string mMinimizeName = "Minimize";
  std::string mMaximizeName = "Maximize";
  std::string mRestoreName = "Restore";
  std::string mCloseName = "Close";
};

} // namespace coral::ui

#endif // CORAL_UI_TITLEBAR_H
