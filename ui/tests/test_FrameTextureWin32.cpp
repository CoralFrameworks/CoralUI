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
#include <coral/view/TextureView.h>

#include <coral/ui/Renderer.h>
#include <coral/ui/Window.h>

#include <coral/graphics/Bitmap.h>

#include <gtest/gtest.h>

#if defined(_WIN32)

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace {

using Microsoft::WRL::ComPtr;

/**
 * A producer frame the Windows sink can capture: a Direct3D 11 texture created with the shared flags
 * the cross-device copy needs.
 */
class D3D11FrameSurface final : public coral::FrameSurface {
 public:
  explicit D3D11FrameSurface(ComPtr<ID3D11Texture2D> texture) : mTexture(std::move(texture)) {}

  [[nodiscard]] void* getInstance() const override { return mTexture.Get(); }
  [[nodiscard]] bool isValid() const override { return mTexture != nullptr; }
  [[nodiscard]] coral::FrameSurfaceKind kind() const override { return coral::FrameSurfaceKind::Direct3D11Texture; }
  void release() override { /* the wrapper owns the reference */ }

 private:
  ComPtr<ID3D11Texture2D> mTexture;
};

/** A private D3D11 producer device and one shared BGRA8 texture filled with @p color. */
struct D3D11Producer {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  ComPtr<ID3D11Texture2D> texture;
  ComPtr<ID3D11Query> query;
  uint32_t width = 0;
  uint32_t height = 0;

  bool create(const uint32_t widthPixels, const uint32_t heightPixels) {
    width = widthPixels;
    height = heightPixels;
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    const HRESULT created = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &device, &level, &context);
    if (FAILED(created) || device == nullptr || context == nullptr) return false;

    D3D11_TEXTURE2D_DESC description{};
    description.Width = width;
    description.Height = height;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    description.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
    if (FAILED(device->CreateTexture2D(&description, nullptr, &texture)) || texture == nullptr) {
      return false;
    }

    D3D11_QUERY_DESC queryDescription{};
    queryDescription.Query = D3D11_QUERY_EVENT;
    return SUCCEEDED(device->CreateQuery(&queryDescription, &query));
  }

  bool fill(const float red, const float green, const float blue, const float alpha) {
    if (texture == nullptr || context == nullptr) return false;
    const uint8_t r = static_cast<uint8_t>(red * 255.0f);
    const uint8_t g = static_cast<uint8_t>(green * 255.0f);
    const uint8_t b = static_cast<uint8_t>(blue * 255.0f);
    const uint8_t a = static_cast<uint8_t>(alpha * 255.0f);
    const uint32_t texel = (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(r) << 16) |
                           (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(b);
    std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, texel);
    D3D11_BOX box{ 0, 0, 0, width, height, 1 };

    // A shared keyed-mutex texture is published by releasing the mutex after the write; a consumer
    // on another device acquires it before reading.
    ComPtr<IDXGIKeyedMutex> mutex;
    const bool locked = SUCCEEDED(texture.As(&mutex)) && mutex != nullptr && SUCCEEDED(mutex->AcquireSync(0, 5000));
    context->UpdateSubresource(texture.Get(), 0, &box, pixels.data(), width * 4, 0);
    context->End(query.Get());
    context->Flush();
    for (uint32_t attempt = 0; attempt < 100000; ++attempt) {
      const HRESULT ready = context->GetData(query.Get(), nullptr, 0, 0);
      if (ready == S_OK) break;
      if (FAILED(ready)) return false;
      ::Sleep(0);
    }
    if (locked) mutex->ReleaseSync(0);
    return true;
  }
  coral::view::FrameTextureFrame frame() const {
    coral::view::FrameTextureFrame frame;
    auto surface = std::make_shared<D3D11FrameSurface>(texture);
    frame.surface = std::move(surface);
    frame.width = width;
    frame.height = height;
    frame.format = graphics::ColorType::kBGRA_8888;
    return frame;
  }
};

/** A window whose Vulkan device owns the FrameTexture, with a view covering it. */
struct WindowsStage {
  std::shared_ptr<coral::ui::Window> window;
  std::shared_ptr<coral::view::TextureView> view;
  std::shared_ptr<coral::view::FrameTexture> texture;

