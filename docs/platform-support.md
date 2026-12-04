# CoralUI platform support

This is the single platform document for CoralUI. It replaces the per-platform capability plans,
parity audits, extension notes and manual acceptance checklists. Platform implementations may change;
this file owns the public ownership rules, the implementation matrix and the remaining gaps.

## 1. Public API contract

CoralUI has three public API layers. Read this section before adding a capability.

### 1.1 Portable services

Portable services are declared in `include/ui/` outside `include/ui/platform/`, are callable from
shared code, and have a fallback on every platform. A fallback may return `false`, an empty value or
do nothing.

They include `Window`, `Application`, `Clipboard`, `FileDialog`, `Notification`, `TrayIcon`,
`SingleInstance`, `NativeViewLayer` and `Application::addRecentDocument` /
`Application::clearRecentDocuments`.

### 1.2 Cross-platform capability interfaces

A capability that only some backends can provide lives in `include/ui/platform/<Capability>.h` and is
reached through `Window::extension<T>()`:

```cpp
if (auto* capture = window->extension<platform::WindowCapture>()) {
  graphics::Bitmap bitmap;
  capture->capture(&bitmap);
}
```

A null extension is a capability answer, not an error. The backend implementation lives in the
Windows, Cocoa or Linux window extension. These interfaces are portable types; their implementations
are not.

### 1.3 Platform-only advanced APIs

An operation with no portable equivalent stays under `include/ui/platform/<platform>/`, and shared
code must not include it. Use an explicit platform name so it cannot be confused with a portable
service.

Current platform-only APIs:

- `ui/platform/win32/JumpList.h` — custom Jump List tasks/clear, AUMID shortcut and the advanced
  `addJumpListRecentDocument` entry point;
- `ui/platform/win32/ShellIntegration.h` — Win32 file/URL registry writes;
- `ui/platform/win32/Win32DragOut.h` — Win32 OLE drag-out;
- `ui/platform/cocoa/`, `ui/platform/linux/` — backend extension classes. Products normally use the
  interfaces in section 1.2.

### 1.4 Rules

1. Search this document before adding a capability. Do not add a second entry point for one feature.
2. If every backend can support it, add a portable service with fallbacks.
3. If only some backends can support it, add a capability interface and implement it from each
   backend's extension.
4. If there is genuinely no portable equivalent, add a platform-only advanced API under
   `ui/platform/<platform>/`.
5. Keep platform branches in CMake and `src/platform/<platform>/`; shared translation units must not
   grow `_WIN32` / `__APPLE__` / `__linux__` branches.
6. Use verb-first names for portable services (`Application::addRecentDocument`), capability nouns
   for interfaces (`platform::WindowCapture`), and capability-qualified names for advanced APIs
   (`win32::addJumpListRecentDocument`). Never give a platform-only function the same name as a
   portable method.

## 2. Windows, macOS, Linux

### 2.1 Window and document lifecycle

| API | Windows | macOS | Linux |
|---|---|---|---|
| `Window` / native window | Win32 `WS_OVERLAPPEDWINDOW`, DWM, per-monitor v2 DPI | `NSWindow` + `CAMetalLayer`, AppKit frame | X11 or Wayland, fractional scale where available |
| `Window::presentAsSheet` / `dismissSheet` | Fallback modal transient; no native sheet | Native `NSWindow.beginSheet/endSheet`, nested sheets, parent-owned lifetime | Fallback modal transient |
| Sheet input/focus | Child host bound by the parent frame loop | Same, plus Esc/Enter from sheet root and first focusable control | Same fallback |
| `setRepresentedFile` / `marked saved` | Stored; no native proxy icon | `NSWindow.representedURL`, document proxy icon | Stored only |
| `setDocumentEdited` | Stored | Close-button edited dot | Stored only |
| `setCloseRequestHandler` | Async close negotiation | Same | Same |
| `Window` layout persistence | Text layout v3 via `Application` | Same | Same |

`setCloseRequestedCallback` remains as a synchronous compatibility callback because AppKit close
preflight (`WindowPlatform::canClose`) is synchronous. New code should use
`setCloseRequestHandler`. `markDocumentSaved(path)` sets the represented path and clears edited;
`setRepresentedFile` / `setDocumentEdited` remain the low-level API. `documentPath()` and
`markDocumentEdited()` aliases were removed.

### 2.1a Client-side decorations (custom title bar)

A player or an editor draws its own header and asks the framework to stop painting the non-client
area: `Window::Options::decorations = Decorations::Client` (or `Window::setDecorations()`), with
`WindowChromeMetrics` describing the bar (`titleBarHeight`, `resizeBorder`, `buttonWidth`) and a
`TitleBar` widget or the application's own header placed at y = 0. Setting it in `Options` applies the
frame before the window is first shown, so the native frame never flashes.

| Behaviour | Windows | macOS | Linux X11 | Linux Wayland |
|---|---|---|---|---|
| Frameless window that keeps the system frame styles | keeps the `WS_CAPTION` bit so DWM animates minimize/maximize, `WM_NCCALCSIZE` returns 0 and the non-client painting is suppressed; snap and double-click maximization keep working | `Decorations::Client` maps to `System` (see the gaps below) | `_MOTIF_WM_HINTS` decorations = 0 | `xdg-decoration` client-side mode |
| Dragging from the caption band | `HTCAPTION` | native titlebar drag | `_NET_WM_MOVERESIZE` | `xdg_toplevel_move` |
| Eight-direction edge resize | `HTLEFT` … `HTBOTTOMRIGHT` | native | `_NET_WM_MOVERESIZE` directions 0-7 | `xdg_toplevel_resize` edges |
| Controls inside the band | layer-first hit test | native titlebar owns the band | layer-first hit test | layer-first hit test |
| Native button zones (minimize / maximize / close) | `HTMINBUTTON` / `HTMAXBUTTON` / `HTCLOSE`; Windows 11 Snap Layouts | native traffic lights | application-drawn | application-drawn |
| Maximized client rect | compensated by `SM_CXSIZEFRAME` + `SM_CXPADDEDBORDER` | n/a | n/a | n/a |
| Fullscreen | chrome hit test is skipped | native | chrome hit test is skipped | chrome hit test is skipped |

The hit test asks the layer tree first: a press on a layer that handles input belongs to the
application, even inside the caption band; a press on a *passive* layer (the bar's background, its
title text, an icon) falls through to the geometric caption/border test. `Layer::passive()` defaults
to `false` -- every widget that handles pointer input is therefore actionable by default -- and
`Flex`, `Grid`, `TextLayer`, `ColorLayer`, `Divider` and `Icon` override it to `true`.
On Windows the backend passes the platform through `lpCreateParams` and adopts it in `WM_NCCREATE`,
because the first `WM_NCCALCSIZE` arrives inside `CreateWindowExW` -- before the usual `GWLP_USERDATA`
store and before the first pump attaches the host. A client-decorated window keeps the `WS_CAPTION`
bit, because DWM only animates minimize/maximize for a window it treats as standard, but
`AdjustWindowRectEx` is skipped so the outer rectangle is the requested client size, and
`WM_NCPAINT` / `WM_NCACTIVATE` / `WM_NCUAHDRAWCAPTION` / `WM_NCUAHDRAWFRAME` are answered in
`clientFrameMessage()` so no title bar or frame is ever painted.

`TitleBar` reports itself as an accessibility group named after its title, and its three controls are
buttons named `Minimize`, `Maximize` (or `Restore` while the window is maximized) and `Close`: the
visible labels are glyphs, so a screen reader that announced `"x"` would be useless. An application
that draws its own caption does the same for its own controls; `examples/ui/ui_editor_header.cpp` is
the worked example -- a client-decorated editor shell with a flat caption style, the window controls
wired to `minimize()` / `maximize()` / `restore()` / `requestClose()`, and the maximize glyph driven by
`setStateChangedHandler()`.

`Window::state()` / `setStateChangedHandler()` report the state the platform observes (`Normal`,
`Maximized`, `Minimized`, `Fullscreen`; fullscreen dominates). Windows now feeds it from `WM_SIZE`, so
dragging the window to a screen edge and the native maximize button are reported like an API call;
X11 and Wayland already derived it from `_NET_WM_STATE` and the toplevel configure, and Cocoa from the
`NSWindow` delegate. A caption right-click opens the window menu (`GetSystemMenu` +
`TrackPopupMenuEx`) on Windows, which a native title bar would provide by itself.

#### Remaining gaps

Windows:

- caption hover: `WM_NCMOUSEMOVE` is not forwarded to the layer tree. This only affects an application
  that leaves the three native button zones empty and wants to draw a hover state there; a caption
  that draws its own buttons keeps them actionable (they win the hit test and receive ordinary client
  pointer events, hover included).

