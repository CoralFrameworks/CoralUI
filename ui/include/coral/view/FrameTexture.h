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

#ifndef CORAL_VIEW_FRAMETEXTURE_H
#define CORAL_VIEW_FRAMETEXTURE_H

#include <coral/core/FrameSurface.h>
#include <coral/graphics/Enums.h>
#include <coral/graphics/ExternalImage.h>
#include <coral/ui/TextureColor.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace coral::view {

/**
 * How many buffers the ring keeps between the producer and the view.
 *
 * Two buffers are enough when the producer runs at the display cadence; three are the default
 * because a producer that renders ahead of the compositor would otherwise recycle the buffer the
 * view is still sampling on the next frame. The producer always writes a buffer the view is not
 * sampling, because the front index is published only after the copy completed.
 */
enum class FrameBufferCount : uint8_t {
  Double = 2,
  Triple = 3,
  /** Four slots for a producer that publishes repeated display-rate frames while the view holds a source frame. */
  Quad = 4,
};

/** What the frames in a `FrameTexture` look like. */
struct FrameTextureDescription {
  uint32_t width = 0;
  uint32_t height = 0;
  graphics::ColorType format = graphics::ColorType::kBGRA_8888;
  coral::ui::TextureColorInfo color;
  FrameBufferCount buffers = FrameBufferCount::Triple;

  [[nodiscard]] bool isValid() const noexcept {
    return width > 0 && height > 0 && format != graphics::ColorType::kUnknown;
  }
};

/**
 * One frame the producer hands to a `FrameTexture`.
 *
 * `surface` is the platform frame transport the producer rendered into; `coral::FrameSurface` is
 * CoralCore's surface contract, and CoralMedia's `VideoSurface` derives from it. A producer that
 * reuses one surface for every frame is the common case: the `FrameTexture` copies it into a private
 * ring buffer so the view can keep sampling the previous frame while the producer starts the next one.
 */
struct FrameTextureFrame {
  std::shared_ptr<coral::FrameSurface> surface;
  uint32_t width = 0;
  uint32_t height = 0;
  graphics::ColorType format = graphics::ColorType::kUnknown;
  coral::ui::TextureColorInfo color;
  int64_t timestampUs = 0;

  [[nodiscard]] bool isValid() const noexcept {
    return surface != nullptr && surface->isValid() && width > 0 && height > 0 &&
           format != graphics::ColorType::kUnknown;
  }
};

/**
 * One atomically read frame: the published image, the colour that goes with it and its sequence.
 */
struct FrameTextureSample {
  graphics::ExternalImage image;
  coral::ui::TextureColorInfo color;
  uint64_t sequence = 0;

  [[nodiscard]] bool valid() const noexcept { return image.isValid(); }
};

namespace detail {
struct FrameTextureAccess;
}

/**
 * The Coral counterpart of Android's `SurfaceTexture`.
 *
 * `FrameTexture` is the hand-off object between a media producer and a `TextureView`:
 *
 * - the producer calls `publish()` with the surface it just rendered and the frame's description;
 *   `publish()` captures that frame into a private ring buffer and publishes the slot atomically;
 * - the view samples `sample()` and compares `frameSequence()` to tell a new frame from a repaint.
 *
 * The ring is what prevents preview jitter. A producer such as CoralPlayer's effect graph renders
 * every frame into one platform surface; the compositor samples a `TextureView` at its own cadence, so
 * it can be reading the surface while the graph starts the next frame. Double or triple buffering
 * keeps the sampled slot stable until the producer has filled a different one. The transport differs
 * per platform -- an IOSurface and a Metal blit on Apple, a Direct3D 11 shared-texture ring on
 * Windows, a ring of textures on the window's Vulkan device on Linux -- while the slot rotation and
 * the atomics are shared.
 *
 * ## Creation
 *
 * A consumer creates one through `TextureView::createFrameTexture()`, which binds it to the window's
 * renderer device. The class deliberately has no public factory that names a device or a backend
 * type: the GUI surface API only names `graphics::` values.
 *
 * ## Threading
 *
 * | call | thread |
 * |---|---|
 * | `create` / `release` / `image` / `sample` | UI thread |
 * | `publish` / `setDefaultBufferSize` | producer thread (one producer; do not call concurrently) |
 * | `setDeferredPresentation` / `presentLatest` | UI thread |
 * | `setFrameAvailableCallback` | UI thread |
 *
 * The published front slot and the frame sequence are atomics; the view reads them with acquire
 * semantics after the producer published with release semantics.
 *
 * On Linux the ring lives on the window's Vulkan device because the RHI has no dmabuf import there:
 * `TextureView::createFrameTexture()`, `publish()` and `setDefaultBufferSize()` copy or allocate with
 * that device and must run on the thread that owns it (the window's renderer thread). A producer that
 * already renders with the same device should use `producerSurfaces()` and `publishProduced()`
 * instead, which touch no device state and are safe on the producer thread. Windows and Apple copy
 * through a transport of their own, so the general single-producer-thread contract applies there.
 */
class FrameTexture final {
public:
  /** Runs on the publishing thread; post to the UI thread before touching the layer tree. */
  using FrameAvailableCallback = std::function<void()>;

  ~FrameTexture();

  FrameTexture(const FrameTexture&) = delete;
  FrameTexture& operator=(const FrameTexture&) = delete;

