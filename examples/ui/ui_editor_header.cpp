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
 * @file ui_editor_header.cpp
 *
 * A player/editor shell whose title bar is drawn by the application:
 *
 *   [ (o o o)  mark  Coral Cut   File  Edit  View ]     [ Export  Inspector ]
 *   +----------------+--------------------------+---------------+
 *   | media          | preview                  | inspector     |
 *   +----------------+--------------------------+---------------+
 *
 * The window is client-decorated (`Window::Options::decorations`), so the framework stops painting the
 * non-client area and answers the platform hit test from the layer tree: the header's empty area drags
 * the window and resizes it at the edges, the menu buttons and the window controls receive ordinary
 * pointer events, and a right-click on the header opens the window menu. The window controls keep
 * exactly `WindowChromeMetrics::buttonWidth` so they line up with the native zones, and the middle one
 * follows `Window::state()` through `setStateChangedHandler()`.
 *
 * macOS keeps the window server's frame (`Window::decorations()` reports `System` there) and draws
 * the traffic lights itself. The framework applies the macOS equivalent of this caption --
 * full-size content under a transparent titlebar -- so the header still runs to the top edge. The
 * native traffic lights replace the three window-control glyphs, and the app actions (`Export` /
 * `Inspector`) sit in the titlebar band on the right; the framework routes a press on them to the
 * layer tree while the empty band still drags the window, which is the CapCut-style layout.
 *
 * Headless by default so it can run in CI:
 *
 *   ui_editor_header [--out FILE]
 *   ui_editor_header --interactive          # a real window to drag, resize and click
 */

#include <coral/ui/Application.h>
#include <coral/ui/Button.h>
#include <coral/ui/ColorLayer.h>
#include <coral/ui/Flex.h>
#include <coral/ui/Style.h>
#include <coral/ui/TextLayer.h>
#include <coral/ui/Window.h>

#include <coral/graphics/Bitmap.h>
#include <coral/graphics/Data.h>
#include <coral/graphics/Font.h>
#include <coral/graphics/Image.h>
#include <coral/graphics/Typeface.h>

#include <cstdio>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace coral::ui;

bool writePng(const graphics::Bitmap& bitmap, const std::string& path) {
  if (bitmap.isEmpty()) return false;
  std::string error;
  const graphics::Data encoded = graphics::Image::fromBitmap(bitmap).encode(
    graphics::ImageFormat::PNG, 100, &error);
  if (encoded.size() == 0) {
    std::fprintf(stderr, "could not encode the UI frame: %s\n", error.c_str());
    return false;
  }
  std::ofstream stream(path, std::ios::binary);
  stream.write(reinterpret_cast<const char*>(encoded.bytes()),
    static_cast<std::streamsize>(encoded.size()));
  return stream.good();
}

/** Fixed main-axis size, no shrink: the geometry a caption control needs. */
void setFixedWidth(Layer& layer, const float width) {
  LayoutParams params;
  params.basis = width;
  params.minWidth = width;
  params.shrink = 0.0f;
  layer.setLayoutParams(params);
}

void setFixedWidthAndHeight(Layer& layer, const float width, const float height) {
  LayoutParams params;
  params.basis = width;
  params.minWidth = width;
  params.shrink = 0.0f;
  params.minHeight = height;
  params.alignSelf = AlignSelf::Stretch;
  layer.setLayoutParams(params);
}

std::shared_ptr<Button> makeButton(const std::shared_ptr<const Font>& font, std::string label,
  std::string accessibleName, std::function<void()> onClick) {
  auto button = std::make_shared<Button>(std::move(label), font);
  button->setAccessibleRole(AccessibilityRole::Button);
  if (!accessibleName.empty()) button->setAccessibleName(std::move(accessibleName));
  if (onClick) button->setOnClick(std::move(onClick));
  return button;
}

std::shared_ptr<Flex> makeRow(const float gap) {
  auto row = std::make_shared<Flex>(Axis::Row);
  row->setGap(gap);
  row->setCrossAlign(Align::Center);
  return row;
}

std::shared_ptr<TextLayer> makeText(const std::shared_ptr<const Font>& font, std::string text,
  const Color color) {
  auto layer = std::make_shared<TextLayer>(std::move(text), font, color);
  layer->setWrapWidth(10000.0f);
  return layer;
}

} // namespace anonymous

