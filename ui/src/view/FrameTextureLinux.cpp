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

#include "FrameTextureInternal.h"

#if defined(__linux__) && !defined(__ANDROID__)

#include <coral/backend/Device.h>
#include <coral/backend/Handles.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace coral::view::detail {
namespace {

bool isSupportedFormat(const graphics::ColorType format) noexcept {
  return format == graphics::ColorType::kBGRA_8888 || format == graphics::ColorType::kRGBA_8888 ||
         format == graphics::ColorType::kRGBA_F16 || format == graphics::ColorType::kRGBA_F16Norm;
}

backend::PixelFormat backendFormat(const graphics::ColorType format) noexcept {
  switch (format) {
    case graphics::ColorType::kRGBA_8888:
      return backend::PixelFormat::R8G8B8A8_UNORM;
    case graphics::ColorType::kRGBA_F16:
    case graphics::ColorType::kRGBA_F16Norm:
      return backend::PixelFormat::R16G16B16A16_SFLOAT;
    case graphics::ColorType::kBGRA_8888:
    default:
      return backend::PixelFormat::B8G8R8A8_UNORM;
  }
}

/**
 * A ring slot exposed to a producer that renders with the window's Vulkan device.
 *
 * The handle is the slot's `VkImage`. A GPU producer creates a view over it (the effect module's
 * `VulkanExternalTexture` does exactly that) and renders into it, then calls `publishProduced()`.
 * No copy runs: the view samples the same image the producer wrote.
 */
class VulkanFrameSurface final : public coral::FrameSurface {
public:
  explicit VulkanFrameSurface(void* image) : mImage(image) {
  }

  [[nodiscard]] void* getInstance() const override { return mImage; }
  [[nodiscard]] bool isValid() const override { return mImage != nullptr; }
  [[nodiscard]] FrameSurfaceKind kind() const override { return FrameSurfaceKind::VulkanImage; }

  void release() override {
    /* the ring owns the image */
  }

private:
  void* mImage = nullptr;
};

/**
 * The Linux sink: a ring of textures owned by the window's Vulkan device.
 *
 * Unlike the Apple and Windows sinks there is no second API to bridge to: a Linux window's default
 * backend is Vulkan, and the RHI has no import for a dmabuf, so the ring has to live on the window's
 * own `VkDevice`. That makes the design closer to Android's `BufferQueue` than to the IOSurface
 * bridge:
 *
 * - `configure` creates one RHI texture per slot on the window device. `image()` returns those
 *   handles directly; nothing is imported.
 * - `surface()` exposes each slot's `VkImage`, so a producer that renders with the same device can
 *   write into a slot and publish it with `publishProduced()` -- the zero-copy path.
 * - `publish()` accepts a `FrameSurfaceKind::VulkanImage` frame and copies it into the back slot with
 *   a one-shot command buffer, waiting for the submission before returning. The image must belong to
 *   the window's `VkDevice`, and the copy runs on the thread that owns the device.
 *
 * The OpenGL backend on Linux has no equivalent for a Vulkan image and is not covered; the factory
 * returns null there and `TextureView` keeps the direct `setTexture()` path.
 */
class LinuxFrameTextureSink final : public FrameTextureSink {
public:
  explicit LinuxFrameTextureSink(backend::Device* device) noexcept
    : mDevice(device) {
  }

  ~LinuxFrameTextureSink() override { release(false); }

  LinuxFrameTextureSink(const LinuxFrameTextureSink&) = delete;
  LinuxFrameTextureSink& operator=(const LinuxFrameTextureSink&) = delete;

  [[nodiscard]] bool isValid() const noexcept { return mDevice != nullptr; }

  bool configure(const FrameTextureDescription& description) override {
    if (!isValid() || !description.isValid() || !isSupportedFormat(description.format)) {
      return false;
    }
    // configure() runs on the device's own thread (the window's renderer), so destroying the old
    // ring here is safe. A failed reconfigure must not leave half a ring behind.
    destroySlots();
    mWidth = description.width;
    mHeight = description.height;
    mFormat = description.format == graphics::ColorType::kRGBA_F16Norm
                ? graphics::ColorType::kRGBA_F16
                : description.format;
    mBackendFormat = backendFormat(description.format);

    const uint32_t count = static_cast<uint32_t>(description.buffers);
    mSlots.resize(count);
    for (uint32_t index = 0; index < count; ++index) {
      Slot& slot = mSlots[index];
      backend::TextureDescriptor texture = backend::TextureDescriptor::texture2D(mWidth, mHeight, mBackendFormat,
        static_cast<backend::TextureUsages>(
          backend::TextureUsage::Sampled | backend::TextureUsage::ColorAttachment));
      texture.label = "FrameTexture ring";
      if (!backend::isSuccess(mDevice->createTexture(texture, &slot.texture)) || !slot.texture.valid()) {
        destroySlots();
        return false;
      }
      const backend::NativeTexture native = mDevice->getNativeTexture(slot.texture);
      slot.image = native.valid() ? native.object : nullptr;
      if (slot.image == nullptr) {
        destroySlots();
        return false;
      }
      slot.sample.texture = slot.texture;
      slot.sample.width = mWidth;
      slot.sample.height = mHeight;
      slot.sample.format = mBackendFormat;
      slot.sample.premultiplied = false;
      // Vulkan stores row 0 at the top, which is the canvas' top-left convention.
      slot.sample.bottomUp = false;
    }
    return true;
  }

