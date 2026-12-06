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

#include <coral/view/TextureView.h>

#include <coral/ui/Window.h>
#include <coral/ui/WindowBackend.h>

#include <coral/graphics/Bitmap.h>
#include <coral/graphics/Canvas.h>
#include <coral/graphics/Paint.h>

#include <coral/gpu/Surface.h>

#include <gtest/gtest.h>

#include <memory>

namespace {

using coral::view::TextureView;

/** Renders one opaque red frame into a producer surface owned by the window's device. */
std::unique_ptr<graphics::gpu::Surface> makeRedProducer(coral::ui::Window& window,
        const uint32_t width, const uint32_t height) {
  graphics::gpu::SurfaceConfiguration configuration;
  configuration.width = width;
  configuration.height = height;
  configuration.device = coral::ui::detail::deviceOf(window);
  configuration.label = "view-test-texture-producer";
  auto producer = graphics::gpu::Surface::make(configuration);
  if (producer == nullptr) return nullptr;

  graphics::Canvas* canvas = producer->beginFrame();
  if (canvas == nullptr) return nullptr;
  graphics::Paint red;
  red.color = graphics::Color::MakeRGBA8(255, 0, 0, 255);
  red.style = graphics::Paint::Style::kFill;
  canvas->clear(red.color);
  if (!producer->submit() || !producer->waitIdle()) return nullptr;
  return producer;
}

graphics::ExternalImage imageOf(const graphics::gpu::Surface& producer) {
  graphics::ExternalImage image;
  image.texture = producer.target();
  image.width = producer.width();
  image.height = producer.height();
  image.format = backend::PixelFormat::R8G8B8A8_UNORM;
  image.premultiplied = false;
  return image;
}

} // namespace

TEST(ViewTextureView, DrawsABorrowedExternalImage) {
  coral::ui::Window::Options options;
  options.headless = true;
  options.width = 32;
  options.height = 32;
  options.frameLimit = 1;
  options.clearColor = graphics::Color::MakeRGBA8(0, 0, 0, 255);
  auto window = coral::ui::Window::create(options);
  if (window == nullptr) GTEST_SKIP() << "no GPU device is available for the headless surface";
  if (coral::ui::detail::deviceOf(*window) == nullptr) {
    GTEST_SKIP() << "the window has no device to share";
  }

  const auto producer = makeRedProducer(*window, 32, 32);
  if (producer == nullptr) GTEST_SKIP() << "a second surface could not be created on the window device";

  auto view = std::make_shared<TextureView>();
  view->setTexture(imageOf(*producer));
  view->setBounds(coral::ui::Rect::MakeWH(32.0f, 32.0f));
  view->setPlaceholderColor(graphics::Color::MakeRGBA8(0, 0, 255, 255));
  window->setRoot(view);
  ASSERT_EQ(window->run(), 1);

  graphics::Bitmap bitmap;
  ASSERT_TRUE(window->snapshot(&bitmap));
  const graphics::Pixmap pixmap = bitmap.makePixmap();
  ASSERT_TRUE(pixmap.isValid());
  const uint32_t centre = pixmap.getPixelARGB32(16, 16);
  EXPECT_EQ((centre >> 16) & 0xFFu, 255u) << "the texture view must draw the producer's red";
  EXPECT_EQ((centre >> 8) & 0xFFu, 0u);
  EXPECT_EQ(centre & 0xFFu, 0u);
}

TEST(ViewTextureView, FitsWithoutDistortingTheTexture) {
  coral::ui::Window::Options options;
  options.headless = true;
  options.width = 32;
  options.height = 32;
  options.frameLimit = 1;
  options.clearColor = graphics::Color::MakeRGBA8(0, 0, 0, 255);
  auto window = coral::ui::Window::create(options);
  if (window == nullptr) GTEST_SKIP() << "no GPU device is available for the headless surface";
  if (coral::ui::detail::deviceOf(*window) == nullptr) {
    GTEST_SKIP() << "the window has no device to share";
  }

  // A tall producer inside a square view must letterbox rather than stretch.
  const auto producer = makeRedProducer(*window, 8, 16);
  if (producer == nullptr) GTEST_SKIP() << "a second surface could not be created on the window device";

  auto view = std::make_shared<TextureView>();
  view->setTexture(imageOf(*producer));
  view->setScaleMode(coral::ui::TextureScaleMode::Fit);
  view->setBounds(coral::ui::Rect::MakeWH(32.0f, 32.0f));
  view->setPlaceholderColor(graphics::Color::MakeRGBA8(0, 0, 0, 255));
  window->setRoot(view);
  ASSERT_EQ(window->run(), 1);

  graphics::Bitmap bitmap;
  ASSERT_TRUE(window->snapshot(&bitmap));
  const graphics::Pixmap pixmap = bitmap.makePixmap();
  ASSERT_TRUE(pixmap.isValid());
  const uint32_t centre = pixmap.getPixelARGB32(16, 16);
  const uint32_t edge = pixmap.getPixelARGB32(2, 16);
  EXPECT_EQ((centre >> 16) & 0xFFu, 255u) << "the fitted picture must be visible at the centre";
  EXPECT_EQ((edge >> 16) & 0xFFu, 0u) << "the letterbox must not be painted by the texture";
}
