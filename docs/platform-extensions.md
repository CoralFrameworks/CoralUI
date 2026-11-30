# Platform extensions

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
| `platform::Taskbar` | Yes | Not yet | Not yet |
| `platform::NativeMenuBar` | Yes | Not yet | Not yet |
| `platform::NativeContextMenu` | Yes | Yes | Not yet |
| `platform::WindowCapture` | Yes (WGC + fallback) | Yes (ScreenCaptureKit) | Yes (X11 `XGetImage`) |
| `platform::CaptureExclusion` | Yes | Not yet | Not yet |
| `platform::Backdrop` | Yes | Not yet | Not yet |
| `platform::PowerEvents` | Yes | Not yet | Yes (logind D-Bus) |
| `platform::AccessibilityAnnouncement` | Yes | Not yet | Yes (AT-SPI) |
| `platform::TextServices` | Yes (TSF opt-in) | Not yet | Not yet |

A null extension is a capability answer, not a failure. Use the portable control instead when a
platform does not expose the feature.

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