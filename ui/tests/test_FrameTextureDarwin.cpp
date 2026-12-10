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

#include <coral/ui/ProcessStats.h>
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

// ==================================================================================================
// IOSurface ring lifetime
// ==================================================================================================
//
// The ring's slots are IOSurfaces the sink owns; each slot is imported into the window's RHI device
// on first draw. Two things can make the process grow while a window stays alive: publishing many
// frames into one ring (the ring must not accumulate imports), and recreating a TextureView and its
// FrameTexture repeatedly on the same window (the retired imports must be reclaimed). Both are checked
// against the process footprint, because an imported IOSurface is GPU memory that `heap` cannot see.

TEST(FrameTextureDarwin, PublishingManyFramesThroughOneRingDoesNotGrowTheProcess) {
  AppleStage stage;
  if (!stage.create()) GTEST_SKIP() << "this backend cannot import an IOSurface";

  const coral::view::FrameTextureFrame source = frameWithColor(32, 32, 0xFF2040C0u);
  for (int warmup = 0; warmup < 30; ++warmup) {
    ASSERT_TRUE(stage.texture->publish(source));
    ASSERT_EQ(stage.window->run(), 1);
  }
  const uint64_t baseline = coral::ui::processStatistics().privateBytes;
  for (int frame = 0; frame < 240; ++frame) {
    ASSERT_TRUE(stage.texture->publish(source));
    ASSERT_EQ(stage.window->run(), 1);
  }
  const uint64_t end = coral::ui::processStatistics().privateBytes;
  const double growthMiB = static_cast<double>(static_cast<int64_t>(end) - static_cast<int64_t>(baseline)) /
    (1024.0 * 1024.0);
  EXPECT_LT(growthMiB, 8.0) << "240 publishes into one ring grew the process by " << growthMiB << " MiB";
}

TEST(FrameTextureDarwin, RecreatingFrameTexturesOnALiveWindowDoesNotGrowTheProcess) {
  coral::ui::Window::Options options;
  options.headless = true;
  options.width = 64;
  options.height = 64;
  options.frameLimit = 1;
  auto window = coral::ui::Window::create(options);
  if (window == nullptr) GTEST_SKIP() << "the headless window could not be created";

  const auto cycle = [&window]() {
    auto view = std::make_shared<coral::view::TextureView>();
    view->setBounds(coral::ui::Rect::MakeWH(64.0f, 64.0f));
    window->setRoot(view);
    coral::view::FrameTextureDescription description;
    description.width = 640;
    description.height = 360;
    description.format = graphics::ColorType::kBGRA_8888;
    auto texture = view->createFrameTexture(description);
    if (texture == nullptr) return false;
    if (!texture->publish(frameWithColor(640, 360, 0xFF3366CCu))) return false;
    window->renderFrame();
    window->setRoot(nullptr);
    // Deliberately no explicit release(): the window is still alive, so the destructor must reclaim
    // the imported slots itself. Before the renderer handle was invalidated on teardown, this path
    // leaked roughly one imported 640x360 texture (~0.9 MiB) per recreation.
    view.reset();
    texture.reset();
    return true;
  };

  ASSERT_TRUE(cycle());
  ASSERT_TRUE(cycle());
  const uint64_t baseline = coral::ui::processStatistics().privateBytes;
  for (int attempt = 0; attempt < 16; ++attempt) ASSERT_TRUE(cycle());
  window->renderFrame();
  const uint64_t end = coral::ui::processStatistics().privateBytes;
  const double growthMiB = static_cast<double>(static_cast<int64_t>(end) - static_cast<int64_t>(baseline)) /
    (1024.0 * 1024.0);
  // The pre-fix leak measured ~0.9 MiB per cycle, so 16 cycles are ~14 MiB: a 6 MiB ceiling fails
  // well before the leak can hide inside allocation noise, while the fixed path stays near zero.
  EXPECT_LT(growthMiB, 6.0)
    << "recreating 640x360 FrameTextures grew the process by " << growthMiB
    << " MiB; the retired slots' imported textures were not reclaimed";
}

#endif // defined(__APPLE__)

