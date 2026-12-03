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
 * @file ui_demo.cpp
 *
 * The native-window acceptance app and cross-platform control gallery. It is deliberately built
 * only from the public `ui` layer primitives -- no editor code -- so it doubles as the manual smoke
 * test for the window, layout, input, accessibility, IME and present path.
 */

#include <coral/ui/Avatar.h>
#include <coral/ui/AvatarGroup.h>
#include <coral/ui/Badge.h>
#include <coral/ui/Banner.h>
#include <coral/ui/Breadcrumb.h>
#include <coral/ui/Button.h>
#include <coral/ui/Card.h>
#include <coral/ui/CheckBoxGroup.h>
#include <coral/ui/Chip.h>
#include <coral/ui/ComboBox.h>
#include <coral/ui/DateTimeField.h>
#include <coral/ui/DateField.h>
#include <coral/ui/DateRangeField.h>
#include <coral/ui/DropZone.h>
#include <coral/ui/EmptyState.h>
#include <coral/ui/Expander.h>
#include <coral/ui/Flex.h>
#include <coral/ui/FormField.h>
#include <coral/ui/ProgressBar.h>
#include <coral/ui/Pagination.h>
#include <coral/ui/PasswordField.h>
#include <coral/ui/ProgressRing.h>
#include <coral/ui/PropertyRow.h>
#include <coral/ui/RadioGroup.h>
#include <coral/ui/RangeSlider.h>
#include <coral/ui/Rating.h>
#include <coral/ui/SearchField.h>
#include <coral/ui/Kbd.h>
#include <coral/ui/Link.h>
#include <coral/ui/Meter.h>
#include <coral/ui/MultiSelect.h>
#include <coral/ui/SectionHeader.h>
#include <coral/ui/Select.h>
#include <coral/ui/Stat.h>
#include <coral/ui/StatusBar.h>
#include <coral/ui/StatusIndicator.h>
#include <coral/ui/Spinner.h>
#include <coral/ui/SplitButton.h>
#include <coral/ui/Stepper.h>
#include <coral/ui/TimeField.h>
#include <coral/ui/TimeRangeField.h>
#include <coral/ui/ToastStack.h>
#include <coral/ui/Toolbar.h>
#include <coral/ui/Toggle.h>
#include <coral/ui/ToggleButton.h>
#include <coral/ui/ToggleGroup.h>
#include <coral/ui/ColorPanel.h>
#include <coral/ui/ColorPicker.h>
#include <coral/ui/Popup.h>
#include <coral/ui/Command.h>
#include <coral/ui/Application.h>
#include <coral/ui/ColorLayer.h>
#include <coral/ui/Dialog.h>
#include <coral/ui/FileDialog.h>
#include <coral/ui/FontPanel.h>
#include <coral/ui/Notification.h>
#include <coral/ui/ScreenCapture.h>
#include <coral/ui/SecurityScopedBookmark.h>
#include <coral/ui/TagList.h>
#include <coral/ui/TagInput.h>
#include <coral/ui/TextInput.h>
#include <coral/ui/TextLayer.h>
#include <coral/ui/Theme.h>

#include "gallery_sections.h"

#include <coral/ui/Window.h>
#include <coral/ui/TrayIcon.h>
#include <coral/ui/platform/Backdrop.h>
#include <coral/ui/platform/NativeMenuBar.h>
#include <coral/ui/platform/Taskbar.h>
#include <coral/ui/platform/WindowCapture.h>

#include <coral/graphics/Data.h>
#include <coral/graphics/Font.h>
#include <coral/graphics/Bitmap.h>
#include <coral/graphics/Image.h>
#include <coral/graphics/Paint.h>
#include <coral/graphics/Typeface.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace {

using namespace coral::ui;

