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

#include <ui/platform/Backdrop.h>
#include <ui/platform/CaptureExclusion.h>
#include <ui/platform/NativeContextMenu.h>
#include <ui/platform/NativeMenuBar.h>
#include <ui/platform/PowerEvents.h>
#include <ui/platform/Taskbar.h>
#include <ui/platform/TextServices.h>
#include <ui/platform/WindowCapture.h>
#include <ui/platform/WindowExtension.h>
#include <ui/platform/cocoa/CocoaWindowExtension.h>
#include <ui/platform/linux/LinuxWindowExtension.h>
#include <ui/platform/win32/Win32WindowExtension.h>

#include <type_traits>

TEST(UiPlatform, ExtensionHeadersAreSelfContained) {
  static_assert(std::is_base_of_v<coral::ui::platform::WindowExtension,
    coral::ui::win32::Win32WindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::WindowExtension,
    coral::ui::cocoa::CocoaWindowExtension>);
  static_assert(std::is_base_of_v<coral::ui::platform::WindowExtension,
    coral::ui::linux_platform::LinuxWindowExtension>);
  SUCCEED();
}
