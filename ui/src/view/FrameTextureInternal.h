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

#ifndef CORAL_VIEW_FRAMETEXTUREINTERNAL_H
#define CORAL_VIEW_FRAMETEXTUREINTERNAL_H

#include <coral/view/FrameTexture.h>

#include <coral/ui/RendererDevice.h>

#include <memory>

namespace backend {
class Device;
}

namespace coral::view::detail {

/**
 * The platform port behind a `FrameTexture`.
 *
 * The shared `FrameTexture` owns the ring policy (slot rotation, frame sequence, the atomic front
 * index); a sink owns the platform objects and the GPU copy. Apple's sink allocates an IOSurface
 * ring, blits the producer's surface into a back slot on its own Metal queue and imports each slot
 * into the window's renderer device on first use. The Windows sink allocates a ring of Direct3D 11
 * shared textures, copies with a private D3D11 device and imports each slot into the window's
 * Vulkan device. The Linux sink keeps the ring on the window's own Vulkan device, so a producer that
 * renders with that device can write a slot directly and a foreign Vulkan image is copied with a
 * one-shot command buffer. A backend without such a transport provides no sink.
 *
 * A sink is created and driven by one thread for `capture` (the producer thread, or the window's
 * renderer thread on Linux, where the ring lives on that device), and by the view thread for `image`;
 * both may run concurrently on different slots, which is why `FrameTexture` takes a shared lock
 * around them and a unique lock around `configure`/`release`.
 */
class FrameTextureSink {
 public:
  virtual ~FrameTextureSink() = default;

  /** Allocates the ring. May be called again to resize; old slots are retired. */
  virtual bool configure(const FrameTextureDescription& description) = 0;

  /** Copies @p frame into @p slot. Called on the producer thread with a frame that is complete. */
  virtual bool capture(uint32_t slot, const FrameTextureFrame& frame) = 0;

  /** The platform surface backing @p slot, or null when this sink does not expose one. */
  [[nodiscard]] virtual std::shared_ptr<coral::FrameSurface> surface(uint32_t /*slot*/) {
    return nullptr;
  }

  /** The image of @p slot, imported into the window device on first call (view thread). */
  [[nodiscard]] virtual graphics::ExternalImage image(uint32_t slot) = 0;

  /** Forgets the slot contents without releasing the ring (the sequence keeps growing). */
  virtual void clear() = 0;

  /**
   * Releases the platform objects. Called on the view thread.
   *
   * @param destroyDeviceResources true only when the caller knows the renderer device is still
   *        alive; it destroys the imported textures immediately. The destructor path passes false
   *        and leaves them to the device's pool, because a layer tree released during window
   *        teardown can outlive the device pointer.
   */
  virtual void release(bool destroyDeviceResources) = 0;
};

/**
 * Creates the sink for this platform, or null when the running backend cannot carry frames.
 *
 * This is the only platform selection point: Apple answers with a Metal/IOSurface sink, Windows with
 * a Direct3D 11 sink over the Vulkan import, and Linux with a Vulkan-device ring. A backend the
 * platform sink cannot drive (macOS OpenGL, Windows OpenGL, Linux OpenGL) answers null, which makes
 * `TextureView` fall back to the direct `setTexture(graphics::ExternalImage)` path.
 */
[[nodiscard]] std::unique_ptr<FrameTextureSink> createPlatformFrameTextureSink(backend::Device* device);

/**
 * The construction bridge for the view and the tests.
 *
 * It is a friend of `FrameTexture` because the public class has no factory that would name a device
 * or a backend type.
 */
struct FrameTextureAccess {
  [[nodiscard]] static std::shared_ptr<FrameTexture> make(
    std::unique_ptr<FrameTextureSink> sink,
    std::shared_ptr<coral::ui::RendererDevice> device,
    const FrameTextureDescription& description);
};

/**
 * Creates a texture on @p device's renderer, or null when the backend has no usable sink.
 *
 * `TextureView::createFrameTexture()` calls this; the public view API never names a backend type.
 */
[[nodiscard]] std::shared_ptr<FrameTexture> createFrameTexture(
  std::shared_ptr<coral::ui::RendererDevice> device,
  const FrameTextureDescription& description);

/** Test/advanced form: adopts a sink without a window device. */
[[nodiscard]] std::shared_ptr<FrameTexture> createFrameTextureWithSink(
  std::unique_ptr<FrameTextureSink> sink, const FrameTextureDescription& description = {});

} // namespace coral::view::detail

#endif // CORAL_VIEW_FRAMETEXTUREINTERNAL_H