std::string fontPath() {
#if defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string executable(size, '\0');
  if (_NSGetExecutablePath(executable.data(), &size) == 0) {
    const std::filesystem::path bundleFont =
      std::filesystem::path(executable.c_str()).parent_path().parent_path() /
      "Resources" / "fonts" / "NotoSansSC-Regular.otf";
    if (std::filesystem::exists(bundleFont)) return bundleFont.string();
  }
#endif
  return std::string(CORAL_ASSETS_DIR) + "/fonts/NotoSansSC-Regular.otf";
}

/** Keeps the fixed gallery page below the macOS titlebar/toolbar safe area. */
class GalleryPage final : public Layer {
 public:
  GalleryPage(Window* window, bool fullSize)
      : mWindow(window), mFullSize(fullSize) {}

  void layout() override {
    if (mWindow != nullptr) {
      const bool fullscreen = mWindow->isFullscreen();
      setTranslation({ 0.0f, (mFullSize || fullscreen) ? mWindow->safeAreaInsets().top : 0.0f });
    }
    Layer::layout();
  }

 private:
  Window* mWindow = nullptr;
  bool mFullSize = false;
};

/**
 * Keeps the gallery page at the window's logical size.
 *
 * The page has explicit bounds rather than layout parameters, so it does not follow the root when
 * the window is resized. That matters on a scaled display: the window is 1600x1200 device pixels
 * at 200%, while the page lays out at 800x600 logical units. Without this, a resize leaves the page
 * at its old size and the renderer draws it into one corner of the larger target.
 */
class PageRoot final : public Layer {
 public:
  explicit PageRoot(std::shared_ptr<Layer> page) : mPage(std::move(page)) {}

  void layout() override {
    if (mPage != nullptr) {
      const Rect area = bounds();
      mPage->setBounds(Rect::MakeWH(area.getWidth(), area.getHeight()));
      mPage->measure(Size{ area.getWidth(), area.getHeight() });
      mPage->layout();
    }
  }

 private:
  std::shared_ptr<Layer> mPage;
};

std::shared_ptr<const graphics::Image> galleryIcon() {
  graphics::Bitmap bitmap = graphics::Bitmap::allocate(16, 16);
  graphics::Pixmap pixels = bitmap.lockPixels();
  for (int y = 0; y < 16; ++y) {
    for (int x = 0; x < 16; ++x) {
      const float dx = static_cast<float>(x) - 7.5f;
      const float dy = static_cast<float>(y) - 7.5f;
      if (dx * dx + dy * dy <= 7.0f * 7.0f) {
        pixels.setPixelARGB32(x, y, 0xFFFFFFFFu);
      }
    }
  }
  return std::make_shared<const graphics::Image>(graphics::Image::fromBitmap(bitmap));
}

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
  if (!stream.is_open()) return false;
  stream.write(reinterpret_cast<const char*>(encoded.bytes()),
    static_cast<std::streamsize>(encoded.size()));
  return stream.good();
}

} // namespace anonymous

const char* platformName(coral::ui::Window::NativePlatform platform);

