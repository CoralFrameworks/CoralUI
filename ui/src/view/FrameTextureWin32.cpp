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

#if defined(_WIN32)

#include <coral/backend/Device.h>
#include <coral/backend/Handles.h>

#include <d3d11.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstdint>
#include <iterator>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace coral::view::detail {
namespace {

using Microsoft::WRL::ComPtr;

/** Formats the sink can allocate a shared Direct3D 11 texture for. */
bool isSupportedFormat(const graphics::ColorType format) noexcept {
  return format == graphics::ColorType::kBGRA_8888 || format == graphics::ColorType::kRGBA_8888 ||
         format == graphics::ColorType::kRGBA_F16 || format == graphics::ColorType::kRGBA_F16Norm;
}

DXGI_FORMAT dxgiFormat(const graphics::ColorType format) noexcept {
  switch (format) {
    case graphics::ColorType::kRGBA_8888:
      return DXGI_FORMAT_R8G8B8A8_UNORM;
    case graphics::ColorType::kRGBA_F16:
    case graphics::ColorType::kRGBA_F16Norm:
      return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case graphics::ColorType::kBGRA_8888:
    default:
      return DXGI_FORMAT_B8G8R8A8_UNORM;
  }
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
 * A ring slot exposed to a producer that renders with Direct3D 11.
 *
 * The handle is the texture itself, so an output node can ask it for the creating device with
 * `ID3D11Texture2D::GetDevice` and record into it without a copy. The sink keeps the texture; this
 * wrapper only retains it for as long as the producer holds the surface.
 */
class D3D11FrameSurface final : public coral::FrameSurface {
public:
  explicit D3D11FrameSurface(ID3D11Texture2D* texture) : mTexture(texture) {
    if (mTexture != nullptr) mTexture->AddRef();
  }

  ~D3D11FrameSurface() override {
    if (mTexture != nullptr) mTexture->Release();
  }

  D3D11FrameSurface(const D3D11FrameSurface&) = delete;
  D3D11FrameSurface& operator=(const D3D11FrameSurface&) = delete;

  [[nodiscard]] void* getInstance() const override { return mTexture; }
  [[nodiscard]] bool isValid() const override { return mTexture != nullptr; }
  [[nodiscard]] FrameSurfaceKind kind() const override { return FrameSurfaceKind::Direct3D11Texture; }

  void release() override {
    /* shared ownership releases the wrapper */
  }

private:
  ID3D11Texture2D* mTexture = nullptr;
};

/**
 * The Windows sink: a ring of shared Direct3D 11 textures.
 *
 * This is the Direct3D counterpart of the Apple IOSurface ring. Every slot is a
 * `D3D11_USAGE_DEFAULT` texture created with `D3D11_RESOURCE_MISC_SHARED_NTHANDLE`, which is the one
 * Direct3D resource a Vulkan window device can import (`NativeTextureKind::Direct3D11Texture`).
 * `capture` copies the producer's texture into the back slot with a private D3D11 device and waits
 * for the copy to complete, exactly as the Apple sink waits for its Metal blit. The import into the
 * window device stays lazy and happens on the view thread.
 *
 * The sink therefore needs a window device that can import a Direct3D 11 texture, which is the Vulkan
 * backend on Windows. The OpenGL backend has no equivalent import and reports `Unsupported`; the
 * factory then returns null and `TextureView` keeps the direct `setTexture()` path, as it does for an
 * OpenGL macOS window and an IOSurface.
 */
class WindowsFrameTextureSink final : public FrameTextureSink {
public:
  explicit WindowsFrameTextureSink(backend::Device* device) : mDevice(device) { createDevice(); }

  ~WindowsFrameTextureSink() override { release(false); }

  WindowsFrameTextureSink(const WindowsFrameTextureSink&) = delete;
  WindowsFrameTextureSink& operator=(const WindowsFrameTextureSink&) = delete;

  [[nodiscard]] bool isValid() const noexcept {
    return mDevice != nullptr && mD3DDevice != nullptr && mContext != nullptr;
  }

  bool configure(const FrameTextureDescription& description) override {
    if (!isValid() || !description.isValid() || !isSupportedFormat(description.format)) {
      return false;
    }
    // configure() can run on the producer thread when publish() notices a size change. The D3D11
    // side is that thread's own device, but the RHI import is not: dropping the imported views
    // without destroying them leaves them to the device pool (as the Apple sink does) instead of
    // touching the window device from a non-owner thread. release(true) is where they are reclaimed.
    releaseSlots(false);
    mWidth = description.width;
    mHeight = description.height;
    // The two half-float spellings share one DXGI format; keep the stored format in the spelling the
    // created texture actually has so capture() can compare them directly.
    mFormat = description.format == graphics::ColorType::kRGBA_F16Norm
                ? graphics::ColorType::kRGBA_F16
                : description.format;
    mBackendFormat = backendFormat(description.format);
    mDxgiFormat = dxgiFormat(description.format);

    const uint32_t count = static_cast<uint32_t>(description.buffers);
    mSlots.clear();
    mSlots.reserve(count);
    for (uint32_t index = 0; index < count; ++index) {
      Slot slot;
      if (!createSlot(slot)) {
        releaseSlot(slot, false);
        releaseSlots(false);
        return false;
      }
      mSlots.push_back(std::move(slot));
    }
    return true;
  }

  bool capture(const uint32_t slot, const FrameTextureFrame& frame) override {
    if (slot >= mSlots.size() || !frame.isValid()) return false;
    if (frame.width != mWidth || frame.height != mHeight || frame.format != mFormat) return false;

    // A Direct3D 11 surface names an `ID3D11Texture2D*`. An implementation that predates `kind()`
    // leaves it Unknown; on this platform the only useful reading of that is the same handle.
    const coral::FrameSurfaceKind kind = frame.surface->kind();
    if (kind != coral::FrameSurfaceKind::Direct3D11Texture && kind != coral::FrameSurfaceKind::Unknown) {
      return false;
    }
    auto* source = static_cast<ID3D11Texture2D*>(frame.surface->getInstance());
    if (source == nullptr) return false;
    // Direct3D's CopyResource requires identical descriptions, and a mismatch would otherwise be a
    // silent no-op or a debug-layer error rather than a refused frame.
    D3D11_TEXTURE2D_DESC sourceDescription{};
    source->GetDesc(&sourceDescription);
    if (sourceDescription.Width != mWidth || sourceDescription.Height != mHeight ||
        sourceDescription.Format != mDxgiFormat || sourceDescription.SampleDesc.Count != 1 ||
        sourceDescription.ArraySize != 1) {
      return false;
    }

    Slot& target = mSlots[slot];
    if (source == target.texture.Get()) {
      // A producer that rendered into the ring slot itself (the zero-copy path) needs no copy.
      return true;
    }

    // A texture on another device can only be read through a shared handle: the producer must have
    // created it with the shared flags. The RHI import does the same for the view side.
    ComPtr<ID3D11Device> sourceDevice;
    source->GetDevice(&sourceDevice);
    ID3D11Texture2D* copySource = source;
    ComPtr<ID3D11Texture2D> opened;
    if (sourceDevice.Get() != mD3DDevice.Get()) {
      ComPtr<ID3D11Device1> device1;
      if (FAILED(mD3DDevice.As(&device1)) || device1 == nullptr) return false;
      ComPtr<IDXGIResource1> resource;
      if (FAILED(source->QueryInterface(IID_PPV_ARGS(&resource))) || resource == nullptr) return false;
      HANDLE shared = nullptr;
      if (FAILED(resource->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &shared)) || shared == nullptr) {
        return false;
      }
      const HRESULT open = device1->OpenSharedResource1(shared, IID_PPV_ARGS(&opened));
      CloseHandle(shared);
      if (FAILED(open) || opened == nullptr) return false;
      copySource = opened.Get();
    }

    // A shared NT-handle texture carries a keyed mutex, and both sides of the copy have one: the
    // producer's texture publishes a frame by releasing key 0, and the slot is handed to the view the
    // same way. Acquire before touching either; release after the copy has actually completed, so a
    // consumer that does respect the mutex never observes a half-copied slot.
    ComPtr<IDXGIKeyedMutex> sourceMutex;
    ComPtr<IDXGIKeyedMutex> targetMutex;
    const bool sourceKeyed =
      SUCCEEDED(copySource->QueryInterface(IID_PPV_ARGS(&sourceMutex))) && sourceMutex != nullptr;
    const bool targetKeyed = SUCCEEDED(target.texture.As(&targetMutex)) && targetMutex != nullptr;
    if (sourceKeyed && FAILED(sourceMutex->AcquireSync(0, 5000))) return false;
    if (targetKeyed && FAILED(targetMutex->AcquireSync(0, 5000))) {
      if (sourceKeyed) sourceMutex->ReleaseSync(0);
      return false;
    }

    mContext->CopyResource(target.texture.Get(), copySource);
    // The compositor samples the slot through another API; the copy has to be complete before the
    // frame is published, or Vulkan can read the texture while Direct3D is still writing it.
    const bool complete = waitForGpu();
    if (targetKeyed) targetMutex->ReleaseSync(0);
    if (sourceKeyed) sourceMutex->ReleaseSync(0);
    return complete;
  }

  std::shared_ptr<coral::FrameSurface> surface(const uint32_t slot) override {
    const std::lock_guard lock(mImageMutex);
    if (slot >= mSlots.size() || mSlots[slot].texture == nullptr) return nullptr;
    return std::make_shared<D3D11FrameSurface>(mSlots[slot].texture.Get());
  }

  [[nodiscard]] graphics::ExternalImage image(const uint32_t slot) override {
    const std::lock_guard lock(mImageMutex);
    if (slot >= mSlots.size()) return {};
    Slot& target = mSlots[slot];
    if (target.texture == nullptr) return {};
    if (!target.imported.valid()) {
      backend::NativeTextureDescriptor descriptor;
      descriptor.kind = backend::NativeTextureKind::Direct3D11Texture;
      descriptor.platformHandle = target.shared;
      descriptor.width = mWidth;
      descriptor.height = mHeight;
      descriptor.format = mBackendFormat;
      if (mDevice == nullptr) return {};
      backend::TextureHandle imported = backend::TextureHandle::invalid();
      if (!backend::isSuccess(mDevice->importNativeTexture(descriptor, &imported)) || !imported.valid()) {
        target.imported = backend::TextureHandle::invalid();
        return {};
      }
      target.imported = imported;
      target.image.texture = imported;
      target.image.width = mWidth;
      target.image.height = mHeight;
      target.image.format = mBackendFormat;
      target.image.premultiplied = false;
      // A Direct3D texture stores row 0 at the top, which is the canvas' top-left convention.
      target.image.bottomUp = false;
    }
    return target.image;
  }

  void clear() override {
    // The ring slots keep their imported views: the texture storage is still valid and a later publish
    // only replaces its contents. FrameTexture drops the front slot itself.
  }

  void release(const bool destroyDeviceResources) override {
    const std::lock_guard lock(mImageMutex);
    releaseSlots(destroyDeviceResources);
    mQuery.Reset();
    mContext.Reset();
    mD3DDevice.Reset();
    mDevice = nullptr;
  }

private:
  struct Slot {
    ComPtr<ID3D11Texture2D> texture;
    HANDLE shared = nullptr;
    backend::TextureHandle imported;
    graphics::ExternalImage image;
  };

  void createDevice() {
    if (mDevice == nullptr) return;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
    D3D_FEATURE_LEVEL granted = D3D_FEATURE_LEVEL_11_0;
    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    HRESULT created = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels,
      static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION, &mD3DDevice, &granted, &mContext);
    if (FAILED(created) || mD3DDevice == nullptr || mContext == nullptr) {
      // A machine whose display adapter exposes no usable D3D11 device still has WARP; the ring is a
      // copy target and a sampling source, so software rasterisation is a correct, slower answer.
      mD3DDevice.Reset();
      mContext.Reset();
      created = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels,
        static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION, &mD3DDevice, &granted, &mContext);
    }
    if (FAILED(created) || mD3DDevice == nullptr || mContext == nullptr) {
      mD3DDevice.Reset();
      mContext.Reset();
    }
  }

  bool createSlot(Slot& slot) {
    D3D11_TEXTURE2D_DESC description{};
    description.Width = mWidth;
    description.Height = mHeight;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = mDxgiFormat;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    // The NT handle is what the RHI imports; the keyed mutex is the publish token capture() acquires
    // on both the producer's texture and the slot, and releases once the copy has completed.
    description.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;

    if (FAILED(mD3DDevice->CreateTexture2D(&description, nullptr, &slot.texture)) || slot.texture == nullptr) {
      return false;
    }
    ComPtr<IDXGIResource1> resource;
    if (FAILED(slot.texture.As(&resource)) || resource == nullptr) return false;
    if (FAILED(resource->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, &slot.shared)) || slot.shared == nullptr) {
      return false;
    }
    return true;
  }

  bool waitForGpu() {
    if (mContext == nullptr) return false;
    if (mQuery == nullptr) {
      D3D11_QUERY_DESC description{};
      description.Query = D3D11_QUERY_EVENT;
      if (FAILED(mD3DDevice->CreateQuery(&description, &mQuery)) || mQuery == nullptr) return false;
    }
    mContext->End(mQuery.Get());
    mContext->Flush();
    // The copy must be complete before the slot is published. A bounded spin keeps a driver that
    // never signals (a removed device) from hanging the producer thread forever.
    for (uint32_t attempt = 0; attempt < 100000; ++attempt) {
      const HRESULT ready = mContext->GetData(mQuery.Get(), nullptr, 0, 0);
      if (ready == S_OK) return true;
      if (FAILED(ready)) return false;
      std::this_thread::yield();
    }
    return false;
  }

  void releaseSlot(Slot& slot, const bool destroyDeviceResources) {
    // The imported texture belongs to the RHI device: destroying it here is only safe when the
    // caller still owns the device (`release(true)`). The destructor path and a reconfigure pass
    // false because a layer tree released during window teardown can outlive the device pointer.
    if (destroyDeviceResources && slot.imported.valid() && mDevice != nullptr) {
      mDevice->destroyTexture(slot.imported);
    }
    slot.imported = backend::TextureHandle::invalid();
    slot.image = {};
    if (slot.shared != nullptr) {
      CloseHandle(slot.shared);
      slot.shared = nullptr;
    }
    slot.texture.Reset();
  }

  void releaseSlots(const bool destroyDeviceResources) {
    for (Slot& slot: mSlots) releaseSlot(slot, destroyDeviceResources);
    mSlots.clear();
  }

  backend::Device* mDevice = nullptr;
  ComPtr<ID3D11Device> mD3DDevice;
  ComPtr<ID3D11DeviceContext> mContext;
  ComPtr<ID3D11Query> mQuery;
  /** Serialises the lazy imports; capture runs on the producer thread and never touches it. */
  std::mutex mImageMutex;
  std::vector<Slot> mSlots;
  uint32_t mWidth = 0;
  uint32_t mHeight = 0;
  graphics::ColorType mFormat = graphics::ColorType::kBGRA_8888;
  backend::PixelFormat mBackendFormat = backend::PixelFormat::B8G8R8A8_UNORM;
  DXGI_FORMAT mDxgiFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
};

} // namespace anonymous

std::unique_ptr<FrameTextureSink> createPlatformFrameTextureSink(backend::Device* device) {
  if (device == nullptr) return nullptr;
  // The ring is sampled through the window's RHI device. Every slot is a Direct3D 11 shared texture,
  // so a backend with no import for one (OpenGL on Windows) cannot carry the frames.
  if (!device->supportsNativeTextureImport(backend::NativeTextureKind::Direct3D11Texture)) {
    return nullptr;
  }
  auto sink = std::make_unique<WindowsFrameTextureSink>(device);
  if (!sink->isValid()) return nullptr;
  return sink;
}

} // namespace coral::view::detail

#endif // defined(_WIN32)
