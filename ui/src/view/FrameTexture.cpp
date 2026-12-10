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

#include <coral/view/FrameTexture.h>

#include "FrameTextureInternal.h"

#include <coral/ui/WindowBackend.h>

#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <utility>

namespace coral::view {
namespace {

bool isDefaultColor(const coral::ui::TextureColorInfo& color) noexcept {
  return color.primaries == coral::ui::TexturePrimaries::Srgb &&
         color.transfer == coral::ui::TextureTransfer::Srgb && color.headroom <= 1.0f;
}

uint32_t slotCount(const FrameBufferCount count) noexcept {
  return static_cast<uint32_t>(count);
}

} // namespace anonymous

struct FrameTexture::Impl {
  std::unique_ptr<detail::FrameTextureSink> sink;
  /** Keeps the window's renderer handle alive for as long as the sink can import into it. */
  std::shared_ptr<coral::ui::RendererDevice> device;

  mutable std::shared_mutex mutex;
  FrameTextureDescription description;
  coral::ui::TextureColorInfo color;
  bool configured = false;
  uint32_t back = 0;

  std::atomic<uint32_t> front { 0 };
  std::atomic<uint32_t> presented { 0 };
  std::atomic<uint64_t> sequence { 0 };
  std::atomic<uint64_t> presentedSequence { 0 };
  std::atomic<uint64_t> dropped { 0 };
  std::atomic<bool> hasFrame { false };
  std::atomic<bool> hasPresented { false };
  std::atomic<bool> deferredPresentation { false };

