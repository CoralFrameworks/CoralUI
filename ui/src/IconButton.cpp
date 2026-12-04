#include <coral/ui/IconButton.h>

#include <coral/ui/Theme.h>

#include <algorithm>
#include <utility>

namespace coral::ui {

IconButton::IconButton(std::shared_ptr<const Image> icon, std::string accessibleName,
    const IconButtonSize size, const IconButtonVariant variant)
    : Button("", nullptr) {
  setAccessibleName(std::move(accessibleName));
  setAccessibleRole(AccessibilityRole::Button);
  Button::setIcon(std::move(icon));
  setSize(size);
  setVariant(variant);
}

IconButton::~IconButton() = default;

void IconButton::setSize(const IconButtonSize size) {
  mSize = size;
  switch (size) {
    case IconButtonSize::Compact:
      mSide = 24.0f;
      Button::setIconSize(14.0f);
      mPresetPadding = 4.0f;
      break;
    case IconButtonSize::Large:
      mSide = 40.0f;
      Button::setIconSize(20.0f);
      mPresetPadding = 10.0f;
      break;
    case IconButtonSize::Regular:
    default:
      mSide = 32.0f;
      Button::setIconSize(16.0f);
      mPresetPadding = 8.0f;
      break;
  }
  setPadding(mPresetPadding, mPresetPadding);
  setNeedsLayout();
  setNeedsPaint();
}

void IconButton::setVariant(const IconButtonVariant variant) {
  mVariant = variant;
  // A ghost icon button is the caption/window-control look: no surface until it reacts.
  setGhost(variant == IconButtonVariant::Ghost);
  setNeedsPaint();
}

Size IconButton::measure(const Size& available) {
  const float width = available.width > 0.0f ? std::min(available.width, mSide) : mSide;
  const float height = available.height > 0.0f ? std::min(available.height, mSide) : mSide;
  setMeasuredSize({ width, height });
  return measuredSize();
}

void IconButton::applyTheme(const Theme& theme) {
  Button::applyTheme(theme);
  // The theme's spacing is a text-button default; an icon button keeps its preset padding so a
  // compact/large control does not grow when the theme changes.
  setPadding(mPresetPadding, mPresetPadding);
  setIconSize(mSize == IconButtonSize::Compact ? 14.0f
    : (mSize == IconButtonSize::Large ? 20.0f : 16.0f));
}

} // namespace coral::ui