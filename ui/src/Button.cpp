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

#include <coral/ui/Button.h>
#include <coral/ui/IconTheme.h>

#include "TextPainter.h"
#include "WidgetDrawing.h"

#include <coral/ui/Theme.h>

#include <coral/graphics/Paint.h>

#include <algorithm>
#include <utility>

namespace coral::ui {

Button::Button(std::string label, std::shared_ptr<const graphics::Font> font)
    : mLabel(std::move(label)), mFont(std::move(font)) {
  setAccessibleRole(AccessibilityRole::Button);
  setAccessibleName(mLabel);
}

Button::~Button() = default;

void Button::setLabel(std::string label) {
  if (accessibleName() == mLabel) setAccessibleName(label);
  mLabel = std::move(label);
  setNeedsLayout();
  setNeedsPaint();
}

void Button::setFont(std::shared_ptr<const graphics::Font> font) {
  if (mFont == font) return;
  mFont = std::move(font);
  markFontChanged();
  setNeedsLayout();
  setNeedsPaint();
}

void Button::setColors(const graphics::Color background, const graphics::Color foreground) {
  mBackground = background;
  mForeground = foreground;
  setNeedsPaint();
}

void Button::setOnClick(std::function<void()> callback) {
  mOnClick = std::move(callback);
}

void Button::setIcon(std::shared_ptr<const Image> icon) {
  mIcon = std::move(icon);
  // A raster icon wins over an icon-set glyph; clearing it falls back to whatever the theme holds.
  mIconTheme.reset();
  mIconName.clear();
  setNeedsLayout();
  setNeedsPaint();
}

void Button::setIconTheme(std::shared_ptr<const IconTheme> theme, std::string name) {
  mIconTheme = std::move(theme);
  mIconName = std::move(name);
  mIcon.reset();
  setNeedsLayout();
  setNeedsPaint();
}

void Button::setIconSize(const float size) {
  const float next = std::max(1.0f, size);
  if (next == mIconSize) return;
  mIconSize = next;
  setNeedsLayout();
  setNeedsPaint();
}

void Button::setIconGap(const float gap) {
  const float next = std::max(0.0f, gap);
  if (next == mIconGap) return;
  mIconGap = next;
  setNeedsLayout();
  setNeedsPaint();
}

void Button::setPadding(const float horizontal, const float vertical) {
  mPaddingX = std::max(0.0f, horizontal);
  mPaddingY = std::max(0.0f, vertical);
  setNeedsLayout();
}

void Button::setGhost(const bool ghost) {
  if (mGhost == ghost) return;
  mGhost = ghost;
  setNeedsPaint();
}

const Image* Button::resolveIcon() const {
  if (mIcon != nullptr) return mIcon.get();
  if (mIconTheme != nullptr) return mIconTheme->resolve(mIconName, mIconSize);
  return nullptr;
}

Size Button::iconExtent() const {
  const Image* const image = resolveIcon();
  if (image == nullptr || image->width() <= 0 || image->height() <= 0) return Size{ 0.0f, 0.0f };
  const float width = static_cast<float>(image->width());
  const float height = static_cast<float>(image->height());
  const float scale = std::min(mIconSize / width, mIconSize / height);
  return Size{ width * scale, height * scale };
}

void Button::onEnabledChanged(const bool enabled) {
  if (!enabled) mPressed = false;
  setNeedsPaint();
}
Size Button::measure(const Size& available) {
  (void)available;
  const Size icon = iconExtent();
  const bool hasLabel = mFont != nullptr && !mLabel.empty();
  const float labelWidth = hasLabel ? mFont->measureWidth(mLabel) : 0.0f;
  const float labelHeight = hasLabel ? mFont->metrics().ascent + mFont->metrics().descent : 0.0f;
  if (!hasLabel && icon.width <= 0.0f) {
    // No content: keep the legacy placeholder so an empty button still occupies something.
    const float width = mFont != nullptr ? mFont->measureWidth(mLabel) + mPaddingX * 2.0f : 96.0f;
    const float height = mFont != nullptr
      ? mFont->metrics().ascent + mFont->metrics().descent + mPaddingY * 2.0f
      : 36.0f;
    setMeasuredSize({ width, height });
    return measuredSize();
  }
  const float gap = (icon.width > 0.0f && hasLabel) ? mIconGap : 0.0f;
  const float contentWidth = icon.width + gap + labelWidth;
  const float contentHeight = std::max(icon.height, labelHeight);
  setMeasuredSize({ contentWidth + mPaddingX * 2.0f, contentHeight + mPaddingY * 2.0f });
  return measuredSize();
}

Size Button::minimumSize() const {
  return fixedContentMinimum();
}

void Button::drawSelf(RenderContext& context) {
  auto& canvas = context.canvas();
  // A named style replaces the theme copy for every state; without one the control keeps its own
  // (slightly stronger) pressed colour so existing pages do not change appearance.
  Color background = mPressed ? mPressedBackground : mBackground;
  Color border = mFocused ? mFocus : mBorder;
  Color foreground = mForeground;
  Color focusColor = mFocus;
  float radius = mRadius;
  if (const auto styled = resolvedStyle()) {
    background = styled->background;
    border = styled->border;
    foreground = styled->foreground;
    focusColor = styled->border;
    radius = styled->radius;
  }
  // A ghost control draws no surface of its own until it reacts; the caption bar it sits on shows
  // through, which is what makes the three window controls look like a native title bar.
  const bool paintSurface = !mGhost || mHover || mPressed || mFocused;
  if (paintSurface) {
    graphics::Paint paint;
    paint.color = background;
    paint.style = graphics::Paint::Style::kFill;
    canvas.drawRoundRect(graphics::RoundRect::MakeRectRadius(bounds(), radius), paint);

    graphics::Paint borderPaint;
    borderPaint.color = border;
    borderPaint.style = graphics::Paint::Style::kStroke;
    borderPaint.strokeWidth = 1.0f;
    canvas.drawRoundRect(graphics::RoundRect::MakeRectRadius(bounds(), radius), borderPaint);
  }
  detail::drawFocusRing(canvas, bounds(), mFocused, focusColor, radius, focusRingWidth());

  const bool hasLabel = mFont != nullptr && !mLabel.empty();
  const Size icon = iconExtent();
  const float gap = (icon.width > 0.0f && hasLabel) ? mIconGap : 0.0f;
  const float labelWidth = hasLabel ? mFont->measureWidth(mLabel) : 0.0f;
  const float contentWidth = icon.width + gap + labelWidth;
  float cursor = bounds().getLeft() + (bounds().getWidth() - contentWidth) * 0.5f;

  if (const Image* const image = resolveIcon(); image != nullptr && icon.width > 0.0f) {
    const float scale = icon.width / static_cast<float>(image->width());
    graphics::Paint iconPaint;
    iconPaint.color = enabled() ? foreground : Color::MakeRGBA8(120, 125, 135, 255);
    iconPaint.style = graphics::Paint::Style::kFill;
    canvas.save();
    canvas.translate(cursor, bounds().getTop() + (bounds().getHeight() - icon.height) * 0.5f);
    canvas.scale(scale);
    canvas.drawImage(*image, 0.0f, 0.0f, iconPaint);
    canvas.restore();
    cursor += icon.width + gap;
  }

  if (hasLabel) {
    graphics::Paint text;
    text.color = enabled() ? foreground : Color::MakeRGBA8(120, 125, 135, 255);
    text.style = graphics::Paint::Style::kFill;
    const float baseline = bounds().getTop() +
      (bounds().getHeight() + mFont->metrics().ascent - mFont->metrics().descent) * 0.5f;
    if (mTextPainter == nullptr) mTextPainter = std::make_unique<TextPainter>();
    mTextPainter->draw(context, mLabel, cursor, baseline, *mFont, text);
  }
}

bool Button::onPointerDown(const PointerEvent& event) {
  if (!enabled()) return false;
  const bool inside = bounds().contains(event.position);
  mPressed = inside;
  // A press is also the first pointer fact a touch or pen contact delivers, and a test that starts
  // with a down has no move before it: hover follows the press instead of staying stale.
  mHover = inside;
  setNeedsPaint();
  return true;
}

bool Button::onPointerMove(const PointerEvent& event) {
  const bool hover = enabled() && bounds().contains(event.position);
  if (hover != mHover) {
    mHover = hover;
    setNeedsPaint();
  }
  return hover || mPressed;
}

bool Button::onPointerLeave() {
  if (!mHover) return false;
  mHover = false;
  setNeedsPaint();
  return true;
}

StateMask Button::styleStates() const {
  StateMask mask = Layer::styleStates();
  if (mHover) mask |= stateFlag(ControlState::Hovered);
  if (mPressed) mask |= stateFlag(ControlState::Pressed);
  if (mFocused) mask |= stateFlag(ControlState::Focused);
  return mask;
}

bool Button::onPointerUp(const PointerEvent& event) {
  if (!enabled()) {
    mPressed = false;
    setNeedsPaint();
    return false;
  }
  const bool activated = mPressed && bounds().contains(event.position);
  mPressed = false;
  setNeedsPaint();
  if (activated) {
    activate();
  }
  return true;
}

bool Button::onKeyDown(const KeyEvent& event) {
  if (!enabled()) return false;
  if (event.key == Key::Space || event.key == Key::Enter) {
    activate();
    return true;
  }
  return false;
}

void Button::onFocusChanged(const bool focused) {
  mFocused = focused;
  setNeedsPaint();
}

void Button::applyTheme(const Theme& theme) {
  mBackground = theme.controls.background;
  mPressedBackground = theme.controls.backgroundPressed;
  mBorder = theme.controls.border;
  mFocus = theme.controls.borderFocused;
  mForeground = theme.controls.foreground;
  mPaddingX = theme.spacing.md;
  mPaddingY = theme.spacing.sm;
  mRadius = theme.radius.md;
  setNeedsLayout();
  setNeedsPaint();
}

void Button::activate() {
  ++mActivations;
  if (mOnClick) {
    mOnClick();
  }
}

bool Button::performAccessibilityAction(const AccessibilityAction action, const std::string_view value) {
  (void)value;
  if (action != AccessibilityAction::Invoke && action != AccessibilityAction::Confirm) return false;
  if (mOnClick) { mOnClick(); return true; }
  return false;
}

} // namespace coral::ui
