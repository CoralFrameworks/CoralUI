# Windows / Linux / macOS parity audit

This audit is based on the current tree, not on the older capability plans. It separates three
different kinds of gap:

1. **Interface not exposed** — the native backend has some support, but no `platform::` capability.
2. **Capability missing** — no portable or native implementation.
3. **Verification missing** — code exists, but the current environment cannot build or exercise it.

The public API is shared. Platform-only operations live behind `Window::extension<T>()`.

## Extension capability matrix

| Capability | Windows | Linux X11 | Linux Wayland | macOS | Main gap |
|---|---|---|---|---|---|
| `platform::Taskbar` | Yes | No | No | No | Windows only; macOS Dock badge and Linux taskbars are not mapped |
| `platform::NativeMenuBar` | Yes | No | No | No | macOS has native command menus, but no extension; Linux has no native menu bar |
| `platform::NativeContextMenu` | Yes | No | No | Yes | Linux uses the custom menu |
| `platform::WindowCapture` | Yes | Yes | Yes | Yes | Windows/macOS target overload is default-false; Wayland external windows need portal/PipeWire |
| `platform::CaptureExclusion` | Yes | No | No | No | No X11/Wayland standard; macOS could use `NSWindowSharingNone` |
| `platform::Backdrop` | Yes | No | No | No | macOS has `BackgroundMaterial` but no mapping; Linux compositor-specific |
| `platform::PowerEvents` | Yes | Yes | Yes | No | macOS needs `NSWorkspace` sleep/wake notifications |
| `platform::AccessibilityAnnouncement` | Yes | Yes | Yes | No | macOS needs `NSAccessibilityAnnouncementRequested` |
| `platform::TextServices` | Yes (TSF) | No | No | No | Linux IME and macOS `NSTextInputClient` are separate backends, not TSF |

`WindowCapture::capture(const Window& target, Bitmap*)` is currently implemented only by the Linux
extension: X11 reads the target XID, Wayland snapshots a same-process window. Windows and macOS use
the default `false`. Windows could use `PrintWindow`/WGC; macOS would need `CGWindowListCreateImage`
or ScreenCaptureKit with the target window.

## System services

| Service | Windows | Linux | macOS | Gap |
|---|---|---|---|---|
| `Notification` | Yes | Yes (D-Bus) | Yes | macOS action/attachment behavior needs verification |
| `TrayIcon` | Yes | X11 XEmbed / Wayland StatusNotifier | No | macOS `NSStatusItem` backend missing |
| `SingleInstance` | Yes | Yes (D-Bus) | No | macOS fallback returns null; LaunchServices/open-file flow remains separate |
| `ShellIntegration` | Yes | No | No | Linux XDG `.desktop`/MIME and macOS URL/document types are not implemented |
| `JumpList` | Yes | No | No | macOS Dock menu exists, but not through a portable JumpList API |
| `Clipboard` | Rich MIME, files, virtual files | MIME, PRIMARY, files | Text/HTML/PNG/file URLs | Linux/macOS virtual-file promises are missing |
| `Drag and drop` | OLE | XDND / Wayland data device | `NSDraggingSource`/Destination | File promises on macOS and Linux are incomplete |
| `FileDialog` | Native | Portal + zenity/kdialog | Native | Linux portal availability varies by desktop |
| `NativeAlert` | TaskDialog | Custom dialog | NSAlert | Linux has no native alert; intentional |
| `Native control hosting` | Yes | No | Yes | Linux `NativeViewLayer` is inert |
| `SpellCheck` | Yes | Fallback | Yes | Linux spell checking not implemented |
| `InputSource` / `SystemSettings` | Yes | Fallback | Yes | Linux desktop settings integration not implemented |
| `ColorPanel` / `FontPanel` | Yes | Fallback | Yes | Linux native panels not implemented |
| `ScreenCapture permission` | Yes | Unavailable | Yes | Linux portal permission flow not implemented |
| `CrashReporter` | Minidump + text | Text/signal | Text/signal | No native macOS crash report/minidump integration |

## Accessibility

