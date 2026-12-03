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

#include "WgcCapture.h"

#include <coral/graphics/Bitmap.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <inspectable.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Graphics.DirectX.h>

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace coral::ui::detail {

namespace {

using Microsoft::WRL::ComPtr;

bool createD3dDevice(ComPtr<ID3D11Device>& device, ComPtr<ID3D11DeviceContext>& context) {
  D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
    D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
  D3D_FEATURE_LEVEL selected{};
  UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
  return SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels,
    static_cast<UINT>(std::size(levels)), D3D11_SDK_VERSION, &device, &selected, &context));
}

bool createCaptureItem(const HWND hwnd,
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem& item) {
  auto interop = winrt::get_activation_factory<
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
  const HRESULT result = interop->CreateForWindow(hwnd,
    winrt::guid_of<winrt::Windows::Graphics::Capture::GraphicsCaptureItem>(),
    winrt::put_abi(item));
  return SUCCEEDED(result) && item != nullptr;
}

bool copyFrame(const winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame& frame,
    const ComPtr<ID3D11Device>& device, const ComPtr<ID3D11DeviceContext>& context,
    const int width, const int height, const int offsetX, const int offsetY,
    graphics::Bitmap* out) {
  const auto surface = frame.Surface();
  if (surface == nullptr) return false;
  auto access = surface.as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
  if (access == nullptr) return false;
  ComPtr<ID3D11Texture2D> texture;
  if (FAILED(access->GetInterface(IID_PPV_ARGS(&texture))) || texture == nullptr) return false;

  D3D11_TEXTURE2D_DESC description{};
  texture->GetDesc(&description);
  if (description.Width == 0 || description.Height == 0) return false;
  D3D11_TEXTURE2D_DESC stagingDescription = description;
  stagingDescription.Usage = D3D11_USAGE_STAGING;
  stagingDescription.BindFlags = 0;
  stagingDescription.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  stagingDescription.MiscFlags = 0;
  ComPtr<ID3D11Texture2D> staging;
  if (FAILED(device->CreateTexture2D(&stagingDescription, nullptr, &staging)) ||
      staging == nullptr) {
    return false;
  }
  context->CopyResource(staging.Get(), texture.Get());
  D3D11_MAPPED_SUBRESOURCE mapped{};
  if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;
  const int frameWidth = static_cast<int>(description.Width);
  const int frameHeight = static_cast<int>(description.Height);
  const int outputWidth = std::min(width, frameWidth);
  const int outputHeight = std::min(height, frameHeight);
  graphics::Bitmap bitmap = graphics::Bitmap::allocate(outputWidth, outputHeight);
  if (!bitmap.isEmpty()) {
    graphics::Pixmap pixels = bitmap.makePixmap();
    for (int y = 0; y < outputHeight; ++y) {
      const auto* source = static_cast<const uint8_t*>(mapped.pData) +
        static_cast<size_t>(offsetY + y) * mapped.RowPitch;
      for (int x = 0; x < outputWidth; ++x) {
        const size_t offset = static_cast<size_t>(offsetX + x) * 4;
        pixels.setPixelARGB32(x, y, 0xFF000000u |
          (static_cast<uint32_t>(source[offset + 2]) << 16) |
          (static_cast<uint32_t>(source[offset + 1]) << 8) |
          static_cast<uint32_t>(source[offset + 0]));
      }
    }
  }
  context->Unmap(staging.Get(), 0);
  if (bitmap.isEmpty()) return false;
  *out = std::move(bitmap);
  return true;
}

} // namespace

bool graphicsCaptureSupported() {
  try {
    return winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported();
  } catch (...) {
    return false;
  }
}

bool captureWindowWithGraphicsCapture(void* nativeWindow, graphics::Bitmap* out) {
  if (nativeWindow == nullptr || out == nullptr || !graphicsCaptureSupported()) return false;
  try {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    const auto hwnd = static_cast<HWND>(nativeWindow);
    winrt::Windows::Graphics::Capture::GraphicsCaptureItem item{ nullptr };
    if (!createCaptureItem(hwnd, item)) return false;

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    if (!createD3dDevice(device, context)) return false;
    ComPtr<IDXGIDevice> dxgiDevice;
    if (FAILED(device.As(&dxgiDevice)) || dxgiDevice == nullptr) return false;
    winrt::com_ptr<IInspectable> inspectable;
    if (FAILED(CreateDirect3D11DeviceFromDXGIDevice(dxgiDevice.Get(), inspectable.put())) ||
        inspectable == nullptr) {
      return false;
    }
    const auto directDevice = inspectable.as<
      winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice>();

    const auto size = item.Size();
    if (size.Width <= 0 || size.Height <= 0) return false;
    auto pool = winrt::Windows::Graphics::Capture::Direct3D11CaptureFramePool::CreateFreeThreaded(
      directDevice, winrt::Windows::Graphics::DirectX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
      1, size);
    auto session = pool.CreateCaptureSession(item);
    std::mutex mutex;
    std::condition_variable condition;
    winrt::Windows::Graphics::Capture::Direct3D11CaptureFrame frame{ nullptr };
    const auto token = pool.FrameArrived([&](auto const&, auto const&) {
      auto next = pool.TryGetNextFrame();
      if (next != nullptr) {
        std::lock_guard lock(mutex);
        frame = next;
      }
      condition.notify_one();
    });
    session.StartCapture();
    {
      std::unique_lock lock(mutex);
      condition.wait_for(lock, std::chrono::milliseconds(1000), [&] { return frame != nullptr; });
    }
    pool.FrameArrived(token);
    session.Close();
    pool.Close();
    if (frame == nullptr) return false;
    RECT client{};
    RECT window{};
    if (GetClientRect(hwnd, &client) == FALSE || GetWindowRect(hwnd, &window) == FALSE) return false;
    POINT origin{ 0, 0 };
    if (ClientToScreen(hwnd, &origin) == FALSE) return false;
    const int offsetX = std::max(0L, origin.x - window.left);
    const int offsetY = std::max(0L, origin.y - window.top);
    return copyFrame(frame, device, context, client.right - client.left, client.bottom - client.top,
      offsetX, offsetY, out);
  } catch (...) {
    return false;
  }
}

} // namespace coral::ui::detail