macOS (deferred until a macOS environment is available):

- `Decorations::Client` is accepted but maps to `System`; there is no `NSWindowStyleMask` path that
  removes the frame while keeping the traffic lights;
- no left inset for the traffic lights: `safeAreaInsets()` reports the top only, so an application has
  to hard-code the ~78 px the three buttons occupy;
- `TitleBar` now hides its own minimize/maximize/close controls whenever the window is system-decorated
  (`Decorations::System`, which is what macOS maps to), so it no longer draws a second set next to the
  traffic lights; what it still cannot do on macOS is leave room for them, because the framework does
  not report where they are;
- an in-window menu at the far left is wrong on macOS by design: the menu belongs to the screen-wide
  menu bar (`setNativeMenusEnabled(true)`).

### 2.2 Recent documents

`Application::addRecentDocument` / `clearRecentDocuments` are the portable API.

| Platform | Implementation | Scope |
|---|---|---|
| Windows | `SHAddToRecentDocs` (recent list); advanced custom tasks use `win32::setJumpListTasks` | recent list and shell Jump List |
| macOS | `NSDocumentController.noteNewRecentDocumentURL:` / `clearRecentDocuments:` | application recent documents |
| Linux | freedesktop `recently-used.xbel` under `$XDG_DATA_HOME` (default `~/.local/share`) | per-user recent list shared with the desktop |

Win32 has an additional advanced entry point, `addJumpListRecentDocument`, for code that already
targets the shell Jump List directly. `Application::clearRecentDocuments` uses
`SHAddToRecentDocs(SHARD_PIDL, nullptr)` and does not delete custom Jump List tasks; `clearJumpList`
remains the advanced full-Jump-List clear.

The Linux list is the freedesktop user-wide file, so `clearRecentDocuments` removes that file rather
than one application's entries; a desktop that wants per-application history should keep its own
list and use the XBEL only as the shell integration surface.

### 2.3 Capability matrix

| Capability | Windows | macOS | Linux X11 | Linux Wayland |
|---|---|---|---|---|
| `platform::Taskbar` | `ITaskbarList3`: progress, overlay, thumbnail buttons | Dock tile progress/overlay; thumbnail buttons no-op | not exposed | not exposed |
| `platform::NativeMenuBar` | Win32 `HMENU` + accelerators | merges `NativeMenuItem` into process-wide `NSApp.mainMenu` | no native menu bar; custom `MenuBar` | no native menu bar; custom `MenuBar` |
| `platform::NativeContextMenu` | `TrackPopupMenuEx` | `NSMenu` | no native menu; custom `Menu` | no native menu; custom `Menu` |
| `platform::WindowCapture` | WGC + PrintWindow/BitBlt fallback; own window | ScreenCaptureKit; own and target window | `XGetImage`; own and target XID | same-process target/own snapshot only |
| `platform::CaptureExclusion` | display affinity | `NSWindowSharingNone` | not exposed | not exposed |
| `platform::Backdrop` | Mica/Acrylic/None | all `Window::Backdrop` material values via `NSVisualEffectView` | not exposed | not exposed |
| `platform::PowerEvents` | suspend/resume, session lock, display changes | `NSWorkspace` notifications | logind D-Bus | logind D-Bus |
| `platform::AccessibilityAnnouncement` | UIA notification event | `NSAccessibilityAnnouncementRequestedNotification` | AT-SPI announcement | AT-SPI announcement |
| `platform::TextServices` | opt-in TSF; IMM32 remains default | always-on `NSTextInputClient` bridge | backend IME; no TSF-style service | backend IME; no TSF-style service |

`Window::captureWindow` and `Window::setBackdrop` are private bridges used by the extensions;
`platform::WindowCapture` and `platform::Backdrop` are the public capability APIs.
Unsupported `Window::Backdrop` values are rejected by `WindowPlatform::supportsBackdrop` instead of
changing the clear colour.

### 2.4 Capability interface methods

| Interface | Public methods |
|---|---|
| `platform::Taskbar` | `setProgress`, `clearProgress`, `setOverlayIcon`, `clearOverlayIcon`, `setThumbnailButtons`, `clearThumbnailButtons` |
| `platform::NativeMenuBar` | `setMenuBar`, `clearMenuBar` |
| `platform::NativeContextMenu` | `showContextMenu(items, position, handler)` |
| `platform::WindowCapture` | `capture(out)`, `capture(target, out)` |
| `platform::CaptureExclusion` | `setExclusion`, `exclusion` |
| `platform::Backdrop` | `setBackdrop(Window::Backdrop)` |
| `platform::PowerEvents` | `setHandler(Window::PowerEventHandler)` |
| `platform::AccessibilityAnnouncement` | `announce(message)` |
| `platform::TextServices` | `active()` |

