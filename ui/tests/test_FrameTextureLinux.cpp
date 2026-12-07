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
#include <coral/ui/WindowBackend.h>

#include <coral/backend/Device.h>
#include <coral/gpu/Surface.h>
#include <coral/graphics/Bitmap.h>
#include <coral/graphics/Canvas.h>
#include <coral/graphics/Paint.h>

#include <gtest/gtest.h>

#if defined(__linux__) && !defined(__ANDROID__)

#include <cstdint>
#include <memory>
#include <vector>

namespace {

/**
 * A producer frame the Linux sink can capture: a `VkImage` that belongs to the window's own device.
 * This is exactly what `graphics::gpu::Surface` hands a consumer through
 * `device()->getNativeTexture(surface.target())`.
 */
class VulkanFrameSurface final : public coral::FrameSurface {
 public:
  explicit VulkanFrameSurface(void* image) : mImage(image) {}

  [[nodiscard]] void* getInstance() const override { return mImage; }
  [[nodiscard]] bool isValid() const override { return mImage != nullptr; }
  [[nodiscard]] coral::FrameSurfaceKind kind() const override { return coral::FrameSurfaceKind::VulkanImage; }
  void release() override { /* the producer surface owns the image */ }

 private:
  void* mImage = nullptr;
};

/** One offscreen producer surface rendered on the window's device and filled with a solid colour. */
struct VulkanProducer {
  std::unique_ptr<graphics::gpu::Surface> surface;
  backend::Device* device = nullptr;
  uint32_t width = 0;
  uint32_t height = 0;

  bool create(coral::ui::Window& window, const uint32_t widthPixels, const uint32_t heightPixels) {
    device = coral::ui::detail::deviceOf(window);
    if (device == nullptr) return false;
    width = widthPixels;
    height = heightPixels;
    graphics::gpu::SurfaceConfiguration configuration;
    configuration.width = width;
    configuration.height = height;
    configuration.device = device;
    configuration.label = "frametexture-linux-producer";
    surface = graphics::gpu::Surface::make(configuration);
    return surface != nullptr;
  }

  bool fill(const graphics::Color color) {
    if (surface == nullptr) return false;
    graphics::Canvas* canvas = surface->beginFrame();
    if (canvas == nullptr) return false;
    canvas->clear(color);
    return surface->submit() && surface->waitIdle();
  }

  coral::view::FrameTextureFrame frame() const {
    coral::view::FrameTextureFrame frame;
    const backend::TextureHandle target = surface != nullptr ? surface->target() : backend::TextureHandle::invalid();
    const backend::NativeTexture native = target.valid() ? device->getNativeTexture(target) : backend::NativeTexture{};
    frame.surface = std::make_shared<VulkanFrameSurface>(native.object);
    frame.width = width;
    frame.height = height;
    frame.format = graphics::ColorType::kRGBA_8888;
    return frame;
  }
};

/** A window whose Vulkan device owns the FrameTexture, with a view covering it. */
struct LinuxStage {
  std::shared_ptr<coral::ui::Window> window;
  std::shared_ptr<coral::view::TextureView> view;
  std::shared_ptr<coral::view::FrameTexture> texture;

  bool create() {
    coral::ui::Window::Options options;
    options.width = 32;
    options.height = 32;
    options.frameLimit = 1;
    options.clearColor = graphics::Color::MakeRGBA8(0, 0, 0, 255);
    options.rendererApi = coral::ui::RendererApi::Vulkan;
    // Under a desktop (WSLg included) drive a real window; a session without one still gets the
    // same sink and the same draw path through the headless surface.
    window = coral::ui::Window::create(options);
    if (window == nullptr) {
      options.headless = true;
      window = coral::ui::Window::create(options);
    }
    if (window == nullptr) return false;

    view = std::make_shared<coral::view::TextureView>();
    view->setBounds(coral::ui::Rect::MakeWH(32.0f, 32.0f));
    view->setPlaceholderColor(graphics::Color::MakeRGBA8(0, 0, 255, 255));
    window->setRoot(view);

    coral::view::FrameTextureDescription description;
    description.width = 32;
    description.height = 32;
    description.format = graphics::ColorType::kRGBA_8888;
    texture = view->createFrameTexture(description);
    return texture != nullptr;
  }
};

} // namespace

