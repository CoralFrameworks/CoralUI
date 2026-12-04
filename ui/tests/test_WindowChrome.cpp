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

#include <coral/ui/Event.h>
#include <coral/ui/ColorLayer.h>
#include <coral/ui/Flex.h>
#include <coral/ui/Window.h>
#include <coral/ui/WindowChrome.h>

#include <gtest/gtest.h>

#include <memory>
#include <vector>

namespace {

using coral::ui::ColorLayer;
using coral::ui::Flex;
using coral::ui::Point;
using coral::ui::Rect;
using coral::ui::Size;
using coral::ui::Window;
using coral::ui::WindowHit;

/** A stand-in for a widget that handles input: `passive()` stays false. */
class TestControl final : public coral::ui::Layer {
 public:
  bool onPointerDown(const coral::ui::PointerEvent&) override { return true; }
};

constexpr int kWidth = 800;
constexpr int kHeight = 600;

/** A raster window, so the test needs no display and no device. */
std::unique_ptr<Window> makeWindow(const Window::Decorations decorations) {
  Window::Options options;
  options.headless = true;
  options.rendererBackend = coral::ui::RendererBackend::Raster;
  options.width = kWidth;
  options.height = kHeight;
  options.decorations = decorations;
  options.chromeMetrics.titleBarHeight = 40.0f;
  options.chromeMetrics.resizeBorder = 6.0f;
  options.chromeMetrics.buttonWidth = 46.0f;
  return Window::create(options);
}

TEST(UiWindowChrome, SystemDecorationsAnswerClientEverywhereInside) {
  const auto window = makeWindow(Window::Decorations::System);
  if (window == nullptr) GTEST_SKIP() << "no raster window is available";
  EXPECT_EQ(window->decorations(), Window::Decorations::System);
  EXPECT_EQ(window->hitTest(Point{ 400.0f, 20.0f }), WindowHit::Client);
  EXPECT_EQ(window->hitTest(Point{ 2.0f, 300.0f }), WindowHit::Client);
  EXPECT_EQ(window->hitTest(Point{ -1.0f, 20.0f }), WindowHit::None);
}

TEST(UiWindowChrome, ClientDecorationsDragOnPassiveLayersAndLetControlsWin) {
  const auto window = makeWindow(Window::Decorations::Client);
  if (window == nullptr) GTEST_SKIP() << "no raster window is available";
  EXPECT_EQ(window->decorations(), Window::Decorations::Client);
  EXPECT_FLOAT_EQ(window->chromeMetrics().titleBarHeight, 40.0f);

  // A plain container, not a Flex: the test positions its children by hand, and a layout pass would
  // move the control out of the caption band under it.
  auto root = std::make_shared<ColorLayer>(coral::ui::Color::MakeRGBA8(12, 12, 14, 255));
  root->setBounds(Rect::MakeWH(static_cast<float>(kWidth), static_cast<float>(kHeight)));

  // A decoration (the header background) is passive: a press on it drags the window.
  auto header = std::make_shared<ColorLayer>(coral::ui::Color::MakeRGBA8(20, 20, 24, 255));
  header->setBounds(Rect::MakeWH(static_cast<float>(kWidth), 40.0f));
  root->addChild(header);

  // A control inside the band belongs to the application, not to the caption. `Layer::passive()`
  // defaults to false, which is what every widget that handles input relies on.
  auto control = std::make_shared<TestControl>();
  control->setBounds(Rect::MakeXYWH(600.0f, 8.0f, 80.0f, 24.0f));
  root->addChild(control);

  window->setRoot(root);
  window->renderFrame();

  // The header background is passive: the press is a caption drag.
  EXPECT_EQ(window->hitTest(Point{ 400.0f, 20.0f }), WindowHit::Caption);
  // The button sits inside the caption band and outside the three native button zones: it wins.
  EXPECT_EQ(window->hitTest(Point{ 640.0f, 20.0f }), WindowHit::Client);
}

TEST(UiWindowChrome, ClientDecorationsMapBordersAndTheNativeButtonZones) {
  const auto window = makeWindow(Window::Decorations::Client);
  if (window == nullptr) GTEST_SKIP() << "no raster window is available";
  const auto root = std::make_shared<Flex>(coral::ui::Axis::Column);
  root->setBounds(Rect::MakeWH(static_cast<float>(kWidth), static_cast<float>(kHeight)));
  window->setRoot(root);
  window->renderFrame();

  // The empty area of the caption band is the drag band.
  EXPECT_EQ(window->hitTest(Point{ 300.0f, 20.0f }), WindowHit::Caption);
  // The three native zones at the right end of the band, close furthest right.
  EXPECT_EQ(window->hitTest(Point{ kWidth - 10.0f, 20.0f }), WindowHit::Close);
  EXPECT_EQ(window->hitTest(Point{ kWidth - 60.0f, 20.0f }), WindowHit::Maximize);
  EXPECT_EQ(window->hitTest(Point{ kWidth - 110.0f, 20.0f }), WindowHit::Minimize);
  // The resize border, corners first.
  EXPECT_EQ(window->hitTest(Point{ 2.0f, 300.0f }), WindowHit::ResizeLeft);
  EXPECT_EQ(window->hitTest(Point{ 2.0f, 2.0f }), WindowHit::ResizeTopLeft);
  EXPECT_EQ(window->hitTest(Point{ kWidth - 2.0f, kHeight - 2.0f }), WindowHit::ResizeBottomRight);
  // Content below the caption band is the application's.
  EXPECT_EQ(window->hitTest(Point{ 300.0f, 300.0f }), WindowHit::Client);
  EXPECT_EQ(window->hitTest(Point{ -5.0f, 300.0f }), WindowHit::None);
}

TEST(UiWindowChrome, WindowStateChangesAreReported) {
  const auto window = makeWindow(Window::Decorations::Client);
  if (window == nullptr) GTEST_SKIP() << "no raster window is available";
  std::vector<Window::State> states;
  window->setStateChangedHandler([&states](const Window::State state) { states.push_back(state); });
  EXPECT_EQ(window->state(), Window::State::Normal);

  window->maximize();
  EXPECT_EQ(window->state(), Window::State::Maximized);
  window->restore();
  EXPECT_EQ(window->state(), Window::State::Normal);
  window->setFullscreen(true);
  EXPECT_EQ(window->state(), Window::State::Fullscreen);
  window->setFullscreen(false);

  ASSERT_GE(states.size(), 4U);
  EXPECT_EQ(states[0], Window::State::Maximized);
  EXPECT_EQ(states[1], Window::State::Normal);
  EXPECT_EQ(states[2], Window::State::Fullscreen);
  EXPECT_EQ(states[3], Window::State::Normal);
}

} // namespace
