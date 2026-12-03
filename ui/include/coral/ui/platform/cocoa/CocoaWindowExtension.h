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

#ifndef CORAL_UI_PLATFORM_COCOA_WINDOWEXTENSION_H
#define CORAL_UI_PLATFORM_COCOA_WINDOWEXTENSION_H

#include <coral/ui/platform/AccessibilityAnnouncement.h>
#include <coral/ui/platform/Backdrop.h>
#include <coral/ui/platform/CaptureExclusion.h>
#include <coral/ui/platform/NativeContextMenu.h>
#include <coral/ui/platform/NativeMenuBar.h>
#include <coral/ui/platform/PowerEvents.h>
#include <coral/ui/platform/Taskbar.h>
#include <coral/ui/platform/TextServices.h>
#include <coral/ui/platform/WindowCapture.h>
#include <coral/ui/platform/WindowExtension.h>

#include <utility>

namespace coral::ui::cocoa {

/**
 * The macOS window extension.
 *
 * macOS exposes the AppKit capabilities through the same platform interfaces as Win32/Linux. The
 * implementation stays in `WindowCocoa.mm`; this class is the typed entry point reached through
 * `Window::extension<T>()`.
 */
class CocoaWindowExtension final : public platform::WindowExtension,
                                   public platform::Taskbar,
                                   public platform::NativeMenuBar,
                                   public platform::NativeContextMenu,
                                   public platform::WindowCapture,
                                   public platform::CaptureExclusion,
                                   public platform::Backdrop,
                                   public platform::PowerEvents,
                                   public platform::AccessibilityAnnouncement,
                                   public platform::TextServices {
 public:
  explicit CocoaWindowExtension(Window& window) : platform::WindowExtension(window) {}

  // platform::Taskbar. The Dock has no thumbnail toolbar; setThumbnailButtons is a no-op.
  void setProgress(Window::TaskbarProgressState state, float value) override {
    window().setTaskbarProgress(state, value);
  }
  void clearProgress() override { window().clearTaskbarProgress(); }
  void setOverlayIcon(std::string_view path, std::string_view description) override {
    window().setTaskbarOverlayIcon(path, description);
  }
  void clearOverlayIcon() override { window().clearTaskbarOverlayIcon(); }
  void setThumbnailButtons(std::vector<Window::TaskbarThumbnailButton> buttons,
      std::function<void(uint32_t)> handler) override {
    window().setTaskbarThumbnailButtons(std::move(buttons), std::move(handler));
  }
  void clearThumbnailButtons() override { window().clearTaskbarThumbnailButtons(); }

  // platform::NativeMenuBar. The macOS menu bar is process-wide, so items are merged into
  // NSApp.mainMenu rather than attached to this window.
  void setMenuBar(std::vector<Window::NativeMenuItem> items,
      std::function<void(std::string_view)> handler) override {
    window().setNativeMenuBar(std::move(items), std::move(handler));
  }
  void clearMenuBar() override { window().clearNativeMenuBar(); }

  // platform::NativeContextMenu.
  void showContextMenu(std::vector<Window::NativeMenuItem> items, Point position,
      std::function<void(std::string_view)> handler) override {
    window().showNativeContextMenu(std::move(items), position, std::move(handler));
  }

  // platform::WindowCapture. The target overload captures the target's own Cocoa window, which is
  // the AppKit ScreenCaptureKit path in the target's backend.
  bool capture(graphics::Bitmap* out) override { return window().captureWindow(out); }
  bool capture(const Window& target, graphics::Bitmap* out) override {
    return const_cast<Window&>(target).captureWindow(out);
  }

  // platform::CaptureExclusion.
  bool setExclusion(bool enabled) override { return window().setCaptureExclusion(enabled); }
  [[nodiscard]] bool exclusion() const override { return window().captureExclusion(); }

  // platform::Backdrop. Mica/Acrylic map onto NSVisualEffectView materials.
  void setBackdrop(Window::Backdrop backdrop) override { window().setBackdrop(backdrop); }

  // platform::PowerEvents.
  void setHandler(Window::PowerEventHandler handler) override {
    window().setPowerEventHandler(std::move(handler));
  }

  // platform::AccessibilityAnnouncement.
  void announce(std::string_view message) override { window().announceAccessibility(message); }

  // platform::TextServices. macOS text services are the always-on NSTextInputClient bridge.
  [[nodiscard]] bool active() const override { return window().textServicesActive(); }
};

} // namespace coral::ui::cocoa

#endif // CORAL_UI_PLATFORM_COCOA_WINDOWEXTENSION_H