  static bool create(std::shared_ptr<coral::ui::Window>* outWindow) {
    coral::ui::Window::Options options;
    options.headless = true;
    options.width = 32;
    options.height = 32;
    options.frameLimit = 1;
    options.clearColor = graphics::Color::MakeRGBA8(0, 0, 0, 255);
    options.rendererApi = coral::ui::RendererApi::Vulkan;
    auto created = coral::ui::Window::create(options);
    if (created == nullptr) return false;
    *outWindow = std::move(created);
    return true;
  }

  bool create() {
    if (!create(&window)) return false;
    view = std::make_shared<coral::view::TextureView>();
    view->setBounds(coral::ui::Rect::MakeWH(32.0f, 32.0f));
    view->setPlaceholderColor(graphics::Color::MakeRGBA8(0, 0, 255, 255));
    window->setRoot(view);

    coral::view::FrameTextureDescription description;
    description.width = 32;
    description.height = 32;
    description.format = graphics::ColorType::kBGRA_8888;
    texture = view->createFrameTexture(description);
    return texture != nullptr;
  }
};

} // namespace

TEST(FrameTextureWin32, PublishesASharedD3D11TextureThroughTheRingAndTheViewDrawsIt) {
  WindowsStage stage;
  if (!stage.create()) GTEST_SKIP() << "the window backend cannot import a Direct3D 11 texture";

  D3D11Producer producer;
  if (!producer.create(32, 32)) GTEST_SKIP() << "no Direct3D 11 device is available";
  ASSERT_TRUE(producer.fill(1.0f, 0.0f, 0.0f, 1.0f)) << "the red producer frame must be complete";
  ASSERT_TRUE(stage.texture->publish(producer.frame())) << "the shared texture must be captured into the ring";
  EXPECT_EQ(stage.texture->frameSequence(), 1u);

  ASSERT_EQ(stage.window->run(), 1);

  graphics::Bitmap bitmap;
  ASSERT_TRUE(stage.window->snapshot(&bitmap));
  const graphics::Pixmap pixmap = bitmap.makePixmap();
  ASSERT_TRUE(pixmap.isValid());
  const uint32_t centre = pixmap.getPixelARGB32(16, 16);
  EXPECT_EQ((centre >> 16) & 0xFFu, 255u) << "the ring slot must hold the producer's red";
  EXPECT_EQ((centre >> 8) & 0xFFu, 0u);
  EXPECT_EQ(centre & 0xFFu, 0u);
}

TEST(FrameTextureWin32, TheViewSamplesTheLatestPublishedSlot) {
  WindowsStage stage;
  if (!stage.create()) GTEST_SKIP() << "the window backend cannot import a Direct3D 11 texture";

  D3D11Producer producer;
  if (!producer.create(32, 32)) GTEST_SKIP() << "no Direct3D 11 device is available";

  // Two publishes before the one window frame are exactly the race the ring exists for: the red
  // frame lands in slot 0, the green one in slot 1, and the atomic front must make the view sample
  // the green one.
  ASSERT_TRUE(producer.fill(1.0f, 0.0f, 0.0f, 1.0f));
  ASSERT_TRUE(stage.texture->publish(producer.frame()));
  ASSERT_TRUE(producer.fill(0.0f, 1.0f, 0.0f, 1.0f));
  ASSERT_TRUE(stage.texture->publish(producer.frame()));
  ASSERT_EQ(stage.window->run(), 1);

  graphics::Bitmap bitmap;
  ASSERT_TRUE(stage.window->snapshot(&bitmap));
  const uint32_t centre = bitmap.makePixmap().getPixelARGB32(16, 16);
  EXPECT_EQ((centre >> 16) & 0xFFu, 0u);
  EXPECT_EQ((centre >> 8) & 0xFFu, 255u) << "the view must sample the latest published slot";
}

TEST(FrameTextureWin32, TheRingExposesItsProducerSlots) {
  WindowsStage stage;
  if (!stage.create()) GTEST_SKIP() << "the window backend cannot import a Direct3D 11 texture";

  const std::vector<std::shared_ptr<coral::FrameSurface>> surfaces = stage.texture->producerSurfaces();
  ASSERT_EQ(surfaces.size(), 3u);
  for (const auto& surface: surfaces) {
    ASSERT_NE(surface, nullptr);
    EXPECT_EQ(surface->kind(), coral::FrameSurfaceKind::Direct3D11Texture);
    EXPECT_NE(surface->getInstance(), nullptr);
  }
}

#endif // defined(_WIN32)
