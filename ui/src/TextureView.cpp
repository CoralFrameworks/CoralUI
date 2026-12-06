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

#include <coral/ui/TextureView.h>

#include <coral/ui/ContentFrameBackend.h>

#include <utility>

namespace coral::ui {

TextureView::TextureView() : mPlaceholder(Color::MakeRGBA8(35, 38, 46, 255)) {
  setClip(true);
  mPaint.color = Color::White();
  mPaint.style = Paint::Style::kFill;
}

TextureView::TextureView(graphics::ExternalImage image, std::shared_ptr<void> owner,
                         TextureColorInfo color) : TextureView() {
  setTexture(image, std::move(owner), color);
}

TextureView::~TextureView() = default;

void TextureView::setTexture(const graphics::ExternalImage& image,
                             std::shared_ptr<void> owner, TextureColorInfo color) {
  mImage = image;
  mOwner = std::move(owner);
  mColor = color;
  if (image.isValid()) {
    mFrame = detail::makeContentFrame(mImage, mOwner);
  } else {
    mFrame = ContentFrame{};
    mOwner.reset();
  }
  setNeedsPaint();
}

void TextureView::clearTexture() {
  mImage = {};
  mOwner.reset();
  mFrame = ContentFrame{};
  setNeedsPaint();
}

bool TextureView::hasTexture() const noexcept { return mFrame.valid(); }

void TextureView::setScaleMode(const TextureScaleMode mode) {
  if (mScaleMode == mode) return;
  mScaleMode = mode;
  setNeedsPaint();
}

Rect TextureView::contentRect() const {
  const Rect area = bounds();
  if (mScaleMode == TextureScaleMode::Stretch || mImage.width == 0 || mImage.height == 0 ||
      area.getWidth() <= 0.0f || area.getHeight() <= 0.0f) {
    return area;
  }
  const float imageAspect = static_cast<float>(mImage.width) / static_cast<float>(mImage.height);
  const float areaAspect = area.getWidth() / area.getHeight();
  float width = area.getWidth();
  float height = area.getHeight();
  const bool wider = imageAspect > areaAspect;
  if (mScaleMode == TextureScaleMode::Fit) {
    if (wider) {
      height = width / imageAspect;
    } else {
      width = height * imageAspect;
    }
  } else {
    if (wider) {
      width = height * imageAspect;
    } else {
      height = width / imageAspect;
    }
  }
  return Rect::MakeXYWH(area.getLeft() + (area.getWidth() - width) * 0.5f,
          area.getTop() + (area.getHeight() - height) * 0.5f, width, height);
}

void TextureView::setColorInfo(TextureColorInfo color) {
  mColor = color;
  setNeedsPaint();
}

void TextureView::setBackground(bool background) {
  if (mBackground == background) return;
  mBackground = background;
  setNeedsPaint();
}

void TextureView::setImagePaint(Paint paint) {
  mPaint = paint;
  setNeedsPaint();
}

void TextureView::setPlaceholderColor(const Color color) {
  mPlaceholder = color;
  setNeedsPaint();
}

void TextureView::draw(RenderContext& context) {
  if (!visible()) return;
  if (mBackground) {
    // The compositor draws a background frame before the canvas; do not also sample it into the
    // canvas, where an HDR image would be clipped to 8-bit SDR.
    if (mFrame.valid() && context.deviceSize().width > 0.0f && context.deviceSize().height > 0.0f) {
      const Rect area = contentRect();
      const float scale = context.uiScale();
      const float width = context.deviceSize().width;
      const float height = context.deviceSize().height;
      HdrBackground background;
      background.image = mImage;
      background.owner = mOwner;
      background.color = mColor;
      background.x = area.getLeft() * scale / width;
      background.y = area.getTop() * scale / height;
      background.width = area.getWidth() * scale / width;
      background.height = area.getHeight() * scale / height;
      context.setHdrBackground(std::move(background));
    }
    drawChildren(context);
    return;
  }
  if (clips()) {
    context.canvas().save();
    context.canvas().clipRect(bounds());
  }
  const Rect content = contentRect();
  if (!mFrame.valid() || !context.supportsExternalImage() ||
      !context.drawContentFrame(mFrame, content, mPaint)) {
    Paint placeholder;
    placeholder.color = mPlaceholder;
    placeholder.style = Paint::Style::kFill;
    context.canvas().drawRect(content, placeholder);
  }
  drawChildren(context);
  if (clips()) context.canvas().restore();
}

void TextureView::onDeviceRecovered() {
  // The backend handles name resources on the old device; the producer must publish again.
  clearTexture();
  Layer::onDeviceRecovered();
}

} // namespace coral::ui