  /** Whether the platform sink exists. A created instance stays valid until release(). */
  [[nodiscard]] bool isValid() const noexcept;

  /** The current description. */
  [[nodiscard]] FrameTextureDescription description() const;

  /** The number of ring slots actually configured. */
  [[nodiscard]] uint32_t bufferCount() const;

  /**
   * Resizes the ring, like `SurfaceTexture::setDefaultBufferSize`.
   *
   * This re-allocates the attachment buffers. Call it before the first publish or after a stream
   * resize; `publish()` also calls it automatically when a frame's size or format differs from the
   * current description. On Linux the new ring has to be created on the window's device, so call it
   * on the renderer thread (the same thread `publish()` uses there).
   */
  bool setDefaultBufferSize(uint32_t width, uint32_t height);

  /**
   * Updates the fallback colour description.
   *
   * A published frame that carries its own (non-default) colour wins; this is what a producer that
   * does not describe every frame -- or a view that wants to override the hint -- keeps instead.
   */
  void setColorInfo(coral::ui::TextureColorInfo color);

  /**
   * Captures @p frame into the back ring slot and publishes it atomically.
   *
   * The platform sink decides which surfaces it can capture: an IOSurface on Apple, an
   * `ID3D11Texture2D` on Windows and a `VkImage` on the window's Vulkan device on Linux. A surface of
   * another kind is refused, which is what the returned false reports.
   *
   * Returns false when the frame is invalid, the platform sink refused it, or the ring could not
   * be reconfigured. A failed publish does not advance the frame sequence.
   */
  bool publish(FrameTextureFrame frame);

  /**
   * The ring slots a producer can render into directly.
   *
   * <p>This is the zero-copy form of {@link publish}: a platform output node can render into one of
   * these surfaces and then call {@link publishProduced} for the same slot. The vector is empty when
   * the sink does not expose its slots, in which case the producer must use {@link publish}.
   *
   * <p>The handle depends on the platform: an `IOSurfaceRef` (Apple), an `ID3D11Texture2D*` whose
   * `GetDevice()` names the sink's Direct3D device (Windows), or a `VkImage` on the window's Vulkan
   * device (Linux). `FrameSurface::kind()` says which.
   */
  [[nodiscard]] std::vector<std::shared_ptr<coral::FrameSurface>> producerSurfaces() const;

  /**
   * Publishes a slot that the producer already rendered into.
   *
   * @param slot The slot index from {@link producerSurfaces}.
   * @return false when the texture is not configured or the slot is out of range. No copy runs.
   */
  bool publishProduced(uint32_t slot);

  /**
   * Chooses whether a publish also presents the new slot to the view.
   *
   * The default is true: a still image or a paused preview is visible as soon as it is published.
   * A video host that wants to release the frame at a display VSync sets it to false, calls
   * `presentLatest()` from its frame callback when the frame is due, and keeps the previous slot
   * visible until then. The first frame is still presented immediately so the view never starts
   * blank.
   */
  void setDeferredPresentation(bool deferred);

  /**
   * Makes the most recently published slot the presented one and requests a repaint.
   *
   * @return true when there is a published frame to present.
   */
  bool presentLatest();

  /** The image of the currently published slot, or an invalid image when none was published. */
  [[nodiscard]] graphics::ExternalImage image();

  /**
   * The published image, colour and sequence read together.
   *
   * This is the form a view should use: it takes the internal lock once and returns a consistent
   * record, instead of pairing a separate `image()` and `colorInfo()` call with a sequence that may
   * already have advanced.
   */
  [[nodiscard]] FrameTextureSample sample();

  [[nodiscard]] coral::ui::TextureColorInfo colorInfo() const;

  /**
   * The number of frames published so far.
   *
   * Zero means no frame has been published; the counter only grows.
   */
  [[nodiscard]] uint64_t frameSequence() const noexcept;

  /** The sequence of the slot the view is actually sampling. */
  [[nodiscard]] uint64_t presentedFrameSequence() const noexcept;

  /** The number of publishes the sink refused since creation. */
  [[nodiscard]] uint64_t droppedFrameCount() const noexcept;

  [[nodiscard]] bool hasFrame() const noexcept;

  /** Replaces the callback invoked after every successful publish. */
  void setFrameAvailableCallback(FrameAvailableCallback callback);

  /** Drops the published frame; the sequence keeps growing (a later publish is still new). */
  void clear();

  /**
   * Releases the ring and destroys its imported textures. Call on the UI thread, while the window's
   * renderer device is still alive, and do not publish afterwards.
   *
   * The destructor now reclaims the imported slots when the renderer device is still alive: a ring
   * retired on a live window (a page switch, or a `TextureView` recreated in place) must not leak its
   * imported IOSurfaces. During window teardown the window invalidates the borrowed renderer handle
   * first, so the destructor takes the weak path and leaves those imports to the device that is going
   * away. Calling `release()` explicitly is still the way to reclaim them before the window closes.
   */
  void release();

private:
  struct Impl;

  explicit FrameTexture(std::unique_ptr<Impl> impl);

  void shutdown();
  bool configureLocked(const FrameTextureDescription& description);
  void notifyFrameAvailable() const;

  std::unique_ptr<Impl> mImpl;

  friend struct detail::FrameTextureAccess;
};

} // namespace coral::view

#endif // CORAL_VIEW_FRAMETEXTURE_H