| Area | Windows | Linux | macOS |
|---|---|---|---|
| Tree | UIA | AT-SPI Accessible/Component/Action | `NSAccessibility` tree |
| Text / value / selection | UIA text/value patterns | **Missing AT-SPI Text/Value/Selection** | AX text/value/selection |
| Table/grid | UIA Grid/GridItem | **Missing AT-SPI Table** | AX grid metadata |
| Focus/property events | Yes | Yes | Yes |
| Announcement | UIA notification event | AT-SPI `Announcement` | **Missing** |
| Live-region semantics | UIA `LiveSetting` exposed | Explicit announcement only | No live-region announcement |

The largest accessibility gap is **Linux AT-SPI text/value/selection/table**. `AtspiBridge.cpp`
deliberately advertises only Accessible/Component/Action because the other interfaces were not
implemented; advertising them made clients call methods that did not reply. A screen reader can find
controls on Linux but cannot use Linux text editing semantics as fully as on Windows/macOS.

macOS announcement is also missing, although the AX tree itself is comparatively complete.

## Windowing and rendering

| Area | Gap |
|---|---|
| Wayland always-on-top | No standard protocol; currently unsupported |
| Wayland threaded render host | Rejected with a diagnostic; wl_surface is UI-thread-owned |
| Linux native control hosting | `NativeViewLayer` has no X11/Wayland child-view backend |
| macOS client-side chrome | macOS always uses the system frame; `Decorations::Client` maps to `System` |
| macOS renderer | Metal only; no OpenGL window path |
| Wayland external capture | ScreenCast portal + PipeWire not implemented; WSLg has neither dependency |
| Linux screen-capture permission | Portable API returns `Unavailable` |
| Wayland DnD | Implemented in the current source, despite the older README table |

## Verification and delivery

| Area | Status |
|---|---|
| Windows unit/native suite | 833 tests, 831 passed, 2 skipped in this session |
| Windows CI script | 37/37 tests passed in this session |
| Linux build + test suite | 816 tests, 811 passed, 4 skipped in WSLg |
| Linux CI workflow | **Missing**; Linux is verified manually/WSLg only |
| macOS CI workflow | Exists (`.github/workflows/macos.yml`) but could not be run in this session |
| macOS local acceptance | Manual checklist exists; many items still require a real WindowServer |
| Documentation drift | `docs/platform-extensions.md` still lists Linux announcement as missing and includes stale compatibility rules |

## Priority backlog

### P0 — required before calling it a general desktop GUI framework

1. **Linux AT-SPI Text/Value/Selection/Table** interfaces.
2. **macOS platform extensions**:
   - `Taskbar` (Dock badge/progress/attention)
   - `NativeMenuBar` (CommandRegistry → NSMenu)
   - `Backdrop` (BackgroundMaterial)
   - `PowerEvents` (NSWorkspace sleep/wake)
   - `AccessibilityAnnouncement`
   - `CaptureExclusion` (`NSWindowSharingNone`) if target products need it
3. **macOS build/CI verification** after the recent cross-platform API changes.
4. **Linux CI workflow** so WSLg/manual testing is not the only regression gate.

### P1 — important cross-platform completeness

5. macOS `TrayIcon` (`NSStatusItem`) and `SingleInstance`/open-file activation.
6. Cross-window capture on Windows/macOS, and Wayland external capture via portal/PipeWire.
7. Linux spell check, input-source and system-settings service implementations.
8. Shell integration for Linux/macOS, and a portable jump-list/dock-menu API.
9. Clipboard/drag virtual-file parity on Linux/macOS.
10. Wayland always-on-top and threaded render host, if the product needs them.

### P2 — optional/product-specific

11. Linux native control hosting.
12. macOS renderer alternatives.
13. Packaging/updater/installer integration beyond the existing macOS signing scripts.

## Documentation to fix

- `docs/platform-extensions.md`: Linux AccessibilityAnnouncement is implemented; legacy `Window`
  compatibility methods are no longer public; Linux has Wayland SNI/tray and X11/Wayland capture.
- `modules/ui/README.md`: Wayland DnD is implemented; native control hosting table says Linux “Not
  yet” but should distinguish “not implemented” from “not required”.
- `include/ui/platform/win32/Win32WindowExtension.h`: comment still says legacy Window methods remain
  available; they are now private compatibility implementations.
