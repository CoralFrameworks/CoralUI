/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef CORAL_UI_PLATFORM_LINUX_WINDOWEXTENSION_H
#define CORAL_UI_PLATFORM_LINUX_WINDOWEXTENSION_H

#include <coral/ui/platform/WindowCapture.h>
#include <coral/ui/platform/AccessibilityAnnouncement.h>
#include <coral/ui/platform/PowerEvents.h>
#include <coral/ui/platform/WindowCapture.h>
#include <coral/ui/platform/WindowExtension.h>

#include <memory>

namespace coral::ui::linux_platform {

/**
 * The Linux window extension.
 *
 * Capture is split by backend: X11 uses XGetImage; Wayland captures the application's own rendered
 * content through Window::snapshot, since Wayland has no cross-client surface-read protocol.
 */
class LinuxWindowExtension final : public platform::WindowExtension,
                                   public platform::WindowCapture,
                                   public platform::PowerEvents,
                                   public platform::AccessibilityAnnouncement {
 public:
  explicit LinuxWindowExtension(Window& window);
  ~LinuxWindowExtension() override;

  bool capture(graphics::Bitmap* out) override;
  bool capture(const Window& target, graphics::Bitmap* out) override;
  void setHandler(Window::PowerEventHandler handler) override;
  void announce(std::string_view message) override;

 private:
  struct Impl;
  std::unique_ptr<Impl> mImpl;
};

} // namespace coral::ui::linux_platform

#endif // CORAL_UI_PLATFORM_LINUX_WINDOWEXTENSION_H