// A resolution change reconfigures the ring in place. The old slots' imported textures used to be
// dropped without destroying them -- invisible to `heap`, but every switch between two stream sizes
// kept both rings' worth of IOSurface memory in the device. Ten reconfigurations leaked ~22 MiB.
TEST(FrameTextureDarwin, ResizingTheRingReclaimsTheRetiredImports) {
  coral::ui::Window::Options options;
  options.headless = true;
  options.width = 64;
  options.height = 64;
  options.frameLimit = 1;
  auto window = coral::ui::Window::create(options);
  if (window == nullptr) GTEST_SKIP() << "the headless window could not be created";

  auto view = std::make_shared<coral::view::TextureView>();
  view->setBounds(coral::ui::Rect::MakeWH(64.0f, 64.0f));
  window->setRoot(view);
  coral::view::FrameTextureDescription description;
  description.width = 640;
  description.height = 360;
  description.format = graphics::ColorType::kBGRA_8888;
  auto texture = view->createFrameTexture(description);
  if (texture == nullptr) GTEST_SKIP() << "this backend cannot import an IOSurface";

  const auto resize = [&](const uint32_t width, const uint32_t height) {
    const bool sized = texture->setDefaultBufferSize(width, height);
    const bool published = sized && texture->publish(frameWithColor(width, height, 0xFF3366CCu));
    if (published) {
      view->notifyFrameAvailable();
      window->renderFrame();
    }
    return sized && published;
  };

  ASSERT_TRUE(resize(640, 360));
  ASSERT_TRUE(resize(1280, 720));
  const uint64_t baseline = coral::ui::processStatistics().privateBytes;
  for (int attempt = 0; attempt < 5; ++attempt) {
    ASSERT_TRUE(resize(640, 360));
    ASSERT_TRUE(resize(1280, 720));
  }
  window->renderFrame();
  const uint64_t end = coral::ui::processStatistics().privateBytes;
  const double growthMiB = static_cast<double>(static_cast<int64_t>(end) -
    static_cast<int64_t>(baseline)) / (1024.0 * 1024.0);
  EXPECT_LT(growthMiB, 8.0)
    << "ten ring resizes grew the process by " << growthMiB
    << " MiB; the retired slots' imported textures were not destroyed";
}

// A TextureView can be the window's HDR background. Once the view goes away, the platform must drop
// the background owner: it holds the FrameTexture (and every imported IOSurface behind it) alive.
// The window is native on purpose -- the headless platform has no HDR background -- and skips when
// there is no GUI session.
TEST(FrameTextureDarwin, RemovingABackgroundViewReleasesItsRing) {
  coral::ui::Window::Options options;
  options.width = 320;
  options.height = 180;
  auto window = coral::ui::Window::create(options);
  if (window == nullptr) GTEST_SKIP() << "no native window session";
  auto blank = std::make_shared<coral::ui::Layer>();
  blank->setBounds(coral::ui::Rect::MakeWH(320.0f, 180.0f));
  window->setRoot(blank);
  window->renderFrame();
  const uint64_t baseline = coral::ui::processStatistics().privateBytes;

  auto view = std::make_shared<coral::view::TextureView>();
  view->setBounds(coral::ui::Rect::MakeWH(320.0f, 180.0f));
  view->setBackground(true);
  window->setRoot(view);
  coral::view::FrameTextureDescription description;
  description.width = 1280;
  description.height = 720;
  description.format = graphics::ColorType::kBGRA_8888;
  auto texture = view->createFrameTexture(description);
  if (texture == nullptr) GTEST_SKIP() << "this backend cannot import an IOSurface";
  ASSERT_TRUE(texture->publish(frameWithColor(1280, 720, 0xFF3366CCu)));
  view->notifyFrameAvailable();
  window->renderFrame();
  const uint64_t held = coral::ui::processStatistics().privateBytes;

  // Replace the video with a plain page, exactly what a page switch or a stopped player does. The
  // view/ring references go away; the only remaining owner is the surface's background.
  window->setRoot(blank);
  view.reset();
  texture.reset();
  for (int frame = 0; frame < 3; ++frame) {
    window->requestFrame();
    window->renderFrame();
  }
  const uint64_t released = coral::ui::processStatistics().privateBytes;
  const double retainedMiB = static_cast<double>(static_cast<int64_t>(released) -
    static_cast<int64_t>(baseline)) / (1024.0 * 1024.0);
  EXPECT_LT(retainedMiB, 8.0)
    << "the removed background view left " << retainedMiB << " MiB held (held peak "
    << static_cast<double>(static_cast<int64_t>(held) - static_cast<int64_t>(baseline)) /
         (1024.0 * 1024.0) << " MiB)";
}
