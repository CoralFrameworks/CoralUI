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

#ifndef CORAL_UI_TEXTUREVIEW_H
#define CORAL_UI_TEXTUREVIEW_H

#include <coral/graphics/ExternalImage.h>
#include <coral/ui/ContentFrame.h>
#include <coral/ui/Layer.h>
#include <coral/ui/Types.h>

#include <memory>
#include <utility>

namespace coral::ui {

/** The primaries of a texture supplied to a `TextureView`. */
enum class TexturePrimaries : uint8_t { Srgb, DisplayP3, Bt2020 };

/** The transfer function of a texture supplied to a `TextureView`. */
enum class TextureTransfer : uint8_t { Srgb, Linear, Pq, Hlg };

/**
 * The colour description of a `TextureView` texture.
 *
 * `headroom` is the linear scale of the texture's diffuse white in the UI compositor; 1.0 means the
 * texture is ordinary SDR content. For PQ/HLG it is the display headroom the producer encoded for.
 */
struct TextureColorInfo {
  TexturePrimaries primaries = TexturePrimaries::Srgb;
  TextureTransfer transfer = TextureTransfer::Srgb;
  float headroom = 1.0f;

  [[nodiscard]] bool isHdr() const noexcept {
    return transfer == TextureTransfer::Pq || transfer == TextureTransfer::Hlg ||
           headroom > 1.0f;
  }
};

/**
 * A layer that samples a texture owned by the current GPU backend.
 *
 * This is the direct-texture counterpart of `ContentView`: a producer that already has a
 * `graphics::ExternalImage` on the window's device (a decoder surface, an effect graph output or a
 * render target) can hand it over without a staging copy. The command is recorded in the normal
 * layer order, so CoralUI controls can be children of the view and draw over the picture.
 *
 * The texture is borrowed. `owner` may hold a platform handle or a fence owner until the frame that
 * samples it is submitted; `TextureView` keeps it alive and releases it when the texture is replaced.
 */
class TextureView final : public Layer {
  public:
  TextureView();
  explicit TextureView(graphics::ExternalImage image, std::shared_ptr<void> owner = {},
                       TextureColorInfo color = {});
  ~TextureView() override;

  TextureView(const TextureView&) = delete;
  TextureView& operator=(const TextureView&) = delete;

  /** Replaces the sampled texture. Passing an invalid image clears the view. */
  void setTexture(const graphics::ExternalImage& image, std::shared_ptr<void> owner = {},
                  TextureColorInfo color = {});
  void clearTexture();

  /** Updates the colour description without replacing the texture. */
  void setColorInfo(TextureColorInfo color);
  [[nodiscard]] TextureColorInfo colorInfo() const noexcept { return mColor; }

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

  /** The image paint, white by default; alpha in the paint modulates the texture. */
  void setImagePaint(Paint paint);
  /** The fill shown when there is no valid texture or the canvas cannot sample one. */
  void setPlaceholderColor(Color color);

  void draw(RenderContext& context) override;
  void onDeviceRecovered() override;

  private:
  graphics::ExternalImage mImage;
  std::shared_ptr<void> mOwner;
  ContentFrame mFrame;
  TextureColorInfo mColor;
  bool mBackground = false;
  Paint mPaint;
  Color mPlaceholder;
};

} // namespace coral::ui

#endif // CORAL_UI_TEXTUREVIEW_H
