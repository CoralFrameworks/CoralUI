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

/**
 * @file texture_soak.cpp
 *
 * Long-running IOSurface stress for `TextureView` + `FrameTexture`.
 *
 * The unit tests check a handful of frames and cycles; a production player runs for hours. This tool
 * keeps the real path (IOSurface producer -> FrameTexture ring -> imported Metal texture -> draw) hot
 * and prints the process footprint on a cadence, so slow growth is visible as a slope rather than as a
 * suspicious one-shot `heap` dump. Modes:
 *
 *   steady    one ring, one producer surface, published forever
 *   churn     a new producer IOSurface every frame (the sink copies, then the producer is dropped)
 *   resize    the ring alternates between two sizes, reconfiguring its slots
 *   recreate  the TextureView and ring are destroyed and recreated on a live window
 *
 * Compare `steady` with `churn`, `resize` and `recreate`: the first should be flat; the others are
 * where a retired import or a held producer surface shows up.
 */

#include <coral/ui/ProcessStats.h>
#include <coral/ui/RendererDevice.h>
#include <coral/ui/Window.h>

#include <coral/view/FrameTexture.h>
#include <coral/view/TextureView.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <thread>
#include <memory>
#include <string>
#include <vector>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <IOSurface/IOSurface.h>
#endif

namespace {

struct Options {
  std::string mode = "steady";
  int frames = 10000;
  int sampleEvery = 1000;
  int warmup = 500;
  int width = 640;
  int height = 360;
  int alternateWidth = 1280;
  int alternateHeight = 720;
  int resizeEvery = 30;
  int recreateEvery = 30;
  int sleepMs = 0;
  bool windowed = false;
};

#if defined(__APPLE__)

constexpr uint32_t fourCC(const char a, const char b, const char c, const char d) noexcept {
  return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(b) << 16) |
         (static_cast<uint32_t>(c) << 8) | static_cast<uint32_t>(d);
}

