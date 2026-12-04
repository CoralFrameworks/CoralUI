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

#include <gtest/gtest.h>

#include <coral/ui/Button.h>
#include <coral/ui/ColorLayer.h>
#include <coral/ui/TitleBar.h>
#include <coral/ui/Window.h>
#include <coral/ui/WindowChrome.h>

#include <coral/graphics/Font.h>
#include <coral/graphics/Typeface.h>

#include <memory>
#include <vector>
#include <string>

namespace {

std::shared_ptr<const graphics::Font> testFont() {
  const auto typeface = graphics::Typeface::fromFile(
    std::string(CORAL_ASSETS_DIR) + "/fonts/NotoSansSC-Regular.otf");
  if (typeface == nullptr) return nullptr;
  return graphics::Font::create(typeface, 14.0f);
}

TEST(UiTitleBar, HeightAndButtonWidthAreConfigurable) {
  const auto font = testFont();
  if (font == nullptr) GTEST_SKIP() << "the UI test font is not available";
  coral::ui::TitleBar bar("Coral Player", font);
  EXPECT_FLOAT_EQ(bar.height(), 40.0f);
  EXPECT_FLOAT_EQ(bar.buttonWidth(), 46.0f);
  bar.setHeight(48.0f);
  bar.setButtonWidth(52.0f);
  EXPECT_FLOAT_EQ(bar.height(), 48.0f);
  EXPECT_FLOAT_EQ(bar.buttonWidth(), 52.0f);
  EXPECT_FLOAT_EQ(bar.measure(coral::ui::Size{ 400.0f, 200.0f }).height, 48.0f);
}

TEST(UiTitleBar, TheMiddleControlShowsTheRestoreGlyphWhenMaximized) {
  const auto font = testFont();
  if (font == nullptr) GTEST_SKIP() << "the UI test font is not available";
  coral::ui::TitleBar bar("Coral Player", font);
  bar.setGlyphs("-", "max", "restore", "x");
  std::vector<std::string> labels;
  const auto collect = [&labels](auto&& self, coral::ui::Layer& layer) -> void {
    if (auto* button = dynamic_cast<coral::ui::Button*>(&layer)) labels.push_back(button->label());
    for (const auto& child : layer.children()) self(self, *child);
  };
  collect(collect, bar);
  ASSERT_EQ(labels.size(), 3U);
  EXPECT_EQ(labels[0], "-");
  EXPECT_EQ(labels[1], "max");
  EXPECT_EQ(labels[2], "x");

  bar.setMaximized(true);
  EXPECT_TRUE(bar.maximized());
  labels.clear();
  collect(collect, bar);
  EXPECT_EQ(labels[1], "restore");
}

TEST(UiTitleBar, TheControlsCarryAccessibleNamesInsteadOfGlyphs) {
  const auto font = testFont();
  if (font == nullptr) GTEST_SKIP() << "the UI test font is not available";
  coral::ui::TitleBar bar("Coral Cut", font);
  EXPECT_EQ(bar.accessibleName(), "Coral Cut");
  EXPECT_EQ(bar.accessibleRole(), coral::ui::AccessibilityRole::Group);

  std::vector<std::string> names;
  const auto collect = [&names](auto&& self, coral::ui::Layer& layer) -> void {
    if (dynamic_cast<coral::ui::Button*>(&layer) != nullptr) names.push_back(layer.accessibleName());
    for (const auto& child : layer.children()) self(self, *child);
  };
  collect(collect, bar);
  ASSERT_EQ(names.size(), 3U);
  EXPECT_EQ(names[0], "Minimize");
  EXPECT_EQ(names[1], "Maximize");
  EXPECT_EQ(names[2], "Close");

  bar.setMaximized(true);
  names.clear();
  collect(collect, bar);
  EXPECT_EQ(names[1], "Restore");

  bar.setTitle("Renamed");
  EXPECT_EQ(bar.accessibleName(), "Renamed");
}

TEST(UiTitleBar, AWindowWithSystemDecorationsDoesNotDrawASecondSetOfButtons) {
  const auto font = testFont();
  if (font == nullptr) GTEST_SKIP() << "the UI test font is not available";
  coral::ui::Window::Options options;
  options.headless = true;
  options.rendererBackend = coral::ui::RendererBackend::Raster;
  options.width = 400;
  options.height = 200;
  auto window = coral::ui::Window::create(options);
  if (window == nullptr) GTEST_SKIP() << "no raster window is available";
  auto bar = std::make_shared<coral::ui::TitleBar>("Title", font);
  window->setRoot(bar);
  window->renderFrame();

  const auto buttonsVisible = [&bar] {
    size_t visible = 0;
    const auto walk = [&visible](auto&& self, coral::ui::Layer& layer) -> void {
      if (dynamic_cast<coral::ui::Button*>(&layer) != nullptr && layer.visible()) ++visible;
      for (const auto& child : layer.children()) self(self, *child);
    };
    walk(walk, *bar);
    return visible;
  };
  // The native frame draws them.
  EXPECT_EQ(buttonsVisible(), 0U);
  window->setDecorations(coral::ui::Window::Decorations::Client);
  window->renderFrame();
  EXPECT_EQ(buttonsVisible(), 3U);
}

} // namespace

TEST(UiTitleBar, MeasuresAFixedChromeHeightAndKeepsItsTitle) {
  const auto font = testFont();
  if (font == nullptr) GTEST_SKIP() << "the UI test font is not available";
  coral::ui::TitleBar bar("Coral Player", font);
  EXPECT_EQ(bar.title(), "Coral Player");
  bar.setTitle("Edited");
  EXPECT_EQ(bar.title(), "Edited");
  const coral::ui::Size size = bar.measure(coral::ui::Size{ 400.0f, 200.0f });
  EXPECT_FLOAT_EQ(size.width, 400.0f);
  EXPECT_GT(size.height, 0.0f);
}

TEST(UiTitleBar, CloseButtonDispatchesItsCallbackThroughAWindow) {
  const auto font = testFont();
  if (font == nullptr) GTEST_SKIP() << "the UI test font is not available";
  coral::ui::Window::Options options;
  options.headless = true;
  options.rendererBackend = coral::ui::RendererBackend::Raster;
  options.width = 400;
  options.height = 200;
  auto window = coral::ui::Window::create(options);
  if (window == nullptr) GTEST_SKIP() << "no raster window is available";
  auto bar = std::make_shared<coral::ui::TitleBar>("Title", font);
  bool closed = false;
  bar->setOnClose([&closed] { closed = true; });
  window->setRoot(bar);
  window->setDecorations(coral::ui::Window::Decorations::Client);
  window->setChromeMetrics({ .titleBarHeight = 40.0f });
  window->renderFrame();
  coral::ui::PointerEvent down;
  down.position = { 380.0f, 20.0f };
  down.button = coral::ui::PointerButton::Primary;
  window->pointerDown(down);
  window->pointerUp(down);
  EXPECT_TRUE(closed);
}

TEST(UiTitleBar, TheEmptyBarDragsTheWindowWhileItsControlsWin) {
  const auto font = testFont();
  if (font == nullptr) GTEST_SKIP() << "the UI test font is not available";
  coral::ui::Window::Options options;
  options.headless = true;
  options.rendererBackend = coral::ui::RendererBackend::Raster;
  options.width = 400;
  options.height = 200;
  options.decorations = coral::ui::Window::Decorations::Client;
  options.chromeMetrics.titleBarHeight = 40.0f;
  options.chromeMetrics.buttonWidth = 46.0f;
  auto window = coral::ui::Window::create(options);
  if (window == nullptr) GTEST_SKIP() << "no raster window is available";

  auto root = std::make_shared<coral::ui::ColorLayer>(coral::ui::Color::MakeRGBA8(12, 12, 14, 255));
  root->setBounds(coral::ui::Rect::MakeWH(400.0f, 200.0f));
  auto bar = std::make_shared<coral::ui::TitleBar>("Title", font);
  bar->setBounds(coral::ui::Rect::MakeWH(400.0f, 40.0f));
  root->addChild(bar);
  window->setRoot(root);
  window->renderFrame();

  // The bar's background and its title are passive: a press there is a native caption drag.
  EXPECT_EQ(window->hitTest(coral::ui::Point{ 200.0f, 20.0f }), coral::ui::WindowHit::Caption);
  EXPECT_EQ(window->hitTest(coral::ui::Point{ 20.0f, 20.0f }), coral::ui::WindowHit::Caption);
  // A control keeps the press, including inside the native button zone it lines up with.
  EXPECT_EQ(window->hitTest(coral::ui::Point{ 380.0f, 20.0f }), coral::ui::WindowHit::Client);
  EXPECT_EQ(window->hitTest(coral::ui::Point{ 280.0f, 20.0f }), coral::ui::WindowHit::Client);
}
