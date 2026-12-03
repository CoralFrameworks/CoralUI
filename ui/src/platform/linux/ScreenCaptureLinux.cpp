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

#include <coral/ui/ScreenCapture.h>

#include "wayland/WaylandScreenCast.h"

#include <cstdlib>

namespace coral::ui {

ScreenCaptureAccess screenCaptureAccess() noexcept {
  // Wayland grants capture per ScreenCast portal session; the portal's AvailableSourceTypes is the
  // closest thing to a capability probe. XWayland still exposes the older X11 path when the portal is
  // absent, so a session that has a DISPLAY can fall back to it.
  if (std::getenv("WAYLAND_DISPLAY") != nullptr) {
    if (linux_platform::wayland_screencast::available()) return ScreenCaptureAccess::Granted;
    if (std::getenv("DISPLAY") != nullptr) return ScreenCaptureAccess::Granted;
    return ScreenCaptureAccess::Unavailable;
  }
  if (std::getenv("DISPLAY") != nullptr) return ScreenCaptureAccess::Granted;
  return ScreenCaptureAccess::Unavailable;
}

bool requestScreenCaptureAccess() {
  if (std::getenv("WAYLAND_DISPLAY") != nullptr &&
      linux_platform::wayland_screencast::available()) {
    // Opening and closing a ScreenCast session is the Wayland permission prompt; there is no
    // standing grant to preflight.
    return linux_platform::wayland_screencast::requestAccess();
  }
  return screenCaptureAccess() == ScreenCaptureAccess::Granted;
}

} // namespace coral::ui
