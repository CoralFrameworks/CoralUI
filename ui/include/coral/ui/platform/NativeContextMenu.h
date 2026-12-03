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

#ifndef CORAL_UI_PLATFORM_NATIVECONTEXTMENU_H
#define CORAL_UI_PLATFORM_NATIVECONTEXTMENU_H

#include <coral/ui/Geometry.h>
#include <coral/ui/Window.h>

#include <functional>
#include <string_view>
#include <vector>

namespace coral::ui::platform {

/** Optional native context-menu capability. */
class NativeContextMenu {
 public:
  virtual ~NativeContextMenu() = default;
  virtual void showContextMenu(std::vector<Window::NativeMenuItem> items, Point position,
    std::function<void(std::string_view)> handler) = 0;
};

} // namespace coral::ui::platform

#endif // CORAL_UI_PLATFORM_NATIVECONTEXTMENU_H