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

#ifndef CORAL_UI_PLATFORM_WINDOWCAPTURE_H
#define CORAL_UI_PLATFORM_WINDOWCAPTURE_H

namespace graphics {
class Bitmap;
}

namespace coral::ui {
class Window;
}

namespace coral::ui::platform {

/** Optional window capture capability. */
class WindowCapture {
 public:
  virtual ~WindowCapture() = default;
  virtual bool capture(graphics::Bitmap* out) = 0;

  /**
   * Captures another window's content.
   *
   * X11 can read a target XID directly. Wayland has no cross-client surface-read protocol, so the
   * default is false and the backend may only support the window that owns the extension.
   */
  virtual bool capture(const Window& target, graphics::Bitmap* out) {
    (void)target;
    (void)out;
    return false;
  }
};

} // namespace coral::ui::platform

#endif // CORAL_UI_PLATFORM_WINDOWCAPTURE_H
