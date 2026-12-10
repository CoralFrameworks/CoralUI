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

#include <coral/backend/Device.h>
#include <coral/backend/Handles.h>

#import <Metal/Metal.h>

#include <CoreFoundation/CoreFoundation.h>
#include <IOSurface/IOSurface.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace coral::view::detail {
namespace {

constexpr uint32_t fourCC(const char a, const char b, const char c, const char d) noexcept {
  return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(b) << 16) |
         (static_cast<uint32_t>(c) << 8) | static_cast<uint32_t>(d);
}

bool isSupportedFormat(const graphics::ColorType format) noexcept {
  return format == graphics::ColorType::kBGRA_8888 || format == graphics::ColorType::kRGBA_8888 ||
         format == graphics::ColorType::kRGBA_F16 || format == graphics::ColorType::kRGBA_F16Norm;
}

uint32_t bytesPerElement(const graphics::ColorType format) noexcept {
  return format == graphics::ColorType::kRGBA_F16 || format == graphics::ColorType::kRGBA_F16Norm
                 ? 8u
                 : 4u;
}

uint32_t surfacePixelFormat(const graphics::ColorType format) noexcept {
  switch (format) {
    case graphics::ColorType::kRGBA_8888: return fourCC('R', 'G', 'B', 'A');
    case graphics::ColorType::kRGBA_F16:
    case graphics::ColorType::kRGBA_F16Norm: return fourCC('R', 'G', 'h', 'A');
    case graphics::ColorType::kBGRA_8888:
    default: return fourCC('B', 'G', 'R', 'A');
  }
}

backend::PixelFormat backendFormat(const graphics::ColorType format) noexcept {
  switch (format) {
    case graphics::ColorType::kRGBA_8888: return backend::PixelFormat::R8G8B8A8_UNORM;
    case graphics::ColorType::kRGBA_F16:
    case graphics::ColorType::kRGBA_F16Norm: return backend::PixelFormat::R16G16B16A16_SFLOAT;
    case graphics::ColorType::kBGRA_8888:
    default: return backend::PixelFormat::B8G8R8A8_UNORM;
  }
}

graphics::ColorType formatOf(const IOSurfaceRef surface) noexcept {
  if (surface == nullptr) return graphics::ColorType::kUnknown;
  switch (static_cast<uint32_t>(IOSurfaceGetPixelFormat(surface))) {
    case fourCC('R', 'G', 'B', 'A'): return graphics::ColorType::kRGBA_8888;
    case fourCC('R', 'G', 'h', 'A'):
    case fourCC('R', 'G', 'f', 'A'): return graphics::ColorType::kRGBA_F16;
    case fourCC('B', 'G', 'R', 'A'): return graphics::ColorType::kBGRA_8888;
    default: return graphics::ColorType::kUnknown;
  }
}

MTLPixelFormat metalFormat(const graphics::ColorType format) noexcept {
  switch (format) {
    case graphics::ColorType::kRGBA_8888: return MTLPixelFormatRGBA8Unorm;
    case graphics::ColorType::kRGBA_F16:
    case graphics::ColorType::kRGBA_F16Norm: return MTLPixelFormatRGBA16Float;
    case graphics::ColorType::kBGRA_8888:
    default: return MTLPixelFormatBGRA8Unorm;
  }
}

bool setInt(CFMutableDictionaryRef dictionary, CFStringRef key, const int32_t value) {
  const CFNumberRef number = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &value);
  if (number == nullptr) return false;
  CFDictionarySetValue(dictionary, key, number);
  CFRelease(number);
  return true;
}

IOSurfaceRef createSurface(const uint32_t width, const uint32_t height,
        const graphics::ColorType format) {
  const uint32_t bytes = bytesPerElement(format);
  const uint64_t rowBytes = static_cast<uint64_t>(width) * bytes;
  const uint64_t allocSize = rowBytes * height;
  // The properties carry 32-bit numbers; refuse a surface that would overflow.
  if (rowBytes > 0x7FFFFFFFull || allocSize > 0x7FFFFFFFull) return nullptr;

  CFMutableDictionaryRef properties = CFDictionaryCreateMutable(
          kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  if (properties == nullptr) return nullptr;
  const bool ok =
          setInt(properties, kIOSurfaceWidth, static_cast<int32_t>(width)) &&
          setInt(properties, kIOSurfaceHeight, static_cast<int32_t>(height)) &&
          setInt(properties, kIOSurfaceBytesPerElement, static_cast<int32_t>(bytes)) &&
          setInt(properties, kIOSurfaceBytesPerRow, static_cast<int32_t>(rowBytes)) &&
          setInt(properties, kIOSurfacePixelFormat,
                  static_cast<int32_t>(surfacePixelFormat(format))) &&
          setInt(properties, kIOSurfaceAllocSize, static_cast<int32_t>(allocSize));
  IOSurfaceRef surface = ok ? IOSurfaceCreate(properties) : nullptr;
  CFRelease(properties);
  return surface;
}

/**
 * The Apple sink: one IOSurface per ring slot and one private Metal queue for the copy.
 *
 * The producer's surface is rendered into by the effect graph on its own thread; the blit here
 * waits for that copy to finish before `FrameTexture` publishes the slot, which is what keeps the
 * compositor from sampling the producer's surface while the graph starts the next frame. The
 * import into the window device is lazy and happens on the view thread, because the RHI device's
 * resource creation must stay on the thread that owns the device.
 */
/** A borrowed IOSurface slot exposed to an effect output node. */
class IOSurfaceFrameSurface final : public coral::FrameSurface {
 public:
  explicit IOSurfaceFrameSurface(IOSurfaceRef surface) : mSurface(surface) {
    if (mSurface != nullptr) CFRetain(mSurface);
  }
  ~IOSurfaceFrameSurface() override {
    if (mSurface != nullptr) CFRelease(mSurface);
  }

  [[nodiscard]] void* getInstance() const override { return mSurface; }
  [[nodiscard]] bool isValid() const override { return mSurface != nullptr; }
  [[nodiscard]] FrameSurfaceKind kind() const override { return FrameSurfaceKind::IOSurface; }
  void release() override { /* shared ownership releases the wrapper */ }

 private:
  IOSurfaceRef mSurface = nullptr;
};

class DarwinFrameTextureSink final : public FrameTextureSink {
 public:
  explicit DarwinFrameTextureSink(backend::Device* device) : mDevice(device) {
    mMetalDevice = MTLCreateSystemDefaultDevice();
    if (mMetalDevice != nil) mQueue = [mMetalDevice newCommandQueue];
  }

  ~DarwinFrameTextureSink() override { release(false); }

  DarwinFrameTextureSink(const DarwinFrameTextureSink&) = delete;
  DarwinFrameTextureSink& operator=(const DarwinFrameTextureSink&) = delete;

  [[nodiscard]] bool isValid() const noexcept { return mMetalDevice != nil && mQueue != nil; }

  bool configure(const FrameTextureDescription& description) override {
    if (!isValid() || !description.isValid() || !isSupportedFormat(description.format)) {
      return false;
    }
    // A resize retires the old ring's imported textures. They cannot be destroyed here: configure can
    // run on the producer thread (publish auto-resize), while import/destroy are the view thread's.
    // Hand them to `image()`, which drains them under the same lock it imports with -- otherwise every
    // resolution change leaked three imported surfaces until the window closed.
    const std::lock_guard lock(mImageMutex);
    handOffImportsLocked();
    releaseSlots();
    mWidth = description.width;
    mHeight = description.height;
    // The IOSurface layout is the same for the two half-float spellings; store the one the format
    // probe returns so capture() can compare them directly.
    mFormat = description.format == graphics::ColorType::kRGBA_F16Norm
                      ? graphics::ColorType::kRGBA_F16
                      : description.format;
    mBackendFormat = backendFormat(description.format);
    const uint32_t count = static_cast<uint32_t>(description.buffers);
    mSlots.clear();
    mSlots.reserve(count);
    for (uint32_t index = 0; index < count; ++index) {
      Slot slot;
      slot.surface = createSurface(mWidth, mHeight, mFormat);
      if (slot.surface == nullptr) {
        releaseSlots();
        return false;
      }
      mSlots.push_back(slot);
    }
    return true;
  }

  bool capture(const uint32_t slot, const FrameTextureFrame& frame) override {
    if (slot >= mSlots.size() || !frame.isValid()) return false;
    if (frame.width != mWidth || frame.height != mHeight || frame.format != mFormat) return false;
    // The Apple sink copies IOSurfaces. `Unknown` is accepted for a surface implementation that
    // predates `kind()` (or a test double); every other kind is a different platform object and must
    // not be probed as an IOSurface.
    const coral::FrameSurfaceKind kind = frame.surface->kind();
    if (kind != coral::FrameSurfaceKind::IOSurface && kind != coral::FrameSurfaceKind::Unknown) {
      return false;
    }
    auto* sourceSurface = static_cast<IOSurfaceRef>(frame.surface->getInstance());
    if (sourceSurface == nullptr) return false;
    // The producer and the ring must agree on the layout; a mismatch would make the blit sample the
    // surface with the wrong pixel format rather than fail loudly.
    if (formatOf(sourceSurface) != mFormat) return false;
    // A producer that already rendered into the slot's own surface (an effect graph handed the
    // ring slot) needs no copy; the published slot already holds the frame.
    if (sourceSurface == mSlots[slot].surface) return true;

    @autoreleasepool {
      MTLTextureDescriptor* descriptor = [MTLTextureDescriptor
              texture2DDescriptorWithPixelFormat:metalFormat(mFormat)
                                           width:mWidth
                                          height:mHeight
                                       mipmapped:NO];
      descriptor.usage = MTLTextureUsageShaderRead;
      id<MTLTexture> source = [mMetalDevice newTextureWithDescriptor:descriptor
                                                          iosurface:sourceSurface
                                                              plane:0];
      id<MTLTexture> destination = [mMetalDevice newTextureWithDescriptor:descriptor
                                                               iosurface:mSlots[slot].surface
                                                                   plane:0];
      if (source == nil || destination == nil) return false;

      id<MTLCommandBuffer> commandBuffer = [mQueue commandBuffer];
      if (commandBuffer == nil) return false;
      id<MTLBlitCommandEncoder> blit = [commandBuffer blitCommandEncoder];
      if (blit == nil) return false;
      [blit copyFromTexture:source
                sourceSlice:0
                sourceLevel:0
               sourceOrigin:MTLOriginMake(0, 0, 0)
                 sourceSize:MTLSizeMake(mWidth, mHeight, 1)
                  toTexture:destination
           destinationSlice:0
           destinationLevel:0
          destinationOrigin:MTLOriginMake(0, 0, 0)];
      [blit endEncoding];
      [commandBuffer commit];
      [commandBuffer waitUntilCompleted];
      return commandBuffer.status != MTLCommandBufferStatusError;
    }
  }

  std::shared_ptr<coral::FrameSurface> surface(const uint32_t slot) override {
    const std::lock_guard lock(mImageMutex);
    if (slot >= mSlots.size() || mSlots[slot].surface == nullptr) return nullptr;
    return std::make_shared<IOSurfaceFrameSurface>(mSlots[slot].surface);
  }

  [[nodiscard]] graphics::ExternalImage image(const uint32_t slot) override {
    const std::lock_guard lock(mImageMutex);
    drainRetiredLocked();
    if (slot >= mSlots.size()) return {};
    Slot& target = mSlots[slot];
    if (target.surface == nullptr) return {};
    if (!target.imported.valid()) {
      backend::NativeTextureDescriptor descriptor;
      descriptor.kind = backend::NativeTextureKind::IOSurface;
      descriptor.platformHandle = target.surface;
      descriptor.width = mWidth;
      descriptor.height = mHeight;
      descriptor.format = mBackendFormat;
      descriptor.plane = 0;
      if (mDevice == nullptr ||
          !backend::isSuccess(mDevice->importNativeTexture(descriptor, &target.imported)) ||
          !target.imported.valid()) {
        target.imported = backend::TextureHandle::invalid();
        return {};
      }
      target.image.texture = target.imported;
      target.image.width = mWidth;
      target.image.height = mHeight;
      target.image.format = mBackendFormat;
      target.image.premultiplied = false;
      target.image.bottomUp = false;
    }
    return target.image;
  }

  void clear() override {
    // The ring slots keep their imported views: the surface storage is still valid, and a later
    // publish into the same slot only replaces its contents. FrameTexture itself drops the front
    // slot, so the view stops sampling without a re-import here.
  }

  void release(const bool destroyDeviceResources) override {
    const std::lock_guard lock(mImageMutex);
    if (destroyDeviceResources && mDevice != nullptr) {
      for (Slot& slot: mSlots) {
        if (slot.imported.valid()) mDevice->destroyTexture(slot.imported);
        slot.imported = backend::TextureHandle::invalid();
        slot.image = {};
      }
      drainRetiredLocked();
    } else {
      // The device may already be gone; its imports go with it.
      mRetired.clear();
    }
    releaseSlots();
    mQueue = nil;
    mMetalDevice = nil;
    mDevice = nullptr;
  }

 private:
  struct Slot {
    IOSurfaceRef surface = nullptr;
    backend::TextureHandle imported;
    graphics::ExternalImage image;
  };

  /** Moves the current slots' imported handles into the retired list; caller holds mImageMutex. */
  void handOffImportsLocked() {
    for (Slot& slot: mSlots) {
      if (slot.imported.valid()) mRetired.push_back(slot.imported);
    }
  }

  /** Destroys retired imports; caller holds mImageMutex and runs on the view thread. */
  void drainRetiredLocked() {
    if (mDevice != nullptr) {
      for (backend::TextureHandle& handle: mRetired) {
        if (handle.valid()) mDevice->destroyTexture(handle);
      }
    }
    mRetired.clear();
  }

  void releaseSlots() {
    for (Slot& slot: mSlots) {
      // The imported texture belongs to the RHI device: the device owns every resource created
      // through it and reclaims it when the device goes away. Destroying it individually here would
      // dereference the device during window teardown, when the layer tree (and this sink, through
      // the view) is released after the platform has already been torn down.
      slot.imported = backend::TextureHandle::invalid();
      slot.image = {};
      if (slot.surface != nullptr) {
        CFRelease(slot.surface);
        slot.surface = nullptr;
      }
    }
    mSlots.clear();
  }

  backend::Device* mDevice = nullptr;
  id<MTLDevice> mMetalDevice = nil;
  id<MTLCommandQueue> mQueue = nil;
  /** Serialises lazy imports; capture runs on another thread but a different slot, so it is
   *  deliberately outside this lock. */
  std::mutex mImageMutex;
  std::vector<Slot> mSlots;
  /** Imported textures retired by a reconfigure; drained by `image()` on the view thread. */
  std::vector<backend::TextureHandle> mRetired;
  uint32_t mWidth = 0;
  uint32_t mHeight = 0;
  graphics::ColorType mFormat = graphics::ColorType::kBGRA_8888;
  backend::PixelFormat mBackendFormat = backend::PixelFormat::B8G8R8A8_UNORM;
};

} // namespace anonymous

std::unique_ptr<FrameTextureSink> createPlatformFrameTextureSink(backend::Device* device) {
  if (device == nullptr) return nullptr;
  // The ring is sampled through the window's RHI device; an OpenGL macOS window cannot bind an
  // IOSurface as a GL_TEXTURE_2D, so there is no useful sink there.
  if (!device->supportsNativeTextureImport(backend::NativeTextureKind::IOSurface)) {
    return nullptr;
  }
  auto sink = std::make_unique<DarwinFrameTextureSink>(device);
  if (!sink->isValid()) return nullptr;
  return sink;
}

} // namespace coral::view::detail
