# Linux backend matrix

Linux has two display backends with different protocols. The public API is shared; the backend
sources are split under `src/platform/linux/x11/` and `src/platform/linux/wayland/` where the
implementation differs.

## Display-neutral services

These use session D-Bus or XDG facilities and work with either display server:

| Feature | Implementation |
|---|---|
| `SingleInstance` | session D-Bus name + `Activate` method |
| `Notification` | `org.freedesktop.Notifications` + `ActionInvoked` |
| `PowerEvents` | logind `PrepareForSleep` / `Lock` / `Unlock` |
| IME | XIM / IBus / Wayland text-input, existing backends |
| Clipboard | existing X11/Wayland clipboard backends |

## X11 path

| Feature | Status | Source |
|---|---|---|
| `WindowCapture` | `XGetImage` from the X11 window | `x11/WindowCaptureX11.cpp` |
| `TrayIcon` | XEmbed system tray (`_NET_SYSTEM_TRAY_S*`) | `x11/TrayIconX11.cpp` |
| `Taskbar` | no Xfce/universal progress API; not exposed | - |
| `NativeMenuBar` / `NativeContextMenu` | no native Linux menu; custom menu remains | - |
| `CaptureExclusion` | no standard X11 protocol | - |
| `Backdrop` | compositor-specific (KWin/GNOME); not exposed | - |

## Wayland path

| Feature | Status | Source |
|---|---|---|
| `WindowCapture` | application's own rendered content via `Window::snapshot` | `wayland/WindowCaptureWayland.cpp` |
| `TrayIcon` | StatusNotifierItem over session D-Bus | `wayland/TrayIconWayland.cpp` |
| `Taskbar` | no standard taskbar progress; not exposed | - |
| `CaptureExclusion` | no standard Wayland protocol | - |
| `Backdrop` | compositor-specific; not exposed | - |
| `NativeMenuBar` / `NativeContextMenu` | no native Linux menu; custom menu remains | - |

Wayland cannot read another client's surface. The Wayland backend can capture another window owned
by the same process through `Window::snapshot(target)`. Capturing an arbitrary application's
window/desktop needs the ScreenCast portal and PipeWire, which is a separate permissioned feature.

The Wayland tray uses StatusNotifierItem for icon/activation/tooltip and exports
`com.canonical.dbusmenu` at `/MenuBar` for `setMenu` (layout, properties and `clicked` events).

## Dispatch

`TrayIcon::create` tries the Wayland backend when `WAYLAND_DISPLAY` is set, then falls back to the
X11 XEmbed backend. This makes a WSLg or Xfce X11 session keep working even when a Wayland display is
also present, while KDE/GNOME Wayland sessions can provide a StatusNotifier host.

`LinuxWindowExtension::capture` dispatches on `Window::nativePlatform()`.

## Tests

WSLg X11:

```text
UiLinux.TrayIconDocksIntoAnXEmbedManager
UiWindow.X11WindowCaptureProducesAClientBitmap
```

WSLg Wayland:

```text
UiLinux.WaylandWindowCaptureUsesTheClientSnapshot
UiLinux.WaylandCrossWindowCaptureUsesTheTargetSnapshot
UiLinux.WaylandTrayRegistersWithStatusNotifierWatcher
UiLinux.X11CrossWindowCaptureUsesTheTargetSize
UiLinux.AccessibilityAnnouncementIsExposed
```

D-Bus:

```text
UiLinux.NotificationPostsAndDispatchesAction
UiWindow.LinuxSingleInstanceForwardsOverDbus
```

Real Xfce/KDE/GNOME sessions are still required to check tray placement, menu rendering, notification
bubbles and compositor-specific behavior.
