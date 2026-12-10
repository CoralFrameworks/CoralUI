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

#ifndef CORAL_VIEW_TEXTUREVIEW_H
#define CORAL_VIEW_TEXTUREVIEW_H

#include <coral/graphics/ExternalImage.h>
#include <coral/ui/ContentFrame.h>
#include <coral/ui/Layer.h>
#include <coral/ui/TextureColor.h>
#include <coral/ui/Types.h>
#include <coral/view/FrameTexture.h>

#include <memory>
#include <utility>

namespace graphics {
class Image;
} // namespace graphics

namespace coral::view {

/**
 * The Coral counterpart of Android's `TextureView`.
 *
 * A `TextureView` is a normal layer: it has bounds, children, clips and hit testing, and CoralUI
 * controls draw over the picture. It samples one of two sources:
 *
 * - a `FrameTexture` (the `SurfaceTexture` analogue), which owns the producer hand-off and the
 *   double/triple-buffered ring. This is the path a player uses: the producer publishes into the
 *   `FrameTexture`, and the view only reads the published slot;
 * - a borrowed `graphics::ExternalImage`, for a producer that already owns a stable texture and
 *   wants to hand it over directly;
 * - a CPU `graphics::Image` fallback (`setImage`), for a producer that only has decoded pixels or a
 *   window device that cannot import the platform texture. It is drawn into the same canvas at the
 *   same fitted rectangle, so a host keeps one video control instead of pairing this view with a
 *   separate image layer.
 *
 * The view never copies a GPU frame. Whichever source is current, the texture is recorded as an
 * external-image command in the normal layer order, so the UI canvas composites it with the rest of
 * the layer tree on the same device.
 *
 * ## Threading
 *
 * `setTexture`, `setFrameTexture`, `notifyFrameAvailable` and every `Layer` call run on the UI
 * thread. `FrameTexture::publish` runs on the producer thread and ends by posting a callback; the
 * application wires that callback to `notifyFrameAvailable` (through `Window::post`) so the view
 * paints the frame the producer just published.
 */
class TextureView final : public coral::ui::Layer {
public:
  TextureView();
  explicit TextureView(const graphics::ExternalImage& image, std::shared_ptr<void> owner = {},
    coral::ui::TextureColorInfo color = {});
  ~TextureView() override;

  TextureView(const TextureView&) = delete;
  TextureView& operator=(const TextureView&) = delete;

  /** Replaces the sampled texture. Passing an invalid image clears the view. */
  void setTexture(const graphics::ExternalImage& image, std::shared_ptr<void> owner = {},
    coral::ui::TextureColorInfo color = {});
  void clearTexture();

  /**
   * Shows a CPU image when the view has no texture source.
   *
   * This is the fallback for a producer that only has decoded pixels (a readback path or a backend
   * whose window device cannot import a platform texture). The image is sampled into the canvas
   * with the same fit/fill/stretch rule as a texture, so a host can keep one `TextureView` for
   * every source instead of pairing it with a separate image layer. A `FrameTexture` or an
   * external texture always wins over the fallback; passing null removes it.
   */
  void setImage(std::shared_ptr<const graphics::Image> image);
  [[nodiscard]] bool hasImage() const noexcept { return mImageFallback != nullptr; }

  /**
   * Creates a `FrameTexture` on this view's window renderer and makes it the current source.
   *
   * This is the preferred way to produce a frame surface: the GUI API never names a backend device,
   * and the returned texture is already attached to the view. Returns null when the view is not
   * attached to a window, the window has no renderer device, or the backend cannot import the
   * platform surface (in which case the view keeps the direct `setTexture()` path).
   */
  [[nodiscard]] std::shared_ptr<FrameTexture> createFrameTexture(const FrameTextureDescription& description);

  /**
   * Samples @p texture instead of a borrowed image.
   *
   * The view keeps the texture alive; the producer publishes into it and the frame that reaches
   * the canvas is always the atomically published front slot. Passing null leaves the view with no
   * source -- the placeholder -- until `setTexture()` or another `FrameTexture` is set.
   */
  void setFrameTexture(std::shared_ptr<FrameTexture> texture);
  [[nodiscard]] FrameTexture* frameTexture() const noexcept;

  /**
   * Marks the view for repaint after a frame arrived. Call on the UI thread.
   *
   * The application's frame-available callback posts this. It is deliberately not called from
   * `FrameTexture` directly, because the callback runs on the producer thread and the layer tree is
   * UI-thread affine.
   */
  void notifyFrameAvailable();

  /** Updates the colour description without replacing the texture. */
  void setColorInfo(coral::ui::TextureColorInfo color);
  [[nodiscard]] coral::ui::TextureColorInfo colorInfo() const;

  /**
   * Marks the view as the window's HDR background.
   *
   * A background view is composed before the SDR UI canvas: the texture is converted into the
   * window's linear 16F target and the rest of the UI (transparent over the video stage) is drawn on
   * top. Without the flag the texture is sampled into the canvas as SDR content.
   */
  void setBackground(bool background);
  [[nodiscard]] bool isBackground() const noexcept { return mBackground; }
  [[nodiscard]] bool hasTexture() const noexcept;

  /** How the texture is fitted into the layer bounds; stretch by default. */
  void setScaleMode(coral::ui::TextureScaleMode mode);
  [[nodiscard]] coral::ui::TextureScaleMode scaleMode() const noexcept { return mScaleMode; }

  /** The image paint, white by default; alpha in the paint modulates the texture. */
  void setImagePaint(coral::ui::Paint paint);

  /** The fill shown when there is no valid texture or the canvas cannot sample one. */
  void setPlaceholderColor(coral::ui::Color color);

  /**
   * Reports the source's intrinsic size, not the bounds the last layout assigned.
   *
   * Reporting `bounds()` here made a shrink-to-fit parent feed its own output back in: the first
   * layout shrank the view a little, the next rebuild measured the smaller bounds and shrank them
   * again, so the picture crept smaller on every remount (every page switch in the gallery).
   */
  coral::ui::Size measure(const coral::ui::Size& available) override;

  void draw(coral::ui::RenderContext& context) override;
  void onDeviceRecovered() override;
  void onWindowChanged(coral::ui::Window* previous, coral::ui::Window* current) override;

private:
  [[nodiscard]] coral::ui::Rect contentRect() const;
  [[nodiscard]] coral::ui::Size sourceSize() const;
  void drawFallbackImage(coral::ui::RenderContext& context);
  /** Drops the window-level background this view owns, if it is the background view. */
  void clearHostBackground();

  std::shared_ptr<FrameTexture> mFrameTexture;
  std::shared_ptr<const graphics::Image> mImageFallback;
  graphics::ExternalImage mImage;
  std::shared_ptr<void> mOwner;
  coral::ui::ContentFrame mFrame;
  coral::ui::TextureColorInfo mColor;
  coral::ui::TextureScaleMode mScaleMode = coral::ui::TextureScaleMode::Stretch;
  bool mBackground = false;
  coral::ui::Paint mPaint;
  coral::ui::Color mPlaceholder;
};

} // namespace coral::view

#endif // CORAL_VIEW_TEXTUREVIEW_H
