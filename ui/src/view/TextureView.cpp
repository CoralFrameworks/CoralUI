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

#include <coral/view/TextureView.h>

#include "FrameTextureInternal.h"

#include <coral/graphics/Image.h>
#include <coral/ui/ContentFrameBackend.h>
#include <coral/ui/Window.h>

#include <utility>

namespace coral::view {

using coral::ui::Color;
using coral::ui::HdrBackground;
using coral::ui::Paint;
using coral::ui::Rect;
using coral::ui::RenderContext;
using coral::ui::Size;
using coral::ui::TextureColorInfo;
using coral::ui::TextureScaleMode;

TextureView::TextureView() : mPlaceholder(Color::MakeRGBA8(35, 38, 46, 255)) {
  setClip(true);
  mPaint.color = Color::White();
  mPaint.style = Paint::Style::kFill;
}

TextureView::TextureView(const graphics::ExternalImage& image, std::shared_ptr<void> owner,
  const TextureColorInfo color)
  : TextureView() {
  setTexture(image, std::move(owner), color);
}

TextureView::~TextureView() = default;

void TextureView::setTexture(const graphics::ExternalImage& image, std::shared_ptr<void> owner,
  const TextureColorInfo color) {
  // A direct image and a FrameTexture are two ways of naming the same source; the newer call wins.
  mFrameTexture.reset();
  mImageFallback.reset();
  mImage = image;
  mOwner = std::move(owner);
  mColor = color;
  if (image.isValid()) {
    mFrame = coral::ui::detail::makeContentFrame(mImage, mOwner);
  } else {
    mFrame = coral::ui::ContentFrame{};
    mOwner.reset();
    clearHostBackground();
  }
  setNeedsPaint();
}

void TextureView::clearTexture() {
  clearHostBackground();
  mFrameTexture.reset();
  mImageFallback.reset();
  mImage = {};
  mOwner.reset();
  mFrame = coral::ui::ContentFrame{};
  setNeedsPaint();
}

Size TextureView::measure(const Size& available) {
  const Size source = sourceSize();
  if (source.width > 0.0f && source.height > 0.0f) {
    setMeasuredSize(source);
    return measuredSize();
  }
  return Layer::measure(available);
}

void TextureView::setImage(std::shared_ptr<const graphics::Image> image) {
  if (mImageFallback == image) return;
  mImageFallback = std::move(image);
  setNeedsPaint();
}

std::shared_ptr<FrameTexture> TextureView::createFrameTexture(const FrameTextureDescription& description) {
  coral::ui::Window* host = window();
  if (host == nullptr) return nullptr;
  auto texture = detail::createFrameTexture(host->rendererDevice(), description);
  if (texture != nullptr) setFrameTexture(texture);
  return texture;
}

void TextureView::setFrameTexture(std::shared_ptr<FrameTexture> texture) {
  if (mFrameTexture == texture) return;
  if (texture == nullptr) clearHostBackground();
  mFrameTexture = std::move(texture);
  if (mFrameTexture != nullptr) {
    // The ring owns the pixels now; a borrowed image from an earlier producer would be stale.
    mImage = {};
    mImageFallback.reset();
    mOwner.reset();
    mFrame = coral::ui::ContentFrame{};
    mColor = mFrameTexture->colorInfo();
  }
  setNeedsPaint();
}

FrameTexture* TextureView::frameTexture() const noexcept {
  return mFrameTexture.get();
}

void TextureView::notifyFrameAvailable() {
  setNeedsPaint();
  if (auto* host = window()) {
    host->requestFrame();
  }
}

bool TextureView::hasTexture() const noexcept {
  if (mFrameTexture != nullptr) {
    return mFrameTexture->hasFrame();
  }
  return mFrame.valid() || mImageFallback != nullptr;
}

void TextureView::setScaleMode(const TextureScaleMode mode) {
  if (mScaleMode == mode) return;
  mScaleMode = mode;
  setNeedsPaint();
}

Size TextureView::sourceSize() const {
  if (mFrameTexture != nullptr) {
    const FrameTextureDescription description = mFrameTexture->description();
    return Size{ static_cast<float>(description.width), static_cast<float>(description.height) };
  }
  if (mImageFallback != nullptr) {
    return Size{ static_cast<float>(mImageFallback->width()),
                 static_cast<float>(mImageFallback->height()) };
  }
  return Size{ static_cast<float>(mImage.width), static_cast<float>(mImage.height) };
}

Rect TextureView::contentRect() const {
  const Rect area = bounds();
  const Size source = sourceSize();
  if (mScaleMode == TextureScaleMode::Stretch ||
      source.width <= 0.0f || source.height <= 0.0f ||
      area.getWidth() <= 0.0f || area.getHeight() <= 0.0f) {
    return area;
  }
  const float imageAspect = source.width / source.height;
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

void TextureView::setColorInfo(const TextureColorInfo color) {
  mColor = color;
  if (mFrameTexture != nullptr) {
    mFrameTexture->setColorInfo(color);
  }
  setNeedsPaint();
}

TextureColorInfo TextureView::colorInfo() const {
  if (mFrameTexture != nullptr) {
    return mFrameTexture->colorInfo();
  }
  return mColor;
}

void TextureView::clearHostBackground() {
  if (!mBackground) return;
  if (coral::ui::Window* host = window(); host != nullptr) host->clearHdrBackground();
}

void TextureView::setBackground(const bool background) {
  if (mBackground == background) {
    return;
  }
  mBackground = background;
  if (!mBackground) {
    // The window-level background is sticky until replaced; clearing it here releases the owner (and
    // the FrameTexture ring) the moment the view stops being the background instead of on the next
    // painted frame.
    if (coral::ui::Window* host = window(); host != nullptr) host->clearHdrBackground();
  }
  setNeedsPaint();
}

void TextureView::onWindowChanged(coral::ui::Window* previous, coral::ui::Window* current) {
  if (mBackground && previous != nullptr && current == nullptr) {
    // Detached without a frame: a page switch removes the view from the tree rather than replacing
    // the window root, so this is what releases the background owner in that path.
    previous->clearHdrBackground();
  }
  coral::ui::Layer::onWindowChanged(previous, current);
}

void TextureView::setImagePaint(Paint paint) {
  mPaint = std::move(paint);
  setNeedsPaint();
}

void TextureView::setPlaceholderColor(const Color color) {
  mPlaceholder = color;
  setNeedsPaint();
}

void TextureView::drawFallbackImage(RenderContext& context) {
  if (mImageFallback == nullptr || mImageFallback->width() <= 0 || mImageFallback->height() <= 0) {
    return;
  }
  auto& canvas = context.canvas();
  const Rect content = contentRect();
  canvas.save();
  if (clips()) canvas.clipRect(bounds());
  canvas.translate(content.getLeft(), content.getTop());
  canvas.scale(content.getWidth() / static_cast<float>(mImageFallback->width()),
    content.getHeight() / static_cast<float>(mImageFallback->height()));
  Paint paint = mPaint;
  paint.style = Paint::Style::kFill;
  canvas.drawImage(*mImageFallback, 0.0f, 0.0f, paint);
  canvas.restore();
}

void TextureView::draw(RenderContext& context) {
  if (!visible()) {
    return;
  }

  // A CPU image is the fallback source: it is only used when no GPU texture was set, and it goes
  // straight into the normal canvas at the same fitted rectangle a texture would occupy.
  if (mFrameTexture == nullptr && !mImage.isValid() && mImageFallback != nullptr) {
    drawFallbackImage(context);
    drawChildren(context);
    return;
  }

  graphics::ExternalImage image = mImage;
  std::shared_ptr<void> owner = mOwner;
  TextureColorInfo color = mColor;
  if (mFrameTexture != nullptr) {
    // The atomic front slot, color and sequence in one read; a producer that published between
    // two repaints is picked up here without the UI thread mirroring its frame state.
    if (const FrameTextureSample sample = mFrameTexture->sample(); sample.valid()) {
      image = sample.image;
      owner = mFrameTexture;
      color = sample.color;
    }
  }

  if (mBackground) {
    // The compositor draws a background frame before the canvas; do not also sample it into the
    // canvas, where an HDR image would be clipped to 8-bit SDR.
    if (image.isValid() && context.deviceSize().width > 0.0f && context.deviceSize().height > 0.0f) {
      const Rect area = contentRect();
      const float scale = context.uiScale();
      const float width = context.deviceSize().width;
      const float height = context.deviceSize().height;
      HdrBackground background;
      background.image = image;
      background.owner = std::move(owner);
      background.color = color;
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
  // A FrameTexture publishes a fresh image per slot; the direct path reuses the frame built in
  // setTexture(), which is what keeps a producer that repaints the same texture cheap.
  coral::ui::ContentFrame frame =
    mFrameTexture != nullptr ? coral::ui::detail::makeContentFrame(image, owner) : mFrame;
  if (!frame.valid() ||
      !context.supportsExternalImage() ||
      !context.drawContentFrame(frame, content, mPaint)) {
    Paint placeholder;
    placeholder.color = mPlaceholder;
    placeholder.style = Paint::Style::kFill;
    context.canvas().drawRect(content, placeholder);
  }
  drawChildren(context);
  if (clips()) {
    context.canvas().restore();
  }
}

void TextureView::onDeviceRecovered() {
  // The backend handles name resources on the old device; the producer must publish again. The
  // FrameTexture's imported slots belong to the same device, so the producer recreates the texture.
  clearTexture();
  coral::ui::Layer::onDeviceRecovered();
}

} // namespace coral::view
