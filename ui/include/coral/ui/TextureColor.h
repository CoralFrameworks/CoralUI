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

#ifndef CORAL_UI_TEXTURECOLOR_H
#define CORAL_UI_TEXTURECOLOR_H

#include <coral/graphics/ExternalImage.h>

#include <cstdint>
#include <memory>

namespace coral::ui {

/** How a `TextureView` fits its texture into its bounds. */
enum class TextureScaleMode : uint8_t {
  /** Fill the layer, distorting the texture. */
  Stretch = 0,
  /** Preserve the aspect ratio and letterbox. */
  Fit = 1,
  /** Preserve the aspect ratio and crop at the layer bounds. */
  Fill = 2,
};

/** The primaries of a texture supplied to a `TextureView` or an HDR background. */
enum class TexturePrimaries : uint8_t { Srgb = 0, DisplayP3 = 1, Bt2020 = 2 };

/** The transfer function of a texture supplied to a `TextureView` or an HDR background. */
enum class TextureTransfer : uint8_t { Srgb = 0, Linear = 1, Pq = 2, Hlg = 3 };

/**
 * The colour description of a texture.
 *
 * `headroom` is the linear value of diffuse white in the compositor; 1.0 means ordinary SDR content.
 * For PQ/HLG it may carry the peak display luminance the producer encoded for, in cd/m^2.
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
 * A texture composited behind the SDR UI canvas on the next frame.
 *
 * The destination is normalized top-left coordinates. A window forwards it to its presentation
 * surface; a platform without an HDR composition path ignores it.
 */
struct HdrBackground {
  graphics::ExternalImage image;
  std::shared_ptr<void> owner;
  TextureColorInfo color;
  float x = 0.0f;
  float y = 0.0f;
  float width = 1.0f;
  float height = 1.0f;

  [[nodiscard]] bool valid() const noexcept {
    return image.isValid() && width > 0.0f && height > 0.0f;
  }
};

} // namespace coral::ui

#endif // CORAL_UI_TEXTURECOLOR_H
