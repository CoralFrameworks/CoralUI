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

#ifndef CORAL_UI_PLATFORM_TASKBAR_H
#define CORAL_UI_PLATFORM_TASKBAR_H

#include <coral/ui/Window.h>

#include <functional>
#include <string_view>
#include <vector>

namespace coral::ui::platform {

/**
 * Optional taskbar/dock progress, overlay and thumbnail-button capability.
 *
 * macOS renders progress/overlay in an `NSDockTile` content view; indeterminate progress animates and
 * the overlay description is exposed as its accessibility label.
 */
class Taskbar {
 public:
  virtual ~Taskbar() = default;
  virtual void setProgress(Window::TaskbarProgressState state, float value) = 0;
  virtual void clearProgress() = 0;
  virtual void setOverlayIcon(std::string_view path, std::string_view description) = 0;
  virtual void clearOverlayIcon() = 0;
  virtual void setThumbnailButtons(std::vector<Window::TaskbarThumbnailButton> buttons,
    std::function<void(uint32_t)> handler) = 0;
  virtual void clearThumbnailButtons() = 0;
};

} // namespace coral::ui::platform

#endif // CORAL_UI_PLATFORM_TASKBAR_H
