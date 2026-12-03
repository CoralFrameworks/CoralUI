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

#include "../LinuxWindowCapture.h"

#include <coral/ui/Window.h>

#include <coral/graphics/Bitmap.h>

namespace coral::ui::linux_platform::wayland {

bool capture(const Window& window, graphics::Bitmap* out) {
  // Wayland has no protocol for reading another client's surface. This backend captures the
  // application's own content through the renderer; a full desktop/window portal path is a separate
  // ScreenCast/PipeWire feature.
  if (out == nullptr || window.nativePlatform() != Window::NativePlatform::Wayland) return false;
  return const_cast<Window&>(window).snapshot(out);
}

} // namespace coral::ui::linux_platform::wayland