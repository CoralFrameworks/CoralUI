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

#include <ui/platform/NativeContextMenu.h>
#include <ui/platform/WindowCapture.h>
#include <ui/platform/WindowExtension.h>

#include <utility>

namespace coral::ui::cocoa {

/** The macOS window extension: AppKit capture and native context menus. */
class CocoaWindowExtension final : public platform::WindowExtension,
                                   public platform::WindowCapture,
                                   public platform::NativeContextMenu {
 public:
  explicit CocoaWindowExtension(Window& window) : platform::WindowExtension(window) {}

  bool capture(graphics::Bitmap* out) override { return window().captureWindow(out); }
  void showContextMenu(std::vector<Window::NativeMenuItem> items, Point position,
      std::function<void(std::string_view)> handler) override {
    window().showNativeContextMenu(std::move(items), position, std::move(handler));
  }
};

} // namespace coral::ui::cocoa

#endif // CORAL_UI_PLATFORM_COCOA_WINDOWEXTENSION_H