TEST(FrameTextureLinux, PublishesAVulkanImageThroughTheRingAndTheViewDrawsIt) {
  LinuxStage stage;
  if (!stage.create()) GTEST_SKIP() << "the Linux window backend has no Vulkan frame sink";

  VulkanProducer producer;
  if (!producer.create(*stage.window, 32, 32)) {
    GTEST_SKIP() << "a second surface could not be created on the window device";
  }
  ASSERT_TRUE(producer.fill(graphics::Color::MakeRGBA8(255, 0, 0, 255))) << "the red producer frame must be complete";
  ASSERT_TRUE(stage.texture->publish(producer.frame())) << "the producer's VkImage must be captured into the ring";
  EXPECT_EQ(stage.texture->frameSequence(), 1u);

  ASSERT_TRUE(stage.window->renderFrame()) << stage.window->diagnostics();

  graphics::Bitmap bitmap;
  ASSERT_TRUE(stage.window->snapshot(&bitmap));
  const graphics::Pixmap pixmap = bitmap.makePixmap();
  ASSERT_TRUE(pixmap.isValid());
  const uint32_t centre = pixmap.getPixelARGB32(16, 16);
  EXPECT_EQ((centre >> 16) & 0xFFu, 255u) << "the ring slot must hold the producer's red";
  EXPECT_EQ((centre >> 8) & 0xFFu, 0u);
  EXPECT_EQ(centre & 0xFFu, 0u);
}

TEST(FrameTextureLinux, TheViewSamplesTheLatestPublishedSlot) {
  LinuxStage stage;
  if (!stage.create()) GTEST_SKIP() << "the Linux window backend has no Vulkan frame sink";

  VulkanProducer red;
  VulkanProducer green;
  if (!red.create(*stage.window, 32, 32) || !green.create(*stage.window, 32, 32)) {
    GTEST_SKIP() << "the producer surfaces could not be created on the window device";
  }
  ASSERT_TRUE(red.fill(graphics::Color::MakeRGBA8(255, 0, 0, 255)));
  ASSERT_TRUE(green.fill(graphics::Color::MakeRGBA8(0, 255, 0, 255)));

  // Two publishes before the one window frame are exactly the race the ring exists for: the red
  // frame lands in slot 0, the green one in slot 1, and the atomic front must make the view sample
  // the green one.
  ASSERT_TRUE(stage.texture->publish(red.frame()));
  ASSERT_TRUE(stage.texture->publish(green.frame()));
  ASSERT_TRUE(stage.window->renderFrame()) << stage.window->diagnostics();

  graphics::Bitmap bitmap;
  ASSERT_TRUE(stage.window->snapshot(&bitmap));
  const uint32_t centre = bitmap.makePixmap().getPixelARGB32(16, 16);
  EXPECT_EQ((centre >> 16) & 0xFFu, 0u);
  EXPECT_EQ((centre >> 8) & 0xFFu, 255u) << "the view must sample the latest published slot";
}

TEST(FrameTextureLinux, TheRingExposesItsProducerSlots) {
  LinuxStage stage;
  if (!stage.create()) GTEST_SKIP() << "the Linux window backend has no Vulkan frame sink";

  const std::vector<std::shared_ptr<coral::FrameSurface>> surfaces = stage.texture->producerSurfaces();
  ASSERT_EQ(surfaces.size(), 3u);
  for (const auto& surface: surfaces) {
    ASSERT_NE(surface, nullptr);
    EXPECT_EQ(surface->kind(), coral::FrameSurfaceKind::VulkanImage);
    EXPECT_NE(surface->getInstance(), nullptr);
  }
}

#endif // defined(__linux__) && !defined(__ANDROID__)