  mutable std::mutex callbackMutex;
  FrameAvailableCallback frameAvailable;
};

FrameTexture::FrameTexture(std::unique_ptr<Impl> impl) : mImpl(std::move(impl)) {}

FrameTexture::~FrameTexture() { shutdown(); }

bool FrameTexture::isValid() const noexcept { return mImpl != nullptr && mImpl->sink != nullptr; }

FrameTextureDescription FrameTexture::description() const {
  if (mImpl == nullptr) return {};
  const std::shared_lock lock(mImpl->mutex);
  return mImpl->description;
}

uint32_t FrameTexture::bufferCount() const {
  if (mImpl == nullptr) return 0;
  const std::shared_lock lock(mImpl->mutex);
  if (!mImpl->configured) return 0;
  return slotCount(mImpl->description.buffers);
}

bool FrameTexture::setDefaultBufferSize(const uint32_t width, const uint32_t height) {
  if (mImpl == nullptr || width == 0 || height == 0) return false;
  const std::unique_lock lock(mImpl->mutex);
  if (mImpl->sink == nullptr) return false;
  FrameTextureDescription next = mImpl->description;
  next.width = width;
  next.height = height;
  if (next.format == graphics::ColorType::kUnknown) next.format = graphics::ColorType::kBGRA_8888;
  return configureLocked(next);
}

void FrameTexture::setColorInfo(coral::ui::TextureColorInfo color) {
  if (mImpl == nullptr) return;
  const std::unique_lock lock(mImpl->mutex);
  mImpl->color = color;
  mImpl->description.color = std::move(color);
}

bool FrameTexture::configureLocked(const FrameTextureDescription& description) {
  if (mImpl == nullptr || mImpl->sink == nullptr || !description.isValid()) return false;
  if (!mImpl->sink->configure(description)) {
    // A failed (re)configure leaves no usable ring: a failed configure drops the old slots. Mark the
    // texture unconfigured so the next publish retries instead of feeding a ring that is not there.
    mImpl->configured = false;
    mImpl->hasFrame.store(false, std::memory_order_release);
    mImpl->hasPresented.store(false, std::memory_order_release);
    return false;
  }
  mImpl->description = description;
  mImpl->color = description.color;
  mImpl->configured = true;
  mImpl->back = 0;
  // A reconfigured ring has no published content; the sequence keeps growing so a view that holds
  // an older sequence still sees the next publish as new.
  mImpl->front.store(0, std::memory_order_release);
  mImpl->hasFrame.store(false, std::memory_order_release);
  mImpl->hasPresented.store(false, std::memory_order_release);
  return true;
}

bool FrameTexture::publish(FrameTextureFrame frame) {
  if (mImpl == nullptr || !frame.isValid()) {
    if (mImpl != nullptr) mImpl->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }

  {
    const std::unique_lock lock(mImpl->mutex);
    if (mImpl->sink == nullptr) {
      mImpl->dropped.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    if (!mImpl->configured || mImpl->description.width != frame.width ||
        mImpl->description.height != frame.height ||
        mImpl->description.format != frame.format) {
      FrameTextureDescription next = mImpl->description;
      next.width = frame.width;
      next.height = frame.height;
      next.format = frame.format;
      if (!configureLocked(next)) {
        mImpl->dropped.fetch_add(1, std::memory_order_relaxed);
        return false;
      }
    }
  }

  uint32_t slot = 0;
  bool captured = false;
  {
    // Shared: a concurrent image() on another slot is allowed; configure()/release() are not.
    const std::shared_lock lock(mImpl->mutex);
    if (mImpl->sink == nullptr) {
      mImpl->dropped.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    slot = mImpl->back;
    captured = mImpl->sink->capture(slot, frame);
  }
  if (!captured) {
    mImpl->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }

  {
    const std::unique_lock lock(mImpl->mutex);
    // release() may have run between the capture and this lock.
    if (mImpl->sink == nullptr) {
      mImpl->dropped.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    // A producer that does not describe its frame keeps the hint last set on this texture.
    if (!isDefaultColor(frame.color)) mImpl->color = frame.color;
    mImpl->description.color = mImpl->color;
    mImpl->back = (slot + 1) % slotCount(mImpl->description.buffers);
  }

  // Publish with release: a view that acquire-loads the slot sees the completed capture and the
  // colour description above.
  mImpl->front.store(slot, std::memory_order_release);
  const uint64_t publishedSequence =
          mImpl->sequence.fetch_add(1, std::memory_order_acq_rel) + 1;
  mImpl->hasFrame.store(true, std::memory_order_release);
  if (!mImpl->deferredPresentation.load(std::memory_order_acquire) ||
      !mImpl->hasPresented.load(std::memory_order_acquire)) {
    mImpl->presented.store(slot, std::memory_order_release);
    mImpl->presentedSequence.store(publishedSequence, std::memory_order_release);
    mImpl->hasPresented.store(true, std::memory_order_release);
    notifyFrameAvailable();
  }
  return true;
}

graphics::ExternalImage FrameTexture::image() {
  if (mImpl == nullptr) return {};
  const std::shared_lock lock(mImpl->mutex);
  if (mImpl->sink == nullptr || !mImpl->hasFrame.load(std::memory_order_acquire)) return {};
  const uint32_t slot = mImpl->hasPresented.load(std::memory_order_acquire)
          ? mImpl->presented.load(std::memory_order_acquire)
          : mImpl->front.load(std::memory_order_acquire);
  return mImpl->sink->image(slot);
}

FrameTextureSample FrameTexture::sample() {
  if (mImpl == nullptr) return {};
  const std::shared_lock lock(mImpl->mutex);
  if (mImpl->sink == nullptr || !mImpl->hasFrame.load(std::memory_order_acquire)) return {};
  const bool presented = mImpl->hasPresented.load(std::memory_order_acquire);
  FrameTextureSample sample;
  sample.image = mImpl->sink->image(
          presented ? mImpl->presented.load(std::memory_order_acquire)
                    : mImpl->front.load(std::memory_order_acquire));
  sample.color = mImpl->color;
  sample.sequence = presented
          ? mImpl->presentedSequence.load(std::memory_order_acquire)
          : mImpl->sequence.load(std::memory_order_acquire);
  return sample;
}

void FrameTexture::setDeferredPresentation(const bool deferred) {
  if (mImpl == nullptr) return;
  {
    mImpl->deferredPresentation.store(deferred, std::memory_order_release);
  }
  if (!deferred) (void) presentLatest();
}

std::vector<std::shared_ptr<coral::FrameSurface>> FrameTexture::producerSurfaces() const {
  std::vector<std::shared_ptr<coral::FrameSurface>> surfaces;
  if (mImpl == nullptr) return surfaces;
  const std::shared_lock lock(mImpl->mutex);
  if (mImpl->sink == nullptr || !mImpl->configured) return surfaces;
  const uint32_t count = slotCount(mImpl->description.buffers);
  surfaces.reserve(count);
  for (uint32_t slot = 0; slot < count; ++slot) {
    surfaces.push_back(mImpl->sink->surface(slot));
  }
  return surfaces;
}

bool FrameTexture::publishProduced(const uint32_t slot) {
  if (mImpl == nullptr) return false;
  uint64_t publishedSequence = 0;
  {
    const std::shared_lock lock(mImpl->mutex);
    if (mImpl->sink == nullptr || !mImpl->configured) return false;
    if (slot >= slotCount(mImpl->description.buffers)) return false;
  }
  mImpl->front.store(slot, std::memory_order_release);
  publishedSequence = mImpl->sequence.fetch_add(1, std::memory_order_acq_rel) + 1;
  mImpl->hasFrame.store(true, std::memory_order_release);
  if (!mImpl->deferredPresentation.load(std::memory_order_acquire) ||
      !mImpl->hasPresented.load(std::memory_order_acquire)) {
    mImpl->presented.store(slot, std::memory_order_release);
    mImpl->presentedSequence.store(publishedSequence, std::memory_order_release);
    mImpl->hasPresented.store(true, std::memory_order_release);
    notifyFrameAvailable();
  }
  return true;
}

bool FrameTexture::presentLatest() {
  if (mImpl == nullptr) return false;
  uint32_t slot = 0;
  uint64_t sequence = 0;
  {
    const std::shared_lock lock(mImpl->mutex);
    if (mImpl->sink == nullptr || !mImpl->hasFrame.load(std::memory_order_acquire)) return false;
    slot = mImpl->front.load(std::memory_order_acquire);
    sequence = mImpl->sequence.load(std::memory_order_acquire);
  }
  mImpl->presented.store(slot, std::memory_order_release);
  mImpl->presentedSequence.store(sequence, std::memory_order_release);
  mImpl->hasPresented.store(true, std::memory_order_release);
  notifyFrameAvailable();
  return true;
}

coral::ui::TextureColorInfo FrameTexture::colorInfo() const {
  if (mImpl == nullptr) return {};
  const std::shared_lock lock(mImpl->mutex);
  return mImpl->color;
}

uint64_t FrameTexture::frameSequence() const noexcept {
  return mImpl != nullptr ? mImpl->sequence.load(std::memory_order_acquire) : 0;
}

uint64_t FrameTexture::presentedFrameSequence() const noexcept {
  if (mImpl == nullptr) return 0;
  return mImpl->hasPresented.load(std::memory_order_acquire)
          ? mImpl->presentedSequence.load(std::memory_order_acquire)
          : 0;
}

uint64_t FrameTexture::droppedFrameCount() const noexcept {
  return mImpl != nullptr ? mImpl->dropped.load(std::memory_order_relaxed) : 0;
}

bool FrameTexture::hasFrame() const noexcept {
  return mImpl != nullptr && mImpl->hasFrame.load(std::memory_order_acquire);
}

void FrameTexture::setFrameAvailableCallback(FrameAvailableCallback callback) {
  if (mImpl == nullptr) return;
  const std::lock_guard lock(mImpl->callbackMutex);
  mImpl->frameAvailable = std::move(callback);
}

void FrameTexture::notifyFrameAvailable() const {
  if (mImpl == nullptr) return;
  FrameAvailableCallback callback;
  {
    const std::lock_guard lock(mImpl->callbackMutex);
    callback = mImpl->frameAvailable;
  }
  if (callback) callback();
}

void FrameTexture::clear() {
  if (mImpl == nullptr) return;
  const std::unique_lock lock(mImpl->mutex);
  if (mImpl->sink != nullptr) mImpl->sink->clear();
  mImpl->hasFrame.store(false, std::memory_order_release);
  mImpl->hasPresented.store(false, std::memory_order_release);
}

void FrameTexture::release() {
  if (mImpl == nullptr) return;
  const std::unique_lock lock(mImpl->mutex);
  if (mImpl->sink == nullptr) return;
  mImpl->sink->release(true);
  mImpl->sink.reset();
  mImpl->device.reset();
  mImpl->configured = false;
  mImpl->hasFrame.store(false, std::memory_order_release);
  mImpl->hasPresented.store(false, std::memory_order_release);
}

void FrameTexture::shutdown() {
  if (mImpl == nullptr) return;
  const std::unique_lock lock(mImpl->mutex);
  if (mImpl->sink == nullptr) return;
  // A ring retired while its window is alive -- a page switch, or a TextureView recreated in place --
  // can destroy its imported textures here, which is what reclaims their IOSurfaces. During window
  // teardown the handle has been invalidated first, so the weak path below leaves the imports to the
  // device that is going away rather than touching a dangling backend pointer.
  const bool deviceAlive = mImpl->device != nullptr && mImpl->device->valid();
  mImpl->sink->release(deviceAlive);
  mImpl->sink.reset();
  mImpl->device.reset();
  mImpl->configured = false;
  mImpl->hasFrame.store(false, std::memory_order_release);
  mImpl->hasPresented.store(false, std::memory_order_release);
}

namespace detail {

std::shared_ptr<FrameTexture> FrameTextureAccess::make(
        std::unique_ptr<FrameTextureSink> sink,
        std::shared_ptr<coral::ui::RendererDevice> device,
        const FrameTextureDescription& description) {
  if (sink == nullptr) return nullptr;
  auto impl = std::make_unique<FrameTexture::Impl>();
  impl->sink = std::move(sink);
  impl->device = std::move(device);
  auto texture = std::shared_ptr<FrameTexture>(new FrameTexture(std::move(impl)));
  if (description.width > 0 || description.height > 0) {
    const std::unique_lock lock(texture->mImpl->mutex);
    if (!texture->configureLocked(description)) return nullptr;
  }
  return texture;
}

std::shared_ptr<FrameTexture> createFrameTexture(
        std::shared_ptr<coral::ui::RendererDevice> device,
        const FrameTextureDescription& description) {
  if (device == nullptr || !device->valid()) return nullptr;
  // Resolve the raw device before handing `device` to `make`: argument evaluation order is
  // unspecified, and a move of the shared_ptr into `make` before this dereference would leave
  // `*device` naming a moved-from handle.
  backend::Device* const raw = coral::ui::detail::deviceOf(*device);
  return FrameTextureAccess::make(createPlatformFrameTextureSink(raw), std::move(device), description);
}

std::shared_ptr<FrameTexture> createFrameTextureWithSink(
        std::unique_ptr<FrameTextureSink> sink, const FrameTextureDescription& description) {
  return FrameTextureAccess::make(std::move(sink), nullptr, description);
}

} // namespace detail

} // namespace coral::view