  bool capture(const uint32_t slot, const FrameTextureFrame& frame) override {
    if (slot >= mSlots.size() || !frame.isValid() || mDevice == nullptr) return false;
    if (frame.width != mWidth || frame.height != mHeight || frame.format != mFormat) return false;

    const coral::FrameSurfaceKind kind = frame.surface->kind();
    if (kind != coral::FrameSurfaceKind::VulkanImage && kind != coral::FrameSurfaceKind::Unknown) {
      return false;
    }
    void* source = frame.surface->getInstance();
    if (source == nullptr) return false;

    Slot& target = mSlots[slot];
    if (source == target.image) {
      // A producer that rendered into the ring slot itself needs no copy.
      return true;
    }

    // Wrap the producer's image as an RHI texture and copy it into the back slot. The import creates
    // only a view over the producer's storage; the image itself stays the producer's.
    backend::NativeTextureDescriptor descriptor;
    descriptor.kind = backend::NativeTextureKind::VulkanImage;
    descriptor.platformHandle = source;
    descriptor.width = mWidth;
    descriptor.height = mHeight;
    descriptor.format = mBackendFormat;
    backend::TextureHandle imported = backend::TextureHandle::invalid();
    if (!backend::isSuccess(mDevice->importNativeTexture(descriptor, &imported)) || !imported.valid()) {
      return false;
    }

    bool copied = false;
    backend::CommandBuffer* commands = nullptr;
    backend::CommandBufferDescriptor commandDescriptor;
    commandDescriptor.transient = true;
    if (backend::isSuccess(mDevice->createCommandBuffer(commandDescriptor, &commands)) && commands != nullptr) {
      if (backend::isSuccess(commands->begin())) {
        backend::TextureCopyRegion region;
        region.size = { mWidth, mHeight, 1 };
        if (backend::isSuccess(commands->copyTextureToTexture(imported, target.texture, region)) &&
            backend::isSuccess(commands->end())) {
          // A synchronous submission: the copy has to be complete before FrameTexture publishes the
          // slot, for exactly the reason the Apple sink waits for its Metal blit.
          copied = backend::isSuccess(mDevice->executeCommandBuffer(*commands));
        }
      }
      mDevice->destroyCommandBuffer(commands);
    }
    mDevice->destroyTexture(imported);
    return copied;
  }

  std::shared_ptr<coral::FrameSurface> surface(const uint32_t slot) override {
    if (slot >= mSlots.size() || mSlots[slot].image == nullptr) return nullptr;
    return std::make_shared<VulkanFrameSurface>(mSlots[slot].image);
  }

  [[nodiscard]] graphics::ExternalImage image(const uint32_t slot) override {
    if (slot >= mSlots.size() || !mSlots[slot].texture.valid()) return {};
    return mSlots[slot].sample;
  }

  void clear() override {
    // The ring textures and the images around them stay allocated; FrameTexture drops the front slot,
    // so the view stops sampling without touching the device.
  }

  void release(const bool destroyDeviceResources) override {
    // The destructor path passes false because a layer tree released during window teardown can
    // outlive the device pointer. The explicit release runs while the device is alive and frees the
    // ring immediately.
    if (destroyDeviceResources) destroySlots();
    mSlots.clear();
    mDevice = nullptr;
  }

private:
  struct Slot {
    backend::TextureHandle texture;
    void* image = nullptr;
    graphics::ExternalImage sample;
  };

  void destroySlots() {
    if (mDevice == nullptr) return;
    for (Slot& slot: mSlots) {
      if (slot.texture.valid()) mDevice->destroyTexture(slot.texture);
      slot.texture = backend::TextureHandle::invalid();
      slot.image = nullptr;
      slot.sample = {};
    }
    mSlots.clear();
  }

  backend::Device* mDevice = nullptr;
  std::vector<Slot> mSlots;
  uint32_t mWidth = 0;
  uint32_t mHeight = 0;
  graphics::ColorType mFormat = graphics::ColorType::kBGRA_8888;
  backend::PixelFormat mBackendFormat = backend::PixelFormat::B8G8R8A8_UNORM;
};

} // namespace anonymous

std::unique_ptr<FrameTextureSink> createPlatformFrameTextureSink(backend::Device* device) {
  if (device == nullptr) return nullptr;
  // The ring lives on the window's Vulkan device; a device that cannot name a Vulkan image cannot
  // carry the producer's frames. Linux OpenGL therefore reports null and the view keeps the direct
  // `setTexture()` path.
  if (!device->supportsNativeTextureImport(backend::NativeTextureKind::VulkanImage)) {
    return nullptr;
  }
  auto sink = std::make_unique<LinuxFrameTextureSink>(device);
  if (!sink->isValid()) return nullptr;
  return sink;
}

} // namespace coral::view::detail

#endif // defined(__linux__) && !defined(__ANDROID__)