int main(int argc, char** argv) {
  bool headless = false;
  int frames = 0;
  std::string output;
  int width = 960;
  int height = 700;
  Window::NativePlatform platform = Window::NativePlatform::Auto;
  float uiScale = 0.0f;
  bool focusInput = false;
  bool acceptance = false;
  bool fullSizeContentView = false;
  bool threadedHost = false;
  bool showToolbar = false;
  bool nativeDisabled = false;
  bool imeDemo = false;
  std::string themeName = "dark";
  std::string colorSpaceName = "srgb";
  bool bookmarkSmoke = false;
  bool bookmarkPanel = false;
  bool platformServices = false;
  bool sheetDemo = false;
  bool nestedSheetDemo = false;
  bool documentDemo = false;
  int gallerySection = 0;
  std::string galleryControl;
  float clickX = -1.0f;
  float clickY = -1.0f;
  bool dragScroll = false;
  bool clickTwice = false;
  bool dragRow = false;
  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    const auto next = [&]() -> std::string { return index + 1 < argc ? argv[++index] : std::string(); };
    if (argument == "--headless") {
      headless = true;
    } else if (argument == "--frames") {
      // `--frames 0` is the interactive mode: run until the window closes. Only a negative value is
      // meaningless here.
      frames = std::max(0, std::atoi(next().c_str()));
    } else if (argument == "--out") {
      output = next();
    } else if (argument == "--width") {
      width = std::max(320, std::atoi(next().c_str()));
    } else if (argument == "--height") {
      height = std::max(240, std::atoi(next().c_str()));
    } else if (argument == "--platform") {
      const std::string value = next();
      platform = value == "wayland" ? Window::NativePlatform::Wayland
        : (value == "x11" ? Window::NativePlatform::X11
        : (value == "cocoa" ? Window::NativePlatform::Cocoa : Window::NativePlatform::Auto));
    } else if (argument == "--toolbar") {
      showToolbar = true;
    } else if (argument == "--native-disabled") {
      nativeDisabled = true;
    } else if (argument == "--ime-demo") {
      imeDemo = true;
    } else if (argument == "--focus-input") {
      focusInput = true;
    } else if (argument == "--acceptance") {
      acceptance = true;
    } else if (argument == "--bookmark-smoke") {
      bookmarkSmoke = true;
    } else if (argument == "--bookmark-panel") {
      bookmarkPanel = true;
    } else if (argument == "--platform-services") {
      platformServices = true;
    } else if (argument == "--sheet-demo") {
      sheetDemo = true;
    } else if (argument == "--nested-sheet-demo") {
      sheetDemo = true;
      nestedSheetDemo = true;
    } else if (argument == "--document-demo") {
      documentDemo = true;
    } else if (argument == "--full-size") {
      fullSizeContentView = true;
    } else if (argument == "--render-host") {
      const std::string value = next();
      threadedHost = value == "render-thread" || value == "threaded";
    } else if (argument == "--scale") {
      uiScale = std::max(0.0f, static_cast<float>(std::atof(next().c_str())));
    } else if (argument == "--section") {
      gallerySection = std::max(0, std::atoi(next().c_str()));
    } else if (argument == "--click-x") {
      clickX = static_cast<float>(std::atof(next().c_str()));
    } else if (argument == "--click-y") {
      clickY = static_cast<float>(std::atof(next().c_str()));
    } else if (argument == "--drag-scroll") {
      dragScroll = true;
    } else if (argument == "--click-twice") {
      clickTwice = true;
    } else if (argument == "--drag-row") {
      dragRow = true;
    } else if (argument == "--control") {
      galleryControl = next();
    } else if (argument == "--theme") {
      themeName = next();
    } else if (argument == "--color-space") {
      colorSpaceName = next();
    } else if (argument == "--help") {
      std::printf("usage: ui_demo [--headless] [--frames N] [--out FILE] [--width W] [--height H] "
        "[--platform auto|cocoa|x11|wayland] [--render-host same-thread|render-thread] "
        "[--scale S] [--theme dark|light] [--color-space srgb|p3|linear-p3|hdr10] "
        "[--focus-input] [--toolbar] [--native-disabled] [--ime-demo] [--acceptance] [--full-size] "
        "[--platform-services] [--sheet-demo] [--nested-sheet-demo] [--document-demo] "
        "[--bookmark-smoke] [--bookmark-panel] [--section N] [--control NAME]\n");
      return 0;
    }
  }

  if (bookmarkPanel) {
    FileDialogOptions dialog;
    dialog.title = "Choose a file for the bookmark smoke";
    const FileDialogResult picked = showFileDialog(FileDialogKind::OpenFile, dialog);
    if (!picked.accepted || picked.paths.empty()) {
      std::fprintf(stderr, "bookmark-panel: cancelled\n");
      return 2;
    }
    std::string error;
    const auto bookmark = coral::ui::createSecurityScopedBookmark(picked.paths.front(), &error);
    if (!bookmark.has_value()) {
      std::fprintf(stderr, "bookmark-panel create failed: %s\n", error.c_str());
      return 1;
    }
    auto access = coral::ui::SecurityScopedAccess::fromBookmark(*bookmark, &error);
    if (!access.has_value() || !access->valid() || !access->startAccessing()) {
      std::fprintf(stderr, "bookmark-panel resolve/start failed: %s\n", error.c_str());
      return 1;
    }
    std::ifstream input(access->path(), std::ios::binary);
    const bool readable = input.good();
    access->stopAccessing();
    if (!readable) {
      std::fprintf(stderr, "bookmark-panel file was not readable\n");
      return 1;
    }
    std::printf("bookmark-panel=ok path=%s\n", access->path().c_str());
    return 0;
  }

  if (bookmarkSmoke) {
    const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "coral-bookmark-smoke.txt";
    {
      std::ofstream file(path);
      file << "coral bookmark smoke";
    }
    std::string error;
    const auto bookmark = coral::ui::createSecurityScopedBookmark(path.string(), &error);
    if (!bookmark.has_value()) {
      std::fprintf(stderr, "bookmark create failed: %s\n", error.c_str());
      return 1;
    }
    auto access = coral::ui::SecurityScopedAccess::fromBookmark(*bookmark, &error);
    if (!access.has_value() || !access->valid() || !access->startAccessing()) {
      std::fprintf(stderr, "bookmark resolve/start failed: %s\n", error.c_str());
      return 1;
    }
    std::ifstream input(access->path());
    std::string content;
    std::getline(input, content);
    access->stopAccessing();
    std::filesystem::remove(path);
    if (content != "coral bookmark smoke") {
      std::fprintf(stderr, "bookmark read mismatch: %s\n", content.c_str());
      return 1;
    }
    std::printf("bookmark-smoke=ok path=%s\n", access->path().c_str());
    return 0;
  }

  Window::Options options;
  options.width = width;
  options.height = height;
  options.headless = headless;
  options.title = "CoralUI control gallery";
  options.platform = platform;
  options.uiScale = uiScale;
  options.renderHost = threadedHost ? RenderHostKind::RenderThread : RenderHostKind::SameThread;
  options.fullSizeContentView = fullSizeContentView;
  if (colorSpaceName == "p3" || colorSpaceName == "display-p3") {
    options.outputColorSpace = OutputColorSpace::DisplayP3;
  } else if (colorSpaceName == "linear-p3" || colorSpaceName == "edr") {
    options.outputColorSpace = OutputColorSpace::ExtendedLinearP3;
  } else if (colorSpaceName == "hdr10" || colorSpaceName == "pq") {
    options.outputColorSpace = OutputColorSpace::Hdr10Pq;
  }
  options.frameLimit = headless && frames == 0 ? 1 : frames;
  auto window = Window::create(options);
  if (window == nullptr) {
    std::fprintf(stderr, "the UI window could not be created: %s\n",
      Window::lastCreationError().c_str());
    return 1;
  }

  std::unique_ptr<TrayIcon> trayIcon;
  if (platformServices) {
    trayIcon = TrayIcon::create("", "CoralUI platform services acceptance");
    if (trayIcon != nullptr) {
      std::vector<TrayMenuItem> items{
        TrayMenuItem{ 1, "Open", false, true, false },
        TrayMenuItem{ 0, "", true, true, false },
        TrayMenuItem{ 2, "Quit", false, true, false },
      };
      trayIcon->setMenu(std::move(items), [raw = window.get()](uint32_t id) {
        if (id == 2) raw->requestClose();
      });
    }
    if (auto* taskbar = window->extension<platform::Taskbar>()) {
      taskbar->setProgress(Window::TaskbarProgressState::Normal, 0.4f);
    }
    if (auto* menuBar = window->extension<platform::NativeMenuBar>()) {
      Window::NativeMenuItem acceptance;
      acceptance.id = "coral.acceptance";
      acceptance.title = "Acceptance";
      Window::NativeMenuItem reload;
      reload.id = "coral.acceptance.reload";
      reload.title = "Reload gallery";
      reload.shortcut = "Cmd+Shift+R";
      acceptance.children.push_back(reload);
      menuBar->setMenuBar({ acceptance }, [](std::string_view) {});
    }
  }

  // Keep --width/--height in logical units on every platform. Win32 and X11 interpret
  // Options::width as device pixels, so on a 150% display a 960x700 request would give the
  // fixed-size gallery a 640x467 logical viewport and clip its right-hand column; macOS points
  // already are logical units. The effective scale is only known after creation, so resize once
  // here and size the page from the window's logical geometry below.
  const float windowScale = window->uiScale() > 0.0f ? window->uiScale() : 1.0f;
  if (!headless && windowScale != 1.0f) {
    const int scaledWidth = static_cast<int>(std::lround(static_cast<float>(width) * windowScale));
    const int scaledHeight = static_cast<int>(std::lround(static_cast<float>(height) * windowScale));
    if (scaledWidth != window->width() || scaledHeight != window->height()) {
      (void)window->resize(scaledWidth, scaledHeight);
    }
  }

  if (showToolbar) {
    window->setToolbarStyle(Window::ToolbarStyle::Unified);
    std::vector<Window::ToolbarItem> items{
      { "com.coral.gallery.new", "New", "plus", "New item" },
      { "com.coral.gallery.open", "Open", "folder", "Open item" },
      { "com.coral.gallery.sep", "", "", "", nullptr, false, true },
      { "com.coral.gallery.flex", "", "", "", nullptr, true, false },
      { "com.coral.gallery.refresh", "Refresh", "arrow.clockwise", "Refresh" },
      { "com.coral.gallery.more", "More", "ellipsis.circle", "More" },
    };
    for (int index = 0; index < 12; ++index) {
      items.push_back({ "com.coral.gallery.extra" + std::to_string(index),
        "Action " + std::to_string(index), "circle", "Overflow acceptance item" });
    }
    window->setToolbarItems(std::move(items));
  }

  // Esc and Cmd+W close the demo on every platform. The focused control gets the key first, so a
  // text field can consume Esc to cancel its composition without the window disappearing.
  window->commands().bind(Shortcut{ Key::Escape, false, false, false, false }, "window.close",
    [w = window.get()] { w->requestClose(); });
  window->commands().bindAlias(Shortcut::command(Key::W), "window.close");

  // Manual acceptance shortcuts for the macOS platform services. Cmd+Shift+M/F/P/N/C/G/S/K.
  const auto setBackdrop = [](Window& target, const Window::Backdrop backdrop) {
    if (auto* capability = target.extension<platform::Backdrop>()) {
      capability->setBackdrop(backdrop);
    }
  };
  bool acceptanceMaterial = false;
  bool acceptanceFocusRing = false;
  window->commands().bind(Shortcut{ Key::M, false, true, false, true }, "acceptance.material",
    [w = window.get(), &acceptanceMaterial, setBackdrop] {
      acceptanceMaterial = !acceptanceMaterial;
      setBackdrop(*w, acceptanceMaterial ? Window::Backdrop::Sidebar : Window::Backdrop::None);
    });
  window->commands().bind(Shortcut{ Key::F, false, true, false, true }, "acceptance.focus-ring",
    [w = window.get(), &acceptanceFocusRing] {
      acceptanceFocusRing = !acceptanceFocusRing;
      w->setContentFocusRingEnabled(acceptanceFocusRing);
    });
  window->commands().bind(Shortcut{ Key::P, false, true, false, true }, "acceptance.print",
    [w = window.get()] { std::printf("printWindow=%d\n", w->printWindow() ? 1 : 0); });
  window->commands().bind(Shortcut{ Key::N, false, true, false, true }, "acceptance.notify",
    [w = window.get()] {
      coral::ui::requestNotificationAuthorization(
        [w](const coral::ui::NotificationAuthorization status) {
          std::printf("notification-authorization=%d\n", static_cast<int>(status));
          if (status == coral::ui::NotificationAuthorization::Authorized ||
              status == coral::ui::NotificationAuthorization::Provisional) {
            std::printf("postUserNotification=%d\n",
              coral::ui::postUserNotification("Coral UI", "Manual acceptance notification") ? 1 : 0);
          }
          (void)w;
        });
    });
  window->commands().bind(Shortcut{ Key::C, false, true, false, true }, "acceptance.capture",
    [w = window.get()] {
      graphics::Bitmap bitmap;
      auto* capture = w->extension<platform::WindowCapture>();
      std::printf("captureWindow=%d %dx%d\n", capture != nullptr && capture->capture(&bitmap) ? 1 : 0,
        bitmap.width(), bitmap.height());
    });
  window->commands().bind(Shortcut{ Key::G, false, true, false, true }, "acceptance.font-panel",
    [] {
      (void)coral::ui::showFontPanel([](std::shared_ptr<const graphics::Font> font) {
        if (font != nullptr) {
          std::printf("font-panel: face=%s size=%.1f\n",
            font->typeface()->faceName().c_str(), static_cast<double>(font->size()));
        }
      });
    });
  window->commands().bind(Shortcut{ Key::D, false, true, false, true }, "acceptance.stats",
    [w = window.get()] {
      const coral::ui::FrameStatistics stats = w->frameStatistics();
      std::printf("display: colorSpace=%d hdr=%d headroom=%.2f wideColor=%d refresh=%.1f\n",
        static_cast<int>(w->outputColorSpace()), stats.hdrOutput ? 1 : 0,
        static_cast<double>(w->displayHeadroom()), w->supportsWideColor() ? 1 : 0,
        static_cast<double>(stats.refreshHertz));
    });
  window->commands().bind(Shortcut{ Key::S, false, true, false, true }, "acceptance.share",
    [w = window.get()] { w->showShareSheet("Coral UI manual acceptance"); });
  window->commands().bind(Shortcut{ Key::K, false, true, false, true }, "acceptance.color-panel",
    [raw = window.get()] {
      // Keep the shortcut panel inside CoralUI's layer tree. AppKit's shared NSColorPanel is its own
      // window and does not follow the gallery's uiScale, which made its controls look half-sized on
      // a scaled display.
      auto picker = std::make_shared<coral::ui::ColorPicker>();
      picker->setMode(coral::ui::ColorPickerMode::Hsv);
      picker->setColor(graphics::Color::MakeRGBA8(86, 156, 255, 255));
      picker->setOnChanged([](const graphics::Color color) {
        std::printf("color-panel: %.3f %.3f %.3f %.3f\n",
          static_cast<double>(color.red), static_cast<double>(color.green),
          static_cast<double>(color.blue), static_cast<double>(color.alpha));
      });
      auto popup = std::make_shared<coral::ui::Popup>(picker);
      if (raw->root() != nullptr) {
        raw->root()->addChild(popup);
        popup->showAt(coral::ui::Point{ 260.0f, 220.0f });
      }
    });

  const auto typeface = graphics::Typeface::fromFile(fontPath());
  Theme theme = themeName == "light" ? Theme::light() : Theme::dark();
  if (typeface != nullptr) {
    theme.body = graphics::Font::create(typeface, 14.0f);
    theme.title = graphics::Font::create(typeface, 24.0f);
  }
  window->setTheme(theme);
  if (acceptance) {
    Theme translucent = theme;
    translucent.background = Color::MakeRGBA8(0, 0, 0, 0);
    window->setTheme(translucent);
    window->setClearColor(Color::MakeRGBA8(0, 0, 0, 0));
    setBackdrop(*window, Window::Backdrop::Sidebar);
    window->setContentFocusRingEnabled(true);
  }

  std::shared_ptr<TextInput> inputField;
  auto page = std::make_shared<GalleryPage>(window.get(), fullSizeContentView);
  auto root = std::make_shared<PageRoot>(page);
  if (acceptance) root->setBackgroundColor(Color::MakeRGBA8(0, 0, 0, 0));
  else root->setBackgroundColorRole(ThemeColorRole::Background);
  // The layer tree lays out at width()/uiScale() logical units on every platform.
  page->setBounds(Rect::MakeWH(static_cast<float>(window->width()) / windowScale,
    static_cast<float>(window->height()) / windowScale));
  window->setSafeAreaChangedHandler([page](const Insets insets) {
    page->setTranslation({ 0.0f, insets.top });
  });
  root->addChild(page);
  buildSectionedGallery(page, theme, nativeDisabled, inputField, gallerySection,
    galleryControl);

  window->setRoot(root);
  if (sheetDemo) {
    Window::Options sheetOptions;
    sheetOptions.headless = false;
    sheetOptions.width = 360;
    sheetOptions.height = 240;
    sheetOptions.title = "Sheet acceptance";
    std::shared_ptr<Window> sheet(Window::create(sheetOptions).release());
    if (sheet != nullptr) {
      sheet->setTheme(theme);
      auto dialog = std::make_shared<Dialog>("Sheet acceptance", theme.body);
      dialog->setMessage("A native AppKit sheet attached to the gallery window.");
      dialog->setDimmed(false);
      dialog->setFillsBounds(true);
      dialog->setBounds(Rect::MakeWH(
        static_cast<float>(sheet->width()) / std::max(1.0f, sheet->uiScale()),
        static_cast<float>(sheet->height()) / std::max(1.0f, sheet->uiScale())));
      dialog->addButton("Cancel", {});
      dialog->addButton("Accept", {});
      dialog->setDefaultButton(1);
      dialog->setOnResult([raw = sheet.get()](int result) {
        raw->dismissSheet(result == 1
          ? static_cast<int>(SheetResult::Accepted)
          : static_cast<int>(SheetResult::Cancelled));
      });
      dialog->show();
      sheet->setRoot(dialog);
      std::printf("sheet-present=%d\n", window->presentAsSheet(sheet, [](int result) {
        std::printf("sheet-result=%d\n", result);
      }) ? 1 : 0);
      if (nestedSheetDemo) {
        Window::Options nestedOptions;
        nestedOptions.headless = false;
        nestedOptions.width = 300;
        nestedOptions.height = 180;
        nestedOptions.title = "Nested sheet";
        std::shared_ptr<Window> nested(Window::create(nestedOptions).release());
        if (nested != nullptr) {
          nested->setTheme(theme);
          auto nestedDialog = std::make_shared<Dialog>("Nested sheet", theme.body);
          nestedDialog->setMessage("A nested sheet owned by the first sheet.");
          nestedDialog->setBounds(Rect::MakeWH(
            static_cast<float>(nested->width()) / std::max(1.0f, nested->uiScale()),
            static_cast<float>(nested->height()) / std::max(1.0f, nested->uiScale())));
          nestedDialog->addButton("Close", {});
          nestedDialog->setOnResult([raw = nested.get()](int) {
            raw->dismissSheet(static_cast<int>(SheetResult::Cancelled));
          });
          nestedDialog->show();
          nested->setRoot(nestedDialog);
          std::printf("nested-sheet-present=%d\n", sheet->presentAsSheet(
            nested, [](int result) { std::printf("nested-sheet-result=%d\n", result); }) ? 1 : 0);
        }
      }
    }
  }
  std::shared_ptr<Application> documentApplication;
  if (documentDemo) {
    window->setDocumentEdited(true);
    documentApplication = Application::create();
    const std::string documentPath = "/tmp/coral-document.txt";
    window->setCloseRequestHandler([w = window.get(), theme, documentPath,
                                     documentApplication = documentApplication.get()](
                                     std::function<void(bool)> done) {
      Window::Options promptOptions;
      promptOptions.headless = false;
      promptOptions.width = 360;
      promptOptions.height = 220;
      promptOptions.title = "Unsaved changes";
      std::shared_ptr<Window> prompt(Window::create(promptOptions).release());
      if (prompt == nullptr) {
        done(true);
        return;
      }
      prompt->setTheme(theme);
      auto dialog = std::make_shared<Dialog>("Unsaved changes", theme.body);
      dialog->setMessage("Save the document before closing it?");
      dialog->setDimmed(false);
      dialog->setFillsBounds(true);
      dialog->setBounds(Rect::MakeWH(
        static_cast<float>(prompt->width()) / std::max(1.0f, prompt->uiScale()),
        static_cast<float>(prompt->height()) / std::max(1.0f, prompt->uiScale())));
      dialog->addButton("Cancel", {});
      dialog->addButton("Discard", {});
      dialog->addButton("Save", {});
      dialog->setDefaultButton(2);
      dialog->setOnResult([raw = prompt.get()](int result) {
        raw->dismissSheet(static_cast<int>(result));
      });
      dialog->show();
      prompt->setRoot(dialog);
      w->presentAsSheet(prompt, [w, done = std::move(done), documentPath,
                                   documentApplication](int result) mutable {
        if (result == 0) {
          done(false);
          return;
        }
        if (result == 2) {
          std::ofstream file(documentPath);
          file << "CoralUI document demo\n";
          w->markDocumentSaved(documentPath);
          if (documentApplication != nullptr) {
            documentApplication->addRecentDocument(documentPath);
          }
        }
        done(true);
      });
    });
  }
  if (clickX >= 0.0f && clickY >= 0.0f) {
    PointerEvent click;
    click.position = { clickX, clickY };
    click.button = PointerButton::Primary;
    window->pointerDown(click);
    window->pointerUp(click);
    if (clickTwice) {
      window->pump();
      window->pointerDown(click);
      window->pointerUp(click);
    }
  }
  if (dragRow) {
    PointerEvent hover;
    hover.position = { 30.0f, 313.0f };
    window->pointerMove(hover);
    PointerEvent down = hover;
    down.button = PointerButton::Primary;
    window->pointerDown(down);
    window->pump();
    PointerEvent drag = hover;
    drag.position = { 30.0f, 340.0f };
    window->pointerMove(drag);
    window->pointerUp(drag);
  }
  if (dragScroll) {
    PointerEvent down;
    down.position = { 214.0f, 200.0f };
    down.button = PointerButton::Primary;
    window->pointerDown(down);
    PointerEvent move = down;
    move.position = { 214.0f, 420.0f };
    window->pointerMove(move);
    window->pointerUp(move);
  }
  if (imeDemo && inputField != nullptr) {
    inputField->setText("中文输入\n第二行");
    window->focusLayer(inputField.get());
  } else if (focusInput && inputField != nullptr) {
    window->focusLayer(inputField.get());
  }
  const int rendered = window->run();
  if (rendered == 0) {
    std::fprintf(stderr, "the UI window never rendered: %s\n", window->diagnostics().c_str());
    return 1;
  }
  if (!headless && !window->isRenderTargetOnScreen()) {
    std::fprintf(stderr, "the render target is offscreen; frames and snapshots work but no window "
                         "presents them\n");
  }
  if (!window->diagnostics().empty()) {
    std::fprintf(stderr, "window diagnostics: %s\n", window->diagnostics().c_str());
  }

  if (!output.empty()) {
    graphics::Bitmap bitmap;
    if (!window->snapshot(&bitmap) || !writePng(bitmap, output)) {
      return 1;
    }
  }
  std::printf("%s %d frame(s), refresh %.1f Hz, platform=%s, dpr=%.2f, uiScale=%.2f\n",
    headless ? "headless" : "window", rendered, window->refreshHertz(),
    platformName(window->nativePlatform()), window->devicePixelRatio(), window->uiScale());
  return 0;
}

const char* platformName(const coral::ui::Window::NativePlatform platform) {
  switch (platform) {
    case coral::ui::Window::NativePlatform::Win32: return "win32";
    case coral::ui::Window::NativePlatform::X11: return "x11";
    case coral::ui::Window::NativePlatform::Wayland: return "wayland";
    case coral::ui::Window::NativePlatform::Cocoa: return "cocoa";
    case coral::ui::Window::NativePlatform::Auto: return "headless";
  }
  return "unknown";
}
