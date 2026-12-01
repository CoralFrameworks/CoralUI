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
| `platform::Taskbar` | Yes | No | No | Yes (Dock; no thumbnails) | Linux taskbars are not mapped |
| `platform::NativeMenuBar` | Yes | No | No | Yes | Linux has no native menu bar |
| `platform::NativeContextMenu` | Yes | No | No | Yes | Linux uses the custom menu |
| `platform::WindowCapture` | Yes | Yes | Yes | Yes | Wayland external windows need portal/PipeWire |
| `platform::CaptureExclusion` | Yes | No | No | Yes (`NSWindowSharingNone`) | No X11/Wayland standard |
| `platform::Backdrop` | Yes | No | No | Yes (NSVisualEffectView mapping) | Linux compositor-specific |
| `platform::PowerEvents` | Yes | Yes | Yes | Yes (NSWorkspace) | Linux logind and macOS workspace notifications are separate backends |
| `platform::AccessibilityAnnouncement` | Yes | Yes | Yes | Yes | Linux AT-SPI and macOS announcement use different wire protocols |
| `platform::TextServices` | Yes (TSF) | No | No | Yes (`NSTextInputClient` compatibility) | macOS is an always-on IME bridge, not a TSF replacement; Linux IME is a separate backend |

`WindowCapture::capture(const Window& target, Bitmap*)` is implemented by Linux (X11 target XID,
Wayland same-process snapshot), by the macOS Cocoa extension (target's own ScreenCaptureKit path) and
still by the Windows default `false`. Windows could use `PrintWindow`/WGC for the target overload.

## System services

| Service | Windows | Linux | macOS | Gap |
|---|---|---|---|---|
| `Notification` | Yes | Yes (D-Bus) | Yes | macOS action/attachment behavior needs verification |
| `TrayIcon` | Yes | X11 XEmbed / Wayland StatusNotifier | Yes (NSStatusItem) | Menu/click behavior needs a real desktop check |
| `SingleInstance` | Yes | Yes (D-Bus) | Yes (file lock + distributed notification) | NSDistributedNotificationCenter is same-user-session only |
| `ShellIntegration` | Yes | No | Packaging-level | macOS uses Info.plist document types/URL schemes; see `docs/macos-shell-integration.md` |
| `JumpList` | Yes (custom tasks + `addJumpListRecentDocument`) | No | Dock menu via CommandRegistry | Portable **recent documents** exist via `Application`; custom JumpList remains Win32-only; see `docs/platform-api-contract.md` |
| `Clipboard` | Rich MIME, files, virtual files | MIME, PRIMARY, files | Text/HTML/PNG/RTF/file URLs/custom MIME + materialized virtual files | Linux virtual-file promises are missing |
| `Drag and drop` | OLE | XDND / Wayland data device | `NSDraggingSource`/Destination + drag-out/receive file promises | macOS promise temp files are cleaned after 10 minutes; multi-file/cancel behavior needs Finder validation; Linux promises are incomplete |
| `FileDialog` | Native | Portal + zenity/kdialog | Native | Linux portal availability varies by desktop |
| `NativeAlert` | TaskDialog | Custom dialog | NSAlert | Linux has no native alert; intentional |
| `Native control hosting` | Yes | No | Yes | Linux `NativeViewLayer` is inert |
| `SpellCheck` | Yes | Fallback | Yes | Linux spell checking not implemented |
| `InputSource` / `SystemSettings` | Yes | Fallback | Yes | Linux desktop settings integration not implemented |
| `ColorPanel` / `FontPanel` | Yes | Fallback | Yes | Linux native panels not implemented |
| `ColorDialog` (portable) | ChooseColorW | Fallback | Native `NSColorPanel` 模态 + OK/Cancel | `pickScreenColor` remains unimplemented on macOS |
| `ProcessStats` | Win32 counters | procfs | `task_info` / `proc_pidinfo` | None |
| `Locale::system()` | `GetUserDefaultLocaleName` | POSIX env | `NSLocale` / `preferredLanguages` | None |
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
| Documentation drift | `docs/platform-extensions.md` and `docs/macOS-capability-plan.md` were refreshed on 2026-12-01; remaining items are human-only acceptance steps |

## Priority backlog

### P0 — required before calling it a general desktop GUI framework

1. **Linux AT-SPI Text/Value/Selection/Table** interfaces.
2. ~~**macOS platform extensions**~~: implemented in `CocoaWindowExtension` (9/9). Remaining
   semantic limits: Dock has no thumbnail toolbar; `NativeMenuBar` is process-wide; `PowerEvents`
   approximates AppKit notifications; `TextServices` reports the always-on `NSTextInputClient`
   bridge; `Backdrop` maps to `NSVisualEffectView` materials.
3. **macOS build/CI verification**: local Debug build and `test_ui`/native smoke pass after the extension pass; hosted CI remains the final gate.
4. **Linux CI workflow** so WSLg/manual testing is not the only regression gate.

### P1 — important cross-platform completeness

5. macOS crash-reporter minidump, promised-file receiving and clipboard virtual files.
6. Windows cross-window capture, and Wayland external capture via portal/PipeWire.
7. Linux spell check, input-source and system-settings service implementations.
8. Shell integration for Linux/macOS, and a portable jump-list/dock-menu API.
9. Promise temp-file lifecycle and Linux virtual-file parity.
10. Wayland always-on-top and threaded render host, if the product needs them.

### P2 — optional/product-specific

11. Linux native control hosting.
12. macOS renderer alternatives.
13. Packaging/updater/installer integration beyond the existing macOS signing scripts.

## Documentation status (2026-12-01)

- `docs/platform-extensions.md` now documents the macOS extension coverage as well as the Windows and
  Linux rules; Linux AccessibilityAnnouncement, X11/Wayland capture and Wayland SNI/tray are current.
- `modules/ui/README.md` now qualifies the macOS threaded render host as “code path present, no
  native test yet” instead of “Yes”.
- `docs/macOS-capability-plan.md` was re-audited against `HEAD` `576de6c`: platform-extension matrix,
  missing macOS interfaces, DSL assessment and the four-phase plan are current.
- `modules/ui/src/platform/darwin/README.md` and `docs/macos-manual-acceptance.md` no longer claim
  IME/accessibility/drag-and-drop are unimplemented or that AppKit `Native*` control wrappers exist.
- `include/ui/platform/win32/Win32WindowExtension.h` now describes the private implementation; the
  earlier “legacy Window methods remain available” comment is gone.