IOSurfaceRef createSurface(const int width, const int height) {
  CFMutableDictionaryRef properties = CFDictionaryCreateMutable(
    kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  if (properties == nullptr) return nullptr;
  const int32_t values[] = { width, height, width * 4, static_cast<int32_t>(fourCC('B', 'G', 'R', 'A')),
    width * height * 4 };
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
  return surface;
}

class ProducerSurface final : public coral::FrameSurface {
 public:
  explicit ProducerSurface(IOSurfaceRef surface) : mSurface(surface) {}
  ~ProducerSurface() override {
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

std::shared_ptr<coral::FrameSurface> produceSurface(const int width, const int height,
    const uint32_t tint) {
  IOSurfaceRef surface = createSurface(width, height);
  if (surface == nullptr) return nullptr;
  IOSurfaceLock(surface, 0, nullptr);
  auto* base = static_cast<uint8_t*>(IOSurfaceGetBaseAddress(surface));
  const size_t bytes = static_cast<size_t>(IOSurfaceGetBytesPerRow(surface)) *
    static_cast<size_t>(height);
  std::memset(base, static_cast<int>(tint & 0xFFu), bytes);
  IOSurfaceUnlock(surface, 0, nullptr);
  return std::make_shared<ProducerSurface>(surface);
}

#else

std::shared_ptr<coral::FrameSurface> produceSurface(int, int, uint32_t) {
  return nullptr;
}

#endif

class Soak {
 public:
  Soak() = default;
  Soak(coral::ui::Window& window, coral::view::TextureView& view,
      coral::view::FrameTexture& texture)
      : mWindow(&window), mView(&view), mTexture(&texture) {
  }

  bool publish(const int width, const int height, const uint32_t tint) {
    std::shared_ptr<coral::FrameSurface> surface = produceSurface(width, height, tint);
    if (surface == nullptr) return false;
    coral::view::FrameTextureFrame frame;
    frame.surface = std::move(surface);
    frame.width = static_cast<uint32_t>(width);
    frame.height = static_cast<uint32_t>(height);
    frame.format = graphics::ColorType::kBGRA_8888;
    if (!mTexture->publish(std::move(frame))) return false;
    mView->notifyFrameAvailable();
    mWindow->renderFrame();
    return true;
  }

  bool publishReusing(std::shared_ptr<coral::FrameSurface> surface, const int width,
      const int height) {
    if (surface == nullptr) return false;
    coral::view::FrameTextureFrame frame;
    frame.surface = std::move(surface);
    frame.width = static_cast<uint32_t>(width);
    frame.height = static_cast<uint32_t>(height);
    frame.format = graphics::ColorType::kBGRA_8888;
    if (!mTexture->publish(std::move(frame))) return false;
    mView->notifyFrameAvailable();
    mWindow->renderFrame();
    return true;
  }

 private:
  coral::ui::Window* mWindow = nullptr;
  coral::view::TextureView* mView = nullptr;
  coral::view::FrameTexture* mTexture = nullptr;
};

double footprintMiB() {
  return static_cast<double>(coral::ui::processStatistics().privateBytes) / (1024.0 * 1024.0);
}

struct Stage {
  std::shared_ptr<coral::ui::Window> window;
  std::shared_ptr<coral::view::TextureView> view;
  std::shared_ptr<coral::view::FrameTexture> texture;

  bool createWindow(const int width, const int height, const bool headless = true) {
    coral::ui::Window::Options options;
    options.headless = headless;
    options.width = width;
    options.height = height;
    options.frameLimit = 1;
    window = coral::ui::Window::create(options);
    return window != nullptr;
  }

  bool createView(const int viewWidth, const int viewHeight, const int frameWidth,
      const int frameHeight) {
    view = std::make_shared<coral::view::TextureView>();
    view->setBounds(coral::ui::Rect::MakeWH(static_cast<float>(viewWidth),
      static_cast<float>(viewHeight)));
    window->setRoot(view);
    coral::view::FrameTextureDescription description;
    description.width = static_cast<uint32_t>(frameWidth);
    description.height = static_cast<uint32_t>(frameHeight);
    description.format = graphics::ColorType::kBGRA_8888;
    texture = view->createFrameTexture(description);
    return texture != nullptr;
  }

  void destroyView() {
    window->setRoot(nullptr);
    view.reset();
    texture.reset();
  }
};

} // namespace

int main(int argc, char** argv) {
  Options options;
  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    const auto next = [&]() -> std::string {
      return index + 1 < argc ? argv[++index] : std::string();
    };
    if (argument == "--mode") options.mode = next();
    else if (argument == "--frames") options.frames = std::max(1, std::atoi(next().c_str()));
    else if (argument == "--sample") options.sampleEvery = std::max(1, std::atoi(next().c_str()));
    else if (argument == "--warmup") options.warmup = std::max(0, std::atoi(next().c_str()));
    else if (argument == "--width") options.width = std::max(1, std::atoi(next().c_str()));
    else if (argument == "--height") options.height = std::max(1, std::atoi(next().c_str()));
    else if (argument == "--alt-width") options.alternateWidth = std::max(1, std::atoi(next().c_str()));
    else if (argument == "--alt-height") options.alternateHeight = std::max(1, std::atoi(next().c_str()));
    else if (argument == "--resize-every") options.resizeEvery = std::max(1, std::atoi(next().c_str()));
    else if (argument == "--recreate-every") options.recreateEvery = std::max(1, std::atoi(next().c_str()));
    else if (argument == "--sleep-ms") options.sleepMs = std::max(0, std::atoi(next().c_str()));
    else if (argument == "--windowed") options.windowed = true;
    else if (argument == "--help" || argument == "-h") {
      std::printf("texture_soak [--mode steady|churn|resize|recreate|windows|windowview|"
                  "windowsonly|windowsshared|background]\n"
                  "             [--frames N] [--sample N] [--warmup N] [--width W] [--height H]\n"
                  "             [--alt-width W] [--alt-height H] [--resize-every N]\n"
                  "             [--recreate-every N] [--sleep-ms N] [--windowed]\n");
      return 0;
    } else {
      std::fprintf(stderr, "unknown argument: %s\n", argument.c_str());
      return 2;
    }
  }

#if !defined(__APPLE__)
  std::printf("texture_soak: the IOSurface producer is Apple-only; skipping\n");
  return 0;
#else
  Stage stage;
  // The window is deliberately smaller than the frames: the ring still imports the full frame and
  // the view samples it through the fitted content rect, which is what a video preview does.
  if (!stage.createWindow(320, 180) ||
      !stage.createView(320, 180, options.width, options.height)) {
    std::fprintf(stderr, "texture_soak: the headless window or ring could not be created\n");
    return 1;
  }
  Soak soak(*stage.window, *stage.view, *stage.texture);

  // A base window for the shared-device churn: `Application` does this for every window it creates,
  // so this variant separates "one Metal device per window" from "the window itself leaks".
  Stage sharedBase;
  std::shared_ptr<coral::ui::RendererDevice> sharedDevice;
  if (options.mode == "windowsshared") {
    if (!sharedBase.createWindow(320, 180)) {
      std::fprintf(stderr, "texture_soak: the shared base window could not be created\n");
      return 1;
    }
    sharedDevice = sharedBase.window->rendererDevice();
  }

  const auto producerAt = [&](const int width, const int height) {
    return produceSurface(width, height, 0x40u);
  };
  auto pooledProducer = producerAt(options.width, options.height);
  std::shared_ptr<coral::FrameSurface> alternateProducer;

  if (options.mode == "background") {
    // Windowed on purpose: only the Cocoa platform carries an HDR background into its surface. The
    // sequence is "video as the window background, then the view goes away" -- the surface must drop
    // the last background owner, or the ring's IOSurfaces stay held until the window closes.
    Stage bg;
    if (!bg.createWindow(320, 180, false) ||
        !bg.createView(320, 180, options.width, options.height)) {
      std::fprintf(stderr, "texture_soak: the windowed stage could not be created\n");
      return 1;
    }
    bg.view->setBackground(true);
    Soak bgSoak(*bg.window, *bg.view, *bg.texture);
    if (!bgSoak.publishReusing(pooledProducer, options.width, options.height)) return 1;
    const double withBackground = footprintMiB();
    // Keep the background hot: every frame publishes and replaces the window background owner.
    const int warmup = std::min(options.warmup, options.frames);
    double steadyBaseline = 0.0;
    for (int frame = 1; frame <= options.frames; ++frame) {
      if (!bgSoak.publishReusing(pooledProducer, options.width, options.height)) return 1;
      if (frame == warmup) steadyBaseline = footprintMiB();
      if (steadyBaseline > 0.0 && frame % options.sampleEvery == 0) {
        std::printf("  background frame %6d footprint %.2f MiB (steady %+.2f)\n", frame,
          footprintMiB(), footprintMiB() - steadyBaseline);
        std::fflush(stdout);
      }
    }
    const double backgroundSteady = footprintMiB();
    bg.destroyView();
    // Keep a root mounted: a real page switch replaces the video, it does not empty the window. The
    // background owner must be dropped by the first frame that paints no background view.
    auto blank = std::make_shared<coral::ui::Layer>();
    blank->setBounds(coral::ui::Rect::MakeWH(320.0f, 180.0f));
    bg.window->setRoot(blank);
    for (int frame = 0; frame < 5; ++frame) bg.window->renderFrame();
    bg.view.reset();
    const double afterDestroy = footprintMiB();
    bg.window->clearHdrBackground();
    bg.window->renderFrame();
    const double afterClear = footprintMiB();
    std::printf("background: steady %+.2f MiB over %d frames; with=%.2f afterRemove=%.2f (delta %.2f) "
                "afterClear=%.2f\n",
      steadyBaseline > 0.0 ? backgroundSteady - steadyBaseline : 0.0, options.frames,
      withBackground, afterDestroy, afterDestroy - withBackground, afterClear);
    return 0;
  }

  int resize = 0;
  int recreated = 0;
  double baseline = 0.0;
  for (int frame = 1; frame <= options.frames; ++frame) {
    bool ok = true;
    if (options.mode == "windowsshared") {
      coral::ui::Window::Options shared;
      shared.headless = true;
      shared.width = 320;
      shared.height = 180;
      shared.sharedDevice = sharedDevice;
      auto child = coral::ui::Window::create(shared);
      ok = child != nullptr;
      child.reset();
    } else if (options.mode == "windowsonly") {
      // Window/device creation and teardown without a view or a draw.
      Stage cycle;
      ok = cycle.createWindow(320, 180);
      cycle.window.reset();
    } else if (options.mode == "windowview") {
      // Window plus a TextureView/ring, but no publish and no draw: separates ring setup from the
      // presented path.
      Stage cycle;
      ok = cycle.createWindow(320, 180) &&
        cycle.createView(320, 180, options.width, options.height);
      cycle.destroyView();
      cycle.window.reset();
    } else if (options.mode == "windows") {
      // A host that opens and closes a preview window per document: the window, device and ring all
      // go away each cycle, so any IOSurface still held at teardown shows up as a region that never
      // returns.
      Stage cycle;
      if (!cycle.createWindow(320, 180) || !cycle.createView(320, 180, options.width, options.height)) {
        std::fprintf(stderr, "texture_soak: window cycle %d could not be created\n", frame);
        return 1;
      }
      Soak cycleSoak(*cycle.window, *cycle.view, *cycle.texture);
      ok = cycleSoak.publishReusing(pooledProducer, options.width, options.height);
      cycle.destroyView();
      cycle.window.reset();
    } else if (options.mode == "churn") {
      ok = soak.publish(options.width, options.height, static_cast<uint32_t>(frame));
    } else if (options.mode == "resize") {
      if (frame % options.resizeEvery == 0) resize ^= 1;
      const int width = resize != 0 ? options.alternateWidth : options.width;
      const int height = resize != 0 ? options.alternateHeight : options.height;
      // A reconfigured ring retires its slots; this is the path a resolution change takes. Publish
      // into the new ring so its slots are imported and drawn, or the leak this mode exists to catch
      // would never be exercised.
      ok = stage.texture->setDefaultBufferSize(static_cast<uint32_t>(width),
        static_cast<uint32_t>(height));
      if (ok) {
        std::shared_ptr<coral::FrameSurface>& producer =
          width == options.width ? pooledProducer : alternateProducer;
        if (producer == nullptr) producer = producerAt(width, height);
        ok = soak.publishReusing(producer, width, height);
      }
    } else if (options.mode == "recreate") {
      if (frame % options.recreateEvery == 0) {
        // Recreate the view and ring, not the window: the window (and its device) staying alive is
        // exactly the path that used to leak the retired slots.
        stage.destroyView();
        ok = stage.createView(320, 180, options.width, options.height);
        if (ok) {
          soak = Soak(*stage.window, *stage.view, *stage.texture);
          ++recreated;
        }
      } else {
        ok = soak.publishReusing(pooledProducer, options.width, options.height);
      }
    } else {
      ok = soak.publishReusing(pooledProducer, options.width, options.height);
    }
    if (!ok) {
      std::fprintf(stderr, "texture_soak: publish failed at frame %d\n", frame);
      return 1;
    }
    if (options.sleepMs > 0) std::this_thread::sleep_for(std::chrono::milliseconds(options.sleepMs));
    if (frame == options.warmup) baseline = footprintMiB();
    if (frame % options.sampleEvery == 0) {
      const double now = footprintMiB();
      const coral::ui::ProcessStatistics stats = coral::ui::processStatistics();
      std::printf("frame %7d  footprint %8.2f MiB  delta %+7.2f MiB  handles %u  recreated %d\n",
        frame, now, baseline > 0.0 ? now - baseline : 0.0, stats.handles, recreated);
      std::fflush(stdout);
    }
  }
  const double end = footprintMiB();
  std::printf("mode=%s frames=%d growth %.2f MiB (baseline %.2f)\n", options.mode.c_str(),
    options.frames, baseline > 0.0 ? end - baseline : 0.0, baseline);
  return 0;
#endif
}
