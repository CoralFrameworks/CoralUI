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

#ifndef CORAL_UI_PLATFORM_WINDOWEXTENSION_H
#define CORAL_UI_PLATFORM_WINDOWEXTENSION_H

namespace coral::ui {

class Window;

namespace platform {

/**
 * Base for one platform's optional window capabilities.
 *
 * A Window exposes exactly one extension for its current backend. Callers use
 * `Window::extension<Interface>()` to test for a capability interface; a null result means the
 * backend does not implement that capability. The extension is owned by the Window and is valid for
 * the window's lifetime.
 */
class WindowExtension {
 public:
  explicit WindowExtension(Window& window) : mWindow(window) {}
  virtual ~WindowExtension() = default;

  WindowExtension(const WindowExtension&) = delete;
  WindowExtension& operator=(const WindowExtension&) = delete;

  [[nodiscard]] Window& window() const noexcept { return mWindow; }

 private:
  Window& mWindow;
};

} // namespace platform
} // namespace coral::ui

#endif // CORAL_UI_PLATFORM_WINDOWEXTENSION_H