int main(int argc, char** argv) {
  std::string output = "ui_editor_header.png";
  bool interactive = false;
  for (int i = 1; i < argc; ++i) {
    const std::string argument = argv[i];
    if (argument == "--out" && i + 1 < argc) {
      output = argv[++i];
    }
    else if (argument == "--interactive") {
      interactive = true;
    }
    else if (argument == "--help") {
      std::printf("usage: ui_editor_header [--out FILE] [--interactive]\n");
      return 0;
    }
  }

  const std::string fontPath = std::string(CORAL_ASSETS_DIR) + "/fonts/NotoSansSC-Regular.otf";
  const auto typeface = graphics::Typeface::fromFile(fontPath);
  if (typeface == nullptr) {
    std::fprintf(stderr, "could not load the reference font %s\n", fontPath.c_str());
    return 1;
  }
  const auto font = graphics::Font::create(typeface, 14.0f);
  const auto titleFont = graphics::Font::create(typeface, 15.0f);
  if (font == nullptr || titleFont == nullptr) return 1;

  auto application = Application::create();

  constexpr float kHeaderHeight = 48.0f;
  constexpr float kButtonWidth = 46.0f;

  Window::Options options;
  options.headless = !interactive;
  options.width = 1280;
  options.height = 800;
  options.title = "Coral Cut";
  // Ask for a client-drawn caption. On macOS this becomes the platform equivalent: full-size
  // content under a transparent titlebar with the native traffic lights kept.
  options.decorations = Window::Decorations::Client;
  options.chromeMetrics.titleBarHeight = kHeaderHeight;
  options.chromeMetrics.resizeBorder = 6.0f;
  options.chromeMetrics.buttonWidth = kButtonWidth;
  auto window = application->createWindow(options);
  if (window == nullptr) {
    std::fprintf(stderr, "could not create the window\n");
    return 1;
  }

  const Color textColor = Color::MakeRGBA8(232, 236, 244, 255);
  const Color mutedText = Color::MakeRGBA8(148, 156, 168, 255);
  const Color headerColor = Color::MakeRGBA8(18, 18, 21, 255);
  const Color panelColor = Color::MakeRGBA8(24, 25, 28, 255);
  const Color previewColor = Color::MakeRGBA8(10, 10, 12, 255);

  // A platform that keeps its own frame (macOS) draws the window controls itself, so the example
  // leaves the window-control glyphs to the native traffic lights but keeps its own toolbar of
  // application actions in the titlebar band on the right. Empty header background still drags the
  // window; the framework routes clicks on the controls in the band to the layer tree. On
  // Windows/Linux the header owns the whole caption and the three window controls sit at its right
  // edge, lined up with the native button zones.
  const bool nativeWindowButtons = window->decorations() == Window::Decorations::System;
  const Insets safeArea = window->safeAreaInsets();
  const float leadingInset = nativeWindowButtons ? safeArea.left : 0.0f;

  /** Caption controls that get the flat colours once the window theme has been applied. */
  std::vector<std::shared_ptr<Button>> flatButtons;

  // ---- header ------------------------------------------------------------------------------------
  auto header = std::make_shared<Flex>(Axis::Row);
  // The leading inset clears the traffic lights on macOS; on the other platforms it is zero. The
  // trailing padding gives the app actions a margin when the native frame draws the window buttons;
  // with client-drawn buttons the controls fill the edge so they line up with the native button
  // zones.
  header->setPadding({ 12.0f + leadingInset, 0.0f, nativeWindowButtons ? 12.0f : 0.0f, 0.0f });
  header->setCrossAlign(Align::Center);
  header->setJustify(Justify::SpaceBetween);
  header->setBackgroundColor(headerColor);
  LayoutParams headerParams;
  headerParams.minHeight = kHeaderHeight;
  headerParams.basis = kHeaderHeight;
  headerParams.shrink = 0.0f;
  header->setLayoutParams(headerParams);

  auto identity = makeRow(10.0f);
  auto mark = std::make_shared<ColorLayer>(Color::MakeRGBA8(64, 132, 255, 255));
  LayoutParams markParams;
  markParams.basis = 24.0f;
  markParams.minWidth = 24.0f;
  markParams.minHeight = 24.0f;
  mark->setLayoutParams(markParams);
  identity->addChild(mark);
  identity->addChild(makeText(titleFont, "Coral Cut", textColor));
  for (const char* menu : { "File", "Edit", "View" }) {
    auto item = makeButton(font, menu, std::string(menu) + " menu", [] {});
    flatButtons.push_back(item);
    identity->addChild(item);
  }
  header->addChild(identity);

  // App actions live in the titlebar band on every platform. On macOS this is the CapCut-style
  // row on the right: the framework routes the press to these buttons even though the native
  // titlebar owns the band.
  auto trailing = makeRow(0.0f);
  trailing->setCrossAlign(Align::Center);
  auto exportButton = makeButton(font, "Export", "Export", [] {});
  auto inspectorButton = makeButton(font, "Inspector", "Toggle inspector", [] {});
  for (const auto& action : { exportButton, inspectorButton }) {
    setFixedWidthAndHeight(*action, 72.0f, 30.0f);
    flatButtons.push_back(action);
    trailing->addChild(action);
  }

  // Where the platform draws its own window buttons (macOS traffic lights), the caption leaves the
  // three glyph controls to it; a press on the empty header background is still a native drag.
  auto controls = makeRow(0.0f);
  controls->setCrossAlign(Align::Stretch);
  auto minimize = makeButton(font, "-", "Minimize window",
    [window] { window->minimize(); });
  auto maximize = makeButton(font, "[]", "Maximize window",
    [window] { window->maximize(); });
  auto close = makeButton(font, "x", "Close window",
    [window] { window->requestClose(); });
  close->setColors(Color::MakeRGBA8(0, 0, 0, 0), textColor);
  if (!nativeWindowButtons) {
    auto spacer = std::make_shared<Flex>(Axis::Row);
    setFixedWidth(*spacer, 8.0f);
    trailing->addChild(spacer);
    for (const auto& control : { minimize, maximize, close }) {
      setFixedWidthAndHeight(*control, kButtonWidth, kHeaderHeight);
      flatButtons.push_back(control);
      controls->addChild(control);
    }
    trailing->addChild(controls);
  }
  header->addChild(trailing);

  // ---- content -----------------------------------------------------------------------------------
  auto content = std::make_shared<Flex>(Axis::Row);
  content->setCrossAlign(Align::Stretch);
  LayoutParams contentParams;
  contentParams.grow = 1.0f;
  content->setLayoutParams(contentParams);

  auto sidebar = std::make_shared<Flex>(Axis::Column);
  sidebar->setPadding({ 12.0f, 12.0f, 12.0f, 12.0f });
  sidebar->setGap(8.0f);
  sidebar->setBackgroundColor(panelColor);
  setFixedWidth(*sidebar, 260.0f);
  sidebar->addChild(makeText(font, "Media", textColor));
  sidebar->addChild(makeText(font, "clip_01.mp4", mutedText));
  sidebar->addChild(makeText(font, "clip_02.mp4", mutedText));
  content->addChild(sidebar);

  auto preview = std::make_shared<Flex>(Axis::Column);
  preview->setJustify(Justify::Center);
  preview->setCrossAlign(Align::Center);
  preview->setBackgroundColor(previewColor);
  LayoutParams previewParams;
  previewParams.grow = 1.0f;
  preview->setLayoutParams(previewParams);
  preview->addChild(makeText(font, "Preview", mutedText));
  content->addChild(preview);

  auto inspector = std::make_shared<Flex>(Axis::Column);
  inspector->setPadding({ 12.0f, 12.0f, 12.0f, 12.0f });
  inspector->setGap(6.0f);
  inspector->setBackgroundColor(panelColor);
  setFixedWidth(*inspector, 280.0f);
  inspector->addChild(makeText(font, "Inspector", textColor));
  inspector->addChild(makeText(font, "Duration  00:00:12", mutedText));
  inspector->addChild(makeText(font, "Codec     H.264", mutedText));
  content->addChild(inspector);

  auto root = std::make_shared<Flex>(Axis::Column);
  root->setCrossAlign(Align::Stretch);
  root->setBackgroundColor(Color::MakeRGBA8(14, 14, 16, 255));
  root->addChild(header);
  root->addChild(content);
  window->setRoot(root);

  // A caption control is flat until it is hovered: the theme's button colours (a filled, bordered
  // rectangle) are wrong for a title bar, so the example installs two named styles and every caption
  // control names one. `Button` still owns the click, the hover/press state and the accessible name.
  auto sheet = std::make_shared<StyleSheet>();
  Style flat;
  flat.base.background = Color::MakeRGBA8(0, 0, 0, 0);
  flat.base.border = Color::MakeRGBA8(0, 0, 0, 0);
  flat.base.foreground = textColor;
  flat.base.radius = 0.0f;
  flat.base.padding = Insets{ 0.0f, 0.0f, 0.0f, 0.0f };
  flat.variant(stateFlag(ControlState::Hovered),
    StylePatch{ .background = Color::MakeRGBA8(255, 255, 255, 24) });
  flat.variant(stateFlag(ControlState::Pressed),
    StylePatch{ .background = Color::MakeRGBA8(255, 255, 255, 40) });
  sheet->set("caption", flat);

  Style closeStyle = flat;
  closeStyle.variant(stateFlag(ControlState::Hovered),
    StylePatch{ .background = Color::MakeRGBA8(196, 43, 28, 255) });
  closeStyle.variant(stateFlag(ControlState::Pressed),
    StylePatch{ .background = Color::MakeRGBA8(160, 30, 20, 255) });
  sheet->set("caption.close", closeStyle);

  window->setStyleSheet(sheet);
  for (const auto& button : flatButtons) button->setStyleName("caption");
  close->setStyleName("caption.close");

  // ---- caption state -----------------------------------------------------------------------------
  // M2: the middle control follows the state the window reports -- a double-click on the caption, the
  // native maximize button and the click below all end up here. The click handler asks the state, so
  // one callback toggles both ways.
  maximize->setOnClick([window] {
    if (window->state() == Window::State::Maximized) {
      window->restore();
    }
    else {
      window->maximize();
    }
  });
  window->setStateChangedHandler([maximize](const Window::State state) {
    const bool maximized = state == Window::State::Maximized;
    maximize->setLabel(maximized ? "[ ]" : "[]");
    maximize->setAccessibleName(maximized ? "Restore window" : "Maximize window");
  });

  if (interactive) {
    return application->run();
  }

  if (!window->renderFrame()) {
    std::fprintf(stderr, "the frame could not be rendered\n");
    return 1;
  }
  graphics::Bitmap bitmap;
  window->snapshot(&bitmap);
  if (!writePng(bitmap, output)) {
    std::fprintf(stderr, "could not write %s\n", output.c_str());
    return 1;
  }
  std::printf("wrote %s\n", output.c_str());
  return 0;
}
