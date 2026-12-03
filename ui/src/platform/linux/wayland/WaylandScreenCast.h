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

#ifndef CORAL_UI_PLATFORM_LINUX_WAYLAND_SCREENCAST_H
#define CORAL_UI_PLATFORM_LINUX_WAYLAND_SCREENCAST_H

namespace coral::ui::linux_platform::wayland_screencast {

/**
 * True when a Wayland session has an xdg-desktop-portal ScreenCast implementation and the build has
 * PipeWire support.
 *
 * This is a capability answer, not a stored permission: Wayland portals ask the user per capture
 * session, so there is no preflight query equivalent to macOS' CGPreflightScreenCaptureAccess.
 */
[[nodiscard]] bool available() noexcept;

/**
 * Runs the portal picker and opens a ScreenCast session. Cancellation returns false.
 *
 * The portal owns the permission: there is no separate "request once, capture later" grant. Each
 * capture session prompts unless the desktop has remembered the selection.
 */
[[nodiscard]] bool requestAccess();

} // namespace coral::ui::linux_platform::wayland_screencast

#endif // CORAL_UI_PLATFORM_LINUX_WAYLAND_SCREENCAST_H
