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

#include <coral/ui/TitleBar.h>

#include <coral/ui/Button.h>
#include <coral/ui/Flex.h>
#include <coral/ui/TextLayer.h>
#include <coral/ui/Theme.h>
#include <coral/ui/Window.h>

#include <algorithm>

namespace coral::ui {

namespace {

/** The bar's own leading padding, before the native window controls claim their width. */
constexpr float kLeadingPadding = 12.0f;

/** A control that fills the bar's height and keeps exactly `width` on the main axis. */
coral::ui::LayoutParams controlLayout(const float width, const float height) {
  coral::ui::LayoutParams params;
  params.basis = width;
  params.minWidth = width;
  params.shrink = 0.0f;
  params.minHeight = height;
  params.alignSelf = coral::ui::AlignSelf::Stretch;
  return params;
}

/** The native frame provides the buttons when the window is system-decorated. */
bool nativeWindowButtons(const Layer& bar) {
  const Window* window = bar.window();
  return window != nullptr && window->decorations() == Window::Decorations::System;
}

/**
 * The leading space the native window controls occupy.
 *
 * Only a system-decorated window has them, and only macOS reports a non-zero inset for the traffic
 * lights (under full-size content). Windows and Linux native captions keep the controls inside the
 * non-client area, so the content starts at the leading edge and the inset is zero.
 */
float nativeLeadingInset(const Layer& bar) {
  const Window* window = bar.window();
  if (window == nullptr || !nativeWindowButtons(bar)) return 0.0f;
  return std::max(0.0f, window->safeAreaInsets().left);
}

} // namespace anonymous

TitleBar::TitleBar(std::string title, std::shared_ptr<const Font> font, const Color titleColor) {
  setAccessibleRole(AccessibilityRole::Group);
  setAccessibleName(title);
  mBar = std::make_shared<Flex>(Axis::Row);
  mBar->setPadding({ kLeadingPadding, 0.0f, 0.0f, 0.0f });
  mBar->setGap(4.0f);
  mBar->setCrossAlign(Align::Center);
  mBar->setJustify(Justify::SpaceBetween);
  mBar->setBackgroundColorRole(ThemeColorRole::SurfaceRaised);

  mTitle = std::make_shared<TextLayer>(std::move(title), std::move(font), titleColor);
  // A title is a single line; the bar is the only place that decides where it is clipped.
  mTitle->setWrapWidth(10000.0f);
  mBar->addChild(mTitle);

  auto controls = std::make_shared<Flex>(Axis::Row);
  // No gap and full-height controls: the three native button zones are contiguous, and a bar whose
  // controls leave a gap shows the window background inside a hover highlight.
  controls->setGap(0.0f);
  controls->setCrossAlign(Align::Stretch);
  mMinimize = std::make_shared<Button>(mMinimizeGlyph, mTitle->font());
  mMaximize = std::make_shared<Button>(mMaximizeGlyph, mTitle->font());
  mClose = std::make_shared<Button>(mCloseGlyph, mTitle->font());
  // The labels are glyphs, so the accessible names have to say what the controls do; a screen reader
  // announcing "x" would be useless.
  mMinimize->setAccessibleName(mMinimizeName);
  mMaximize->setAccessibleName(mMaximizeName);
  mClose->setAccessibleName(mCloseName);
  for (const auto& control : { mMinimize, mMaximize, mClose }) {
    control->setLayoutParams(controlLayout(mButtonWidth, mHeight));
  }
  controls->addChild(mMinimize);
  controls->addChild(mMaximize);
  controls->addChild(mClose);
  mBar->addChild(controls);

  addChild(mBar);
  setRepaintBoundary(true);
}

void TitleBar::setTitle(std::string title) {
  setAccessibleName(title);
  if (mTitle != nullptr) mTitle->setText(std::move(title));
}

void TitleBar::applyTheme(const Theme& theme) {
  // The title is a plain TextLayer with an explicit colour; the bar owns the text, so the title
  // follows the window skin like the rest of the chrome. A caller that wants a fixed colour can
  // still set it after the theme has been applied.
  if (mTitle != nullptr) mTitle->setColor(theme.controls.foreground);
}

const std::string& TitleBar::title() const noexcept {
  static const std::string empty;
  return mTitle != nullptr ? mTitle->text() : empty;
}

void TitleBar::setOnMinimize(std::function<void()> callback) {
  if (mMinimize != nullptr) mMinimize->setOnClick(std::move(callback));
}

void TitleBar::setOnMaximize(std::function<void()> callback) {
  if (mMaximize != nullptr) mMaximize->setOnClick(std::move(callback));
}

void TitleBar::setOnClose(std::function<void()> callback) {
  if (mClose != nullptr) mClose->setOnClick(std::move(callback));
}

void TitleBar::setShowMinimize(const bool show) {
  mShowMinimize = show;
  applyVisibility();
}

void TitleBar::setShowMaximize(const bool show) {
  mShowMaximize = show;
  applyVisibility();
}

void TitleBar::setShowClose(const bool show) {
  mShowClose = show;
  applyVisibility();
}

void TitleBar::setHeight(const float height) {
  if (height <= 0.0f || mHeight == height) return;
  mHeight = height;
  if (mBar != nullptr) {
    for (const auto& control : { mMinimize, mMaximize, mClose }) {
      if (control != nullptr) control->setLayoutParams(controlLayout(mButtonWidth, mHeight));
    }
    setNeedsLayout();
  }
}

float TitleBar::height() const noexcept {
  return mHeight;
}

void TitleBar::setButtonWidth(const float width) {
  if (width <= 0.0f || mButtonWidth == width) return;
  mButtonWidth = width;
  if (mBar != nullptr) {
    for (const auto& control : { mMinimize, mMaximize, mClose }) {
      if (control != nullptr) control->setLayoutParams(controlLayout(mButtonWidth, mHeight));
    }
    setNeedsLayout();
  }
}

float TitleBar::buttonWidth() const noexcept {
  return mButtonWidth;
}

void TitleBar::setMaximized(const bool maximized) {
  if (mMaximized == maximized) return;
  mMaximized = maximized;
  if (mMaximize != nullptr) {
    mMaximize->setLabel(maximized ? mRestoreGlyph : mMaximizeGlyph);
    mMaximize->setAccessibleName(maximized ? mRestoreName : mMaximizeName);
  }
}

bool TitleBar::maximized() const noexcept {
  return mMaximized;
}

void TitleBar::setControlNames(std::string minimize, std::string maximize, std::string restore,
  std::string close) {
  mMinimizeName = std::move(minimize);
  mMaximizeName = std::move(maximize);
  mRestoreName = std::move(restore);
  mCloseName = std::move(close);
  if (mMinimize != nullptr) mMinimize->setAccessibleName(mMinimizeName);
  if (mMaximize != nullptr) mMaximize->setAccessibleName(mMaximized ? mRestoreName : mMaximizeName);
  if (mClose != nullptr) mClose->setAccessibleName(mCloseName);
}

void TitleBar::setGlyphs(std::string minimize, std::string maximize, std::string restore,
  std::string close) {
  mMinimizeGlyph = std::move(minimize);
  mMaximizeGlyph = std::move(maximize);
  mRestoreGlyph = std::move(restore);
  mCloseGlyph = std::move(close);
  if (mMinimize != nullptr) mMinimize->setLabel(mMinimizeGlyph);
  if (mMaximize != nullptr) mMaximize->setLabel(mMaximized ? mRestoreGlyph : mMaximizeGlyph);
  if (mClose != nullptr) mClose->setLabel(mCloseGlyph);
}

void TitleBar::applyVisibility() {
  // A system-decorated window already draws the three buttons; a bar that drew a second set would
  // show two pairs. The product's own flags still decide visibility for the client-decorated case.
  const bool native = nativeWindowButtons(*this);
  if (mMinimize != nullptr) mMinimize->setVisible(!native && mShowMinimize);
  if (mMaximize != nullptr) mMaximize->setVisible(!native && mShowMaximize);
  if (mClose != nullptr) mClose->setVisible(!native && mShowClose);
}

void TitleBar::applyChromeInsets() {
  const float leading = kLeadingPadding + nativeLeadingInset(*this);
  if (mAppliedLeadingInset == leading) return;
  mAppliedLeadingInset = leading;
  if (mBar != nullptr) mBar->setPadding({ leading, 0.0f, 0.0f, 0.0f });
}

Size TitleBar::measure(const Size& available) {
  // Visibility first: a control that was hidden last frame would otherwise measure as zero and keep
  // its zero bounds for a frame after the window becomes client-decorated.
  applyVisibility();
  applyChromeInsets();
  if (mBar != nullptr) mBar->measure(Size{ available.width, mHeight });
  return Size{ available.width, mHeight };
}

void TitleBar::layout() {
  applyVisibility();
  applyChromeInsets();
  if (mBar != nullptr) {
    mBar->setBounds(Rect::MakeWH(bounds().getWidth(), mHeight));
    mBar->layout();
  }
}

} // namespace coral::ui
