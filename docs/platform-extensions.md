# Platform extensions

> Before adding or choosing a platform API, read [platform-api-contract.md](platform-api-contract.md).
> It is the source of truth for portable services, capability interfaces and platform-only advanced
> APIs.

CoralUI keeps the portable UI in `include/ui/` and platform-only capabilities in
`include/ui/platform/<platform>/`. A platform capability is discovered from a `Window` through a
capability interface, so the common API does not grow another `#ifdef` method for every OS.

## Common services versus platform extensions

```text
include/ui/                 portable API (Window, Clipboard, FileDialog, ...)
include/ui/platform/        capability interfaces (Taskbar, WindowCapture, ...)
include/ui/platform/win32/  Win32-only extension classes
include/ui/platform/cocoa/  AppKit-only extension classes
include/ui/platform/linux/  X11/Wayland-only extension classes
src/platform/<platform>/    implementations and fallbacks
```

Portable services keep a fallback on every supported platform and return `false`, an empty value or
a no-op when the capability is unavailable. Platform extensions are optional: `Window::extension<T>()`
returns `nullptr` when the current backend does not implement `T`.

## Using a platform extension

```cpp
#include <ui/platform/Taskbar.h>
#include <ui/platform/win32/Win32WindowExtension.h>

if (window->supports<coral::ui::platform::Taskbar>()) {
  auto* taskbar = window->extension<coral::ui::platform::Taskbar>();
  taskbar->setProgress(coral::ui::Window::TaskbarProgressState::Normal, 0.4f);
}
```

`Window::platformExtension()` returns the backend's base extension. The extension is created by the
platform backend and owned by the window.

## Current interfaces

| Interface | Windows | macOS | Linux |
|---|---|---|---|
| `platform::Taskbar` | Yes | Yes (Dock progress/overlay; no thumbnails) | Not yet |
| `platform::NativeMenuBar` | Yes | Yes (merges into `NSApp.mainMenu`) | Not yet |
| `platform::NativeContextMenu` | Yes | Yes | Not yet |
| `platform::WindowCapture` | Yes (WGC + fallback) | Yes (ScreenCaptureKit, own + target) | Yes (X11 `XGetImage`) |
| `platform::CaptureExclusion` | Yes | Yes (`NSWindowSharingNone`) | Not yet |
| `platform::Backdrop` | Yes (Mica/Acrylic) | Yes (Mica/Acrylic plus NSVisualEffectView material values) | Not yet |
| `platform::PowerEvents` | Yes | Yes (`NSWorkspace` notifications) | Yes (logind D-Bus) |
| `platform::AccessibilityAnnouncement` | Yes | Yes (`NSAccessibilityAnnouncementRequestedNotification`) | Yes (AT-SPI) |
| `platform::TextServices` | Yes (TSF opt-in) | Yes (`NSTextInputClient` compatibility) | Not yet |

A null extension is a capability answer, not a failure. Use the portable control instead when a
platform does not expose the feature.

Recent documents are not a `Window` capability: they are application-scoped, so `Application` owns
the portable API. Win32's custom Jump List tasks remain a platform-only advanced API; see
[platform-api-contract.md](platform-api-contract.md).

## Rules

1. A portable operation must have a fallback on every platform and must be callable from portable
   code. It may return `false` or do nothing when the platform cannot implement it.
2. A platform-only operation belongs under `ui/platform/<platform>/` and is reached through an
   extension interface. Do not add platform types to a portable header.
3. A capability interface should describe one capability, not one platform. Split combined features
   when platforms support only part of them.
4. Platform-only operations are reached through the extension class, not the portable `Window` API.
   The platform backend keeps the implementation; the extension is the typed entry point.

## Current Windows extension

`win32::Win32WindowExtension` implements:

- `platform::Taskbar`
- `platform::NativeMenuBar`
- `platform::NativeContextMenu`
- `platform::WindowCapture`
- `platform::CaptureExclusion`
- `platform::Backdrop`
- `platform::PowerEvents`
- `platform::AccessibilityAnnouncement`
- `platform::TextServices`

Win32-only service headers also live under the platform directory:

- `include/ui/platform/win32/Win32DragOut.h`
- `include/ui/platform/win32/ShellIntegration.h`
- `include/ui/platform/win32/JumpList.h`

## Current macOS extension

`cocoa::CocoaWindowExtension` (`include/ui/platform/cocoa/CocoaWindowExtension.h`) implements all nine
interfaces:

- `platform::Taskbar` — `NSDockTile` content view with a progress bar and overlay icon; the Dock has
  no thumbnail toolbar, so `setThumbnailButtons` is a no-op;
- `platform::NativeMenuBar` — `NativeMenuItem` trees are merged into the process-wide
  `NSApp.mainMenu` (standard menu titles append to that menu, unknown titles become a new top-level
  menu before Window);
- `platform::NativeContextMenu` — `NSMenu` with submenus, checked/disabled items and shortcuts;
- `platform::WindowCapture` — ScreenCaptureKit for the owning window and for a target window;
- `platform::CaptureExclusion` — `NSWindowSharingNone` / `NSWindowSharingReadOnly`;
- `platform::Backdrop` — Mica maps to under-window material, Acrylic to HUD material;
- `platform::PowerEvents` — `NSWorkspace` sleep/wake, session lock/unlock, screen sleep/wake and
  screen-parameter changes;
- `platform::AccessibilityAnnouncement` — `NSAccessibilityAnnouncementRequestedNotification`;
- `platform::TextServices` — `NSTextInputClient` compatibility: `active()` reports the always-on
  Cocoa IME bridge rather than a TSF-style opt-in service.

The detailed status and semantic limits are in
[macOS-capability-plan.md](macOS-capability-plan.md) sections 1.A and 1.B.

`TrayIcon` has a Linux X11 XEmbed backend (native Xfce/other panel system tray) and keeps its
non-Linux fallback. `Notification` uses the Linux session-D-Bus `org.freedesktop.Notifications`
service with a `default` action. `SingleInstance` has a Linux session-D-Bus implementation (name
ownership plus an `Activate` method); macOS still uses the fallback until its activation protocol is
implemented.

## Linux verification in WSLg

The following tests run against the WSLg X11 display and session D-Bus:

```text
UiWindow.X11WindowCaptureProducesAClientBitmap
UiWindow.LinuxSingleInstanceForwardsOverDbus
UiLinux.TrayIconDocksIntoAnXEmbedManager
UiLinux.NotificationPostsAndDispatchesAction
```

The tray test owns a minimal XEmbed selection manager, and the notification test owns a mock
`org.freedesktop.Notifications` service. They verify the framework protocol without requiring an
Xfce panel or notification daemon; the real Xfce session is still the place to check visual placement,
menu rendering, notification bubbles and click behavior.