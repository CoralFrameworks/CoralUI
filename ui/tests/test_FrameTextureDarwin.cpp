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

#include <coral/ui/Window.h>

#include <coral/graphics/Bitmap.h>

#include <gtest/gtest.h>

#if defined(__APPLE__)
#include <IOSurface/IOSurface.h>

#include <memory>
#endif

namespace {

#if defined(__APPLE__)

constexpr uint32_t fourCC(const char a, const char b, const char c, const char d) noexcept {
  return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(b) << 16) |
         (static_cast<uint32_t>(c) << 8) | static_cast<uint32_t>(d);
}

IOSurfaceRef makeSurface(const uint32_t width, const uint32_t height, const uint32_t argb) {
  CFMutableDictionaryRef properties = CFDictionaryCreateMutable(
          kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  if (properties == nullptr) return nullptr;
  const int32_t values[] = { static_cast<int32_t>(width), static_cast<int32_t>(height),
    static_cast<int32_t>(width * 4), static_cast<int32_t>(fourCC('B', 'G', 'R', 'A')),
    static_cast<int32_t>(width * height * 4) };
  const CFStringRef keys[] = { kIOSurfaceWidth, kIOSurfaceHeight, kIOSurfaceBytesPerRow,
    kIOSurfacePixelFormat, kIOSurfaceAllocSize };
  for (size_t index = 0; index < 5; ++index) {
    const CFNumberRef number = CFNumberCreate(
            kCFAllocatorDefault, kCFNumberSInt32Type, &values[index]);
    if (number == nullptr) continue;
    CFDictionarySetValue(properties, keys[index], number);
    CFRelease(number);
  }
  IOSurfaceRef surface = IOSurfaceCreate(properties);
  CFRelease(properties);
  if (surface == nullptr) return nullptr;

  IOSurfaceLock(surface, 0, nullptr);
  auto* pixels = static_cast<uint32_t*>(IOSurfaceGetBaseAddress(surface));
  const size_t rowBytes = IOSurfaceGetBytesPerRow(surface);
  for (uint32_t y = 0; y < height; ++y) {
    auto* row = reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(pixels) + y * rowBytes);
    for (uint32_t x = 0; x < width; ++x) row[x] = argb;
  }
  IOSurfaceUnlock(surface, 0, nullptr);
  return surface;
}

class IOSurfaceFrameSurface final : public coral::FrameSurface {
 public:
  explicit IOSurfaceFrameSurface(IOSurfaceRef surface) : mSurface(surface) {}
  ~IOSurfaceFrameSurface() override {
    if (mSurface != nullptr) CFRelease(mSurface);
  }
  [[nodiscard]] void* getInstance() const override { return mSurface; }
  [[nodiscard]] bool isValid() const override { return mSurface != nullptr; }
  [[nodiscard]] coral::FrameSurfaceKind kind() const override {
    return coral::FrameSurfaceKind::IOSurface;
  }
  void release() override {
    if (mSurface != nullptr) {
      CFRelease(mSurface);
      mSurface = nullptr;
    }
  }

 private:
  IOSurfaceRef mSurface = nullptr;
};

coral::view::FrameTextureFrame frameWithColor(const uint32_t width, const uint32_t height,
        const uint32_t argb) {
  coral::view::FrameTextureFrame frame;
  IOSurfaceRef surface = makeSurface(width, height, argb);
  frame.surface = std::make_shared<IOSurfaceFrameSurface>(surface);
  frame.width = width;
  frame.height = height;
  frame.format = graphics::ColorType::kBGRA_8888;
  return frame;
}

/** A mounted view whose FrameTexture the test can publish into. */
struct AppleStage {
  std::shared_ptr<coral::ui::Window> window;
  std::shared_ptr<coral::view::TextureView> view;
  std::shared_ptr<coral::view::FrameTexture> texture;

  bool create() {
    coral::ui::Window::Options options;
    options.headless = true;
    options.width = 32;
    options.height = 32;
    options.frameLimit = 1;
    options.clearColor = graphics::Color::MakeRGBA8(0, 0, 0, 255);
    window = coral::ui::Window::create(options);
    if (window == nullptr) return false;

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

#endif // defined(__APPLE__)

} // namespace

#if defined(__APPLE__)

TEST(FrameTextureDarwin, PublishesAnIOSurfaceThroughTheRingAndTheViewDrawsIt) {
  AppleStage stage;
  if (!stage.create()) GTEST_SKIP() << "this backend cannot import an IOSurface";

  ASSERT_TRUE(stage.texture->publish(frameWithColor(32, 32, 0xFFFF0000u)))
          << "the red frame must be captured into the ring";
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

TEST(FrameTextureDarwin, TheViewSamplesTheLatestPublishedSlot) {
  AppleStage stage;
  if (!stage.create()) GTEST_SKIP() << "this backend cannot import an IOSurface";

  // Two publishes before the frame are exactly the race the ring exists for: the red frame went to
  // slot 0, the green one to slot 1, and the atomic front must make the view sample the green one.
  ASSERT_TRUE(stage.texture->publish(frameWithColor(32, 32, 0xFFFF0000u)));
  ASSERT_TRUE(stage.texture->publish(frameWithColor(32, 32, 0xFF00FF00u)));
  ASSERT_EQ(stage.window->run(), 1);

  graphics::Bitmap bitmap;
  ASSERT_TRUE(stage.window->snapshot(&bitmap));
  const uint32_t centre = bitmap.makePixmap().getPixelARGB32(16, 16);
  EXPECT_EQ((centre >> 16) & 0xFFu, 0u);
  EXPECT_EQ((centre >> 8) & 0xFFu, 255u) << "the view must sample the latest published slot";
}

#endif // defined(__APPLE__)
