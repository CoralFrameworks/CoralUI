# Wayland/Linux API audit

This records which missing capabilities have a usable Linux/Wayland API.

| Capability | API | Status |
|---|---|---|
| Tray icon | `org.kde.StatusNotifierItem` + `com.canonical.dbusmenu` | implemented |
| Notification | `org.freedesktop.Notifications` | implemented |
| Power/session | logind D-Bus | implemented |
| Single instance | session D-Bus name + method | implemented |
| Window capture (own content) | renderer `Window::snapshot` | implemented |
| Window capture (another Coral window) | `Window::snapshot(target)` | implemented for same-process windows |
| Window capture (other applications/desktop) | `org.freedesktop.portal.ScreenCast` + PipeWire | not implemented; no portal/PipeWire in WSLg |
| Taskbar progress/overlay | no cross-desktop protocol | not exposed |
| Capture exclusion | no standard protocol | not exposed |
| Backdrop | compositor-specific (KWin/GNOME) | not exposed |
| Native menus | no native Linux menu bar | custom menu remains |
| Accessibility announcement | AT-SPI `Event.Object.Announcement` | implemented |

The Wayland tray's menu uses the standard `com.canonical.dbusmenu` protocol:

```text
/MenuBar
com.canonical.dbusmenu
  GetLayout
  GetGroupProperties
  GetProperty
  Event("clicked")
  AboutToShow
```

Real KDE/GNOME Wayland sessions are required to verify panel placement and menu rendering; WSLg does
not run a StatusNotifier host.