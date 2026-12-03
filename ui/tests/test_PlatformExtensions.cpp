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

#include <coral/ui/platform/Backdrop.h>
#include <coral/ui/platform/CaptureExclusion.h>
#include <coral/ui/platform/NativeContextMenu.h>
#include <coral/ui/platform/NativeMenuBar.h>
#include <coral/ui/platform/PowerEvents.h>
#include <coral/ui/platform/Taskbar.h>
#include <coral/ui/platform/TextServices.h>
#include <coral/ui/platform/WindowCapture.h>
#include <coral/ui/platform/WindowExtension.h>
#include <coral/ui/platform/cocoa/CocoaWindowExtension.h>
#include <coral/ui/platform/linux/LinuxWindowExtension.h>
#include <coral/ui/platform/win32/Win32WindowExtension.h>

#include <type_traits>

TEST(UiPlatform, ExtensionHeadersAreSelfContained) {
  static_assert(std::is_base_of_v<coral::ui::platform::WindowExtension,
    coral::ui::win32::Win32WindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::WindowExtension,
    coral::ui::cocoa::CocoaWindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::WindowExtension,
    coral::ui::linux_platform::LinuxWindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::Taskbar,
    coral::ui::cocoa::CocoaWindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::NativeMenuBar,
    coral::ui::cocoa::CocoaWindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::NativeContextMenu,
    coral::ui::cocoa::CocoaWindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::WindowCapture,
    coral::ui::cocoa::CocoaWindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::CaptureExclusion,
    coral::ui::cocoa::CocoaWindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::Backdrop,
    coral::ui::cocoa::CocoaWindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::PowerEvents,
    coral::ui::cocoa::CocoaWindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::AccessibilityAnnouncement,
    coral::ui::cocoa::CocoaWindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::TextServices,
    coral::ui::cocoa::CocoaWindowExtension>);
  SUCCEED();
}

#if defined(__APPLE__)
TEST(UiPlatform, CocoaExtensionExposesTheMacOSCapabilities) {
  using namespace coral::ui;
  Window::Options options;
  options.width = 320;
  options.height = 200;
  options.frameLimit = 1;
  auto window = Window::create(options);
  if (window == nullptr) GTEST_SKIP() << Window::lastCreationError();

  EXPECT_TRUE(window->supports<platform::Taskbar>());
  EXPECT_TRUE(window->supports<platform::NativeMenuBar>());
  EXPECT_TRUE(window->supports<platform::NativeContextMenu>());
  EXPECT_TRUE(window->supports<platform::WindowCapture>());
  EXPECT_TRUE(window->supports<platform::CaptureExclusion>());
  EXPECT_TRUE(window->supports<platform::Backdrop>());
  EXPECT_TRUE(window->supports<platform::PowerEvents>());
  EXPECT_TRUE(window->supports<platform::AccessibilityAnnouncement>());
  EXPECT_TRUE(window->supports<platform::TextServices>());

  if (auto* taskbar = window->extension<platform::Taskbar>()) {
    taskbar->setProgress(Window::TaskbarProgressState::Normal, 0.4f);
    taskbar->setProgress(Window::TaskbarProgressState::Indeterminate, 0.0f);
    taskbar->setThumbnailButtons({}, {});
    taskbar->clearThumbnailButtons();
    taskbar->setOverlayIcon({}, {});
    taskbar->clearOverlayIcon();
    taskbar->clearProgress();
  }

  if (auto* menuBar = window->extension<platform::NativeMenuBar>()) {
    Window::NativeMenuItem test;
    test.id = "coral.test";
    test.title = "CoralTest";
    Window::NativeMenuItem entry;
    entry.id = "coral.test.entry";
    entry.title = "Entry";
    entry.shortcut = "Cmd+Shift+T";
    test.children.push_back(entry);
    menuBar->setMenuBar({ test }, [](std::string_view) {});
    menuBar->clearMenuBar();
  }

  if (auto* exclusion = window->extension<platform::CaptureExclusion>()) {
    EXPECT_TRUE(exclusion->setExclusion(true));
    EXPECT_TRUE(exclusion->exclusion());
    EXPECT_TRUE(exclusion->setExclusion(false));
    EXPECT_FALSE(exclusion->exclusion());
  }

  if (auto* backdrop = window->extension<platform::Backdrop>()) {
    backdrop->setBackdrop(Window::Backdrop::None);
  }

  if (auto* power = window->extension<platform::PowerEvents>()) {
    power->setHandler([](Window::PowerEvent) {});
  }

  if (auto* announcement = window->extension<platform::AccessibilityAnnouncement>()) {
    announcement->announce("Coral UI platform extension test");
  }

  if (auto* text = window->extension<platform::TextServices>()) {
    EXPECT_TRUE(text->active());
  }
}
#endif