### 2.5 Native view hosting

`NativeViewLayer` is the only portable native-view primitive:

```cpp
auto layer = std::make_shared<NativeViewLayer>(nativeHandle);
layer->setBounds(Rect::MakeLTRB(20.0f, 20.0f, 180.0f, 60.0f));
root->addChild(layer);
```

`Window::setNativeViewBounds` and `Window::removeNativeView` position/show/detach it; the
application owns the view. A backend without native-view hooks keeps it inert.

A native child view is an airspace overlay: it is always above GPU content, cannot participate in
CoralUI opacity/clip/shadow/theme, is absent from snapshots and golden tests, and owns its own
focus/IME/accessibility. The Windows/macOS `Native*` control wrappers were removed; use custom-drawn
controls unless an airspace overlay is unavoidable. Linux has no cross-client embedding protocol.

### 2.6 Other portable services

| Service | Windows | macOS | Linux |
|---|---|---|---|
| `Clipboard` | rich MIME, files, CF_DIB/RTF/HTML, virtual files | text/HTML/PNG/RTF/file URLs/custom MIME, materialized virtual files | MIME/PRIMARY/files; virtual-file promises incomplete |
| `FileDialog` | `IFileOpenDialog` / `IFileSaveDialog`, folder picking | `NSOpenPanel` / `NSSavePanel` | xdg-desktop-portal; zenity/kdialog fallback |
| `NativeAlert` | `TaskDialogIndirect`, `MessageBoxW` fallback | `NSAlert` | custom dialog (no native alert) |
| `Notification` | WinRT toast + notification-area fallback | `UNUserNotificationCenter` / fallback | `org.freedesktop.Notifications` |
| `TrayIcon` | own `NOTIFYICONDATA` / `HMENU` | `NSStatusItem` | X11 XEmbed or Wayland StatusNotifierItem |
| `SingleInstance` | named mutex + `WM_COPYDATA` | file lock + `NSDistributedNotificationCenter` | session D-Bus |
| `CrashReporter` | minidump + text report | text/signal report; `writeMiniDump` false; use `.ips`/MetricKit/Crashpad for production | text/signal report |
| `NativeViewLayer` | native child view overlay | native child view overlay | inert; no cross-client embedding |
| `screenCaptureAccess` | Granted/no per-app prompt | preflight/request permission | X11 Granted; Wayland probes `org.freedesktop.portal.ScreenCast` and requests through its picker |
| `SystemFonts` | native implementation | native implementation | fontconfig directories with a real default UI face |
| `Locale` | native implementation | native implementation | POSIX locale + `nl_langinfo(_l)` |
| `SystemImage` | Segoe symbol fonts | SF Symbols | no standard symbol font; fallback |
| `Print`, `ShellIntegration` | native implementations | native implementations | partial/fallback |
| `SpellCheck` | Windows spell checker | NSSpellChecker | Enchant 2 loaded with `dlopen`; no-op when absent |
| `ColorDialog` | `ChooseColor` | `NSColorPanel` | `zenity --color-selection` / `kdialog --getcolor`; screen eyedropper unavailable |

### 2.7 Accessibility and IME

| Area | Windows | macOS | Linux |
|---|---|---|---|
| tree | UIA | `NSAccessibility` | AT-SPI Accessible/Component/Action |
| text/value/selection | UIA patterns | AX properties | AT-SPI Text/EditableText/Value/Selection |
| tables | UIA Grid/GridItem | AX grid metadata | AT-SPI Table/Grid properties and cell lookup |
| announcement | UIA notification | accessibility announcement | AT-SPI announcement |
| IME | IMM32 default, TSF opt-in | `NSTextInputClient` | XIM/IBus/Wayland text-input |

### 2.8 Platform-only behavior

**Windows**

- `JumpList.h`: `setJumpListTasks`, `clearJumpList`, `addJumpListRecentDocument`,
  `registerAppUserModelShortcut`, `setAppUserModelId`.
- `ShellIntegration.h`: per-user file extensions and URL protocols.
- `Win32DragOut.h`: OLE drag-out.
- Notification identity and taskbar grouping require an AppUserModelID; the caller still owns
  choosing the AUMID and installing/updating any Start-menu shortcut.
- User-pinned Jump List items remain shell-owned.

**macOS**

- File types, URL schemes and document types are declared in the app bundle's `Info.plist`;
  LaunchServices performs registration. There is no supported runtime registry equivalent.
- `ApplicationLifecycle` delivers opened files/URLs and reopen events.
- The Dock menu is generated from `CommandRegistry` groups/items. There is no arbitrary Dock-menu
  tree API and no portable custom-JumpList API.
- A native sheet is an AppKit sheet; its system material/shadow remains WindowServer-owned. The
  content canvas can be transparent/non-opaque, and a filling Dialog owns the visible surface.
- `NSDocument` integration is intentionally not used; document save/open policy belongs to the
  product.

**Linux**

- X11 and Wayland have different protocols. X11 supports `XGetImage` capture and XEmbed tray;
  Wayland supports same-process capture and StatusNotifierItem.
- There is no native menu bar, taskbar, backdrop or capture-exclusion protocol common to desktops.
- Wayland external capture needs a portal/PipeWire consumer. The portal permission probe and picker
  are implemented for `screenCaptureAccess`/`requestScreenCaptureAccess`; `platform::WindowCapture`
  still only receives a CoralUI `Window`, so a foreign surface has no target to fill.
- AT-SPI currently exposes Accessible/Component/Action only; text/value/selection/table are major
  gaps.

## 3. Implementation status

| Platform | Status | Verification |
|---|---|---|
| Windows | Product-level general GUI implementation; build and native suite previously passed (833 tests, 831 passed, 2 skipped in the recorded audit) | Windows CI script and native suite |
| macOS | Local Debug build, `test_ui`, `ui_native_smoke`, `ui_native_ax_smoke` pass; hosted CI is the final gate | macOS workflow + manual WindowServer checks |
| Linux | Builds and runs under Xorg; 837 tests, 829 passed, 8 skipped in the recorded audit (`scripts/build-linux.sh`); no Linux CI workflow | Xorg + `scripts/build-linux.sh --native`/manual WindowServer checks |

Known verification gaps:

- macOS: full VoiceOver/keyboard focus matrix, Cmd+Q termination path and some AppKit material
  behavior still need a real desktop session.
- Windows: TSF candidate-window/commit edge cases and some notification identity paths need a real
  desktop IME/session.
- Linux: no CI workflow, AT-SPI nested relation events, input-source change monitoring, native
  colour/font panels, virtual-file promises, and external Wayland window capture through the
  ScreenCast portal. `WindowCapture::capture(const Window&)` only names a CoralUI window, so it can
  snapshot same-process surfaces; selecting a foreign compositor surface would need either a portal
  picker API or a new capture entry point that returns the selected stream.

## 4. Verification commands

```sh
cmake --build cmake-build-debug -j8 --target test_ui ui_native_smoke ui_native_ax_smoke ui_demo
ctest --test-dir cmake-build-debug --output-on-failure \
  -R "^(test_ui|ui_native_smoke|ui_native_ax_smoke)$"
```

Linux one-command flow (bootstraps `.gitmodules`, builds, tests and optionally packages):

```sh
./scripts/bootstrap.sh
./scripts/build-linux.sh
./scripts/build-linux.sh --package
# Rootless development packages for a minimal Debian/Ubuntu image:
./scripts/linux-deps.sh --sysroot .deps/linux-sysroot
CORAL_LINUX_SYSROOT=.deps/linux-sysroot ./scripts/build-linux.sh
```

macOS shell integration smoke:

```sh
open -a out/examples/ui/ui_demo.app /tmp/sample.coral
open "coral://open?path=/tmp/sample.coral"
```

Dock menu: right-click the Dock icon and confirm the `CommandRegistry` groups/items.

## 5. Changing a platform capability

1. Update the API layer first: portable service, capability interface or platform-only advanced API.
2. Implement it in each backend under `src/platform/<platform>/`; do not add platform branches to
   shared translation units.
3. Update the matrix, status and verification sections of this file in the same change.
4. Add or update the relevant smoke/unit test. Manual-only checks must be listed in section 3.
5. Do not add a platform-specific document or acceptance checklist; this file is the single
   platform document.

## Related documents

- [cross-platform-controls.md](cross-platform-controls.md) — portable controls and gallery.
- [declarative-components.md](declarative-components.md) — declarative wrappers.
