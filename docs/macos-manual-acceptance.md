# macOS Manual Acceptance

Programmatic coverage lives in `ui_native_ax_smoke`; this checklist covers the parts that need a real
WindowServer surface, an interactive session and a human eye.

## Build and launch

```sh
cmake --preset macos-arm64-release   # or your existing out/examples configure
cmake --build out/examples --target ui_demo -j 10
open out/examples/ui/ui_demo.app --args --acceptance
```

`--acceptance` enables the Sidebar material and the content focus ring at startup so the first
screenshot covers both; the shortcuts below toggle them again.

The demo binds these shortcuts while it is the key window:

| Shortcut | Action |
| --- | --- |
| Cmd+Shift+M | Toggle `Backdrop::Sidebar` |
| Cmd+Shift+F | Toggle the native content focus ring |
| Cmd+Shift+P | Open the native print panel |
| Cmd+Shift+N | Request notification authorization, then post a notification |
| Cmd+Shift+C | `platform::WindowCapture::capture()` and print the captured size |
| Cmd+Shift+G | Open `NSFontPanel`; the chosen face/size is printed |
| Cmd+Shift+S | Open the share sheet |
| Cmd+Shift+K | Open the native color panel; the selected RGBA is printed |
| Cmd+Shift+D | Print display colour space, EDR headroom, wide-colour and refresh rate |

## 1. Vibrancy / background material

1. Press Cmd+Shift+M.
2. Confirm the window content becomes translucent and the desktop blurs through it.
3. Press again to restore the opaque theme background.
4. Repeat in light and dark appearance.
5. Press Cmd+Shift+D and record `colorSpace/headroom/wideColor`; on an HDR display also run
   `--color-space linear-p3` and `--color-space hdr10` and confirm a higher headroom and HDR grant.
   On an SDR display the expected result is `colorSpace=0 hdr=0 headroom=1.00 wideColor=0`, which is
   the documented fallback rather than a failure.

Expected: no black/opaque rectangle behind the split view; the sidebar keeps its own sidebar material;
controls remain readable.

## 2. Content focus ring

1. Press Cmd+Shift+F.
2. Click the content view, then Tab through the demo controls.
3. Confirm AppKit's exterior focus ring is visible around the content view and does not flicker.
4. Press again and confirm the ring disappears.

Expected: the optional ring does not replace CoralUI's per-control focus drawing.

## 3. Print

1. Press Cmd+Shift+P.
2. Confirm the system print panel opens with a snapshot of the current frame.
3. First press Cancel and confirm the window returns to the normal frame.
4. Press again, choose "Save as PDF", and confirm the PDF contains the UI.
5. `printToFile` is the automated equivalent and writes `/tmp/coral-ui-print.pdf`.

Expected: the page contains the rendered UI, not a blank Metal view. Pagination of very tall windows is
not implemented; the snapshot is scaled to the print view.

## 4. Notifications

1. Press Cmd+Shift+N.
2. Accept the system authorization prompt when it appears.
3. Confirm the notification banner/center entry titled `Coral UI`.
4. The console prints `notification-authorization=<n>` and `postUserNotification=1`.
5. Re-run and confirm no repeated authorization prompt (the status is remembered by the system).
6. If the prompt was previously denied, change the demo bundle id or reset the app's notification
   permission in System Settings; notification permission is not a TCC service.

Expected: on a bundled app the UserNotifications path is used; command-line tools fall back to
`NSUserNotificationCenter` and may not show a banner.

## 5. ScreenCaptureKit window capture

1. Grant Screen Recording permission to the demo when prompted.
2. Press Cmd+Shift+C.
3. Confirm the console prints `captureWindow=1` with non-zero dimensions.
4. Revoke the permission in System Settings and confirm it returns `captureWindow=0` rather than hanging.

Expected: capture includes the native titlebar; the call blocks the UI for at most 10 seconds per stage.

## 5b. EDR / PQ / CADisplayLink

1. `system_profiler SPDisplaysDataType` should report an HDR-capable display if one is connected.
2. Launch with `--color-space hdr10` (or `linear-p3`) and press Cmd+Shift+D.
3. A grant is `colorSpace=3 hdr=1 headroom>1 wideColor=1`; the SDR fallback is
   `colorSpace=0 hdr=0 headroom=1`.
4. `refresh` should be close to the display's current rate (60/120). Move the window between displays
   to check that the current implementation still follows the main screen; per-window
   `CAMetalDisplayLink` is not wired yet.
5. CoralGraphics' `WindowSurfaceMac.PresentsInEveryGrantedColourSpace` and `FrameClock` tests cover the
   presentation math and display cadence.

## 6. Template tinting

`SystemImageOptions::tint` is covered by `ui_native_ax_smoke` for non-empty output. For a visual check,
draw a `systemSymbolImage(..., {.tint = theme.accent})` and confirm the symbol adopts the tint while
keeping its alpha.

## 6b. Window restoration

1. Set a restoration factory in the product before creating the window:

   ```cpp
   coral::ui::setWindowRestorationFactory([](std::string_view id) {
     // create the window with Options::restorationIdentifier = id
     return std::shared_ptr<Window>(Window::create(options).release());
   });
   ```

2. Launch the app, move/resize the window, quit normally, and relaunch.
3. Confirm AppKit asks the restoration factory for the identifier and the window returns at the
   restored frame/size.

The factory is kept process-wide; `CoralWindowRestoration` retains the returned `Window` for the
process lifetime. The current smoke only verifies the configuration; the relaunch flow is manual.

## 6c. Native toolbar and native-view hosting

Launch the toolbar acceptance mode:

```sh
open out/examples/ui/ui_demo.app --args --toolbar
```

The mode installs 18 NSToolbar items so overflow triggers even at the default 960pt width;
`--ime-demo` pre-fills the gallery's multiline input with CJK text and focuses it. The legacy
`--native-disabled` flag is still accepted for script compatibility, but the AppKit `Native*` control
wrappers were removed in `e0f6b1e`, so it no longer disables any control.

Then:

1. Resize the window narrow enough that the toolbar items no longer fit.
   - AppKit's overflow chevron appears.
   - The custom 1px separator is visible in unified style and is not merged away.
   - The Metal content keeps its correct logical size while the toolbar reflows.
2. Enter fullscreen (green button or Ctrl+Cmd+F).
   - The toolbar hides/shows with AppKit's fullscreen animation.
   - The CoralUI content view and split view resize with it; no stretched drawable remains.
3. Exit fullscreen and restore the previous window size.
4. Host an application-owned `NSView` through `NativeViewLayer` (the only remaining native-control
   path) and verify:
   - the view follows the layer's logical bounds, visibility and fractional DPI;
   - it stays above CoralUI content (airspace), and overlays cannot draw over it;
   - `Window::removeNativeView` detaches it without destroying the application-owned view.

Record the exact macOS version, display mode (SDR/HDR), and whether the window is sandboxed.

### 2026-11-24 result

- `--toolbar` at 960pt: AppKit shows the overflow chevron; the custom separator stays visible between
  Open and the flexible space rather than being merged away.
- Fullscreen: the window becomes 1920x1134 on the 1920x1200 secondary display. The content view and
  backing size update; the gallery page itself is a fixed 960x640 demo layout, so it remains
  top-left rather than stretching.
- Fullscreen auto-hide (`Window::setToolbarAutoHideInFullScreen`, default on): the toolbar hides on
  entry, appears when the pointer reaches the top edge, and hides again after the pointer moves back
  into the content. Moving the pointer to the other display does not always deliver a mouseExited to
  the fullscreen view; moving inside the view is the reliable path.
- Content insets: `Window::setSafeAreaChangedHandler` fires when titlebar/toolbar visibility changes.
  A custom fullSize content root can offset itself there. In fullscreen the window frame itself can
  move below the toolbar, so `safeAreaInsets().top` is often 0 even while the toolbar is visible;
  the handler is the reliable production hook.
- `--native-disabled` was valid for the 2026-11-24 build, when the AppKit `Native*` wrappers still
  existed; it is a no-op after `e0f6b1e` removed them.
- `--ime-demo` + SCIM Pinyin: the multiline TextInput showed the candidate window (`你好`, `你好吗`, …)
  and Space committed `你好`; the final field contains `中文输入\n第二行你好`. This verifies real
  candidate-window and commit handling in the Cocoa NSTextInputClient path.

## 6d. Platform extensions

The macOS `CocoaWindowExtension` implements all platform capability interfaces; these steps cover the
parts a headless test cannot see. Use `Window::extension<T>()` or the `ui_demo` integration.

1. `platform::Taskbar`: set `Normal`, `Indeterminate`, `Paused` and `Error` progress and confirm the
   Dock tile draws the bar over the app icon; set an overlay icon and clear it. The Dock has no
   thumbnail toolbar, so `setThumbnailButtons` is intentionally a no-op.
2. `platform::NativeMenuBar`: install a custom top-level menu and a child with `Cmd+Shift+T`, confirm
   the menu appears before Window, the shortcut is rendered, and `clearMenuBar` removes only the
   generated items. A title matching File/Edit/View/Window appends to that standard menu.
3. `platform::CaptureExclusion`: set `NSWindowSharingNone`, try a screen capture, then clear it and
   confirm the window is capturable again.
4. `platform::PowerEvents`: lock/unlock the session and sleep/wake the display; record the delivered
   `SessionLock`/`SessionUnlock`/`Suspend`/`Resume`/`DisplayChange` events.
5. `platform::AccessibilityAnnouncement`: with VoiceOver enabled, announce a message and confirm it is
   spoken; `CORAL_UI_AX=0` must suppress it.
6. `platform::TextServices`: `active()` is true while the window content view provides
   `NSTextInputClient`; the CJK IME steps in 6c remain the real text-services acceptance.
7. `platform::Backdrop`: `Mica` should look like the under-window material and `Acrylic` like the HUD
   material; this is a material mapping, not Windows' exact composition.

## 6e. Portable macOS services

1. `TrayIcon`: create one with `TrayIcon::create`, confirm the `NSStatusItem` appears in the menu bar,
   the tooltip works, a click fires the click handler and pops the configured menu, and the icon
   disappears when the object is destroyed.
2. `SingleInstance`: launch two processes with the same id or use the native smoke; the second
   process's `activate({file})` must raise the first process's `setOpenFilesHandler`, and an empty
   activation must raise `setReopenHandler`.
3. `showColorDialog`: confirm the modal `NSColorPanel` exposes OK/Cancel, OK returns the selected
   colour, Cancel returns `accepted=false`, and alpha is preserved or forced opaque per options.
   `pickScreenColor` should show the system magnifier and return the selected pixel; Escape cancels.
4. `ProcessStats` / `Locale::system()`: print both and compare with Activity Monitor and System
   Settings → Language & Region.
5. `Clipboard`: copy RTF and an application-private MIME from one CoralUI process and paste in
   another; confirm `formats()` lists both and bytes round-trip. Drag a `DragPayload::promisedFiles`
   item to Finder and confirm the promised file is written; drag a promised item from another app
   into a `DropZone` and confirm `onFilesDropped` receives the materialized path.

## 6f. 2026-12-01 real desktop acceptance

This pass ran on a real WindowServer session (two displays; the demo opened on the secondary display).
The app was launched with:

```sh
open -n out/examples/ui/ui_demo.app --args --acceptance --platform-services --toolbar --full-size
```

Verified:

- the base gallery renders through the native `CAMetalLayer` and accepts WindowServer compositing;
- the unified toolbar and full-size content layout render together;
- `platform::NativeMenuBar` installs an `Acceptance` menu before `Window`; the acceptance pass found
  and fixed an AppKit detail where a menu-bar item takes its visible title from its submenu, not the
  `NSMenuItem`;
- `ui_native_ax_smoke` exercises the NSAccessibility tree, IME, toolbar/popover, `TrayIcon`,
  `SingleInstance`, `ProcessStats`, `Locale::system()` and the platform extension interfaces on the
  same desktop session.

Still human-only in this pass:

- the tray item's menu/click behavior and the Dock progress/overlay appearance (the Dock is on the
  other display and the status item is not reliably visible in a still capture);
- the modal `NSColorPanel` OK/Cancel path;
- `PowerEvents` suspend/session/display transitions;
- VoiceOver, real CJK candidate windows, Finder multi-file drag-out, print panel and notification
  authorization.

![Real WindowServer gallery](images/macos-desktop-acceptance-base.png)

![Unified toolbar and full-size content](images/macos-desktop-acceptance-toolbar.png)

![Native menu bar with the Acceptance menu](images/macos-desktop-acceptance-menubar.png)

## 7. Font panel and share sheet

1. Cmd+Shift+G: choose a font; the console prints `font-panel: face=... size=...`.
2. Cmd+Shift+S: choose Copy and run `pbpaste` to confirm the text; choose another service to verify delivery.

![macOS material and focus-ring acceptance](images/macos-material-acceptance.png)

## Status

The programmatic tests pass locally. A run on 2026-11-24 launched the demo and captured the window
with `screencapture -l`: a pure-zero clear initially made root-level `TextLayer`s disappear because
subpixel text wrote colour channels but not alpha. `TextPainter` now disables subpixel masks on
non-opaque targets and uses the alpha-bearing grayscale path, so `--acceptance` renders the title,
subtitle and footer correctly with an exactly-zero clear.

The native smoke also opens/closes `NSFontPanel`, drives a real font selection through
`setSelectedFont` + `changeFont:`, opens `NSSharingServicePicker`, and prints the window to a PDF
with `printToFile`. The print panel's own Print/Cancel buttons and the notification authorization
prompt still need a human click; record the macOS version, display/EDR headroom and each step's
result.

## 6g. 2026-12-02 desktop acceptance: tray, Dock, file panel

Launched the current bundle directly on the secondary display:

```sh
cmake-build-debug/examples/ui/ui_demo.app/Contents/MacOS/ui_demo --platform-services --toolbar
```

Verified:

- `NativeMenuBar`: the menu bar shows `Coral UI Demo / File / Edit / View / Acceptance / Window`;
  `Acceptance → Reload gallery` is clickable and closes the menu.
- `TrayIcon`: the status item is visible, the tooltip reads `CoralUI platform services acceptance`,
  the menu shows `Open / Quit`, and choosing `Quit` terminates the demo.
- `Taskbar`: after re-registering the rebuilt bundle with `lsregister -f`, the Dock shows the Coral
  app icon and the 40% progress bar. The app icon is cached by LaunchServices, so replacing an
  existing `.app` may require `lsregister -f` (or a versioned bundle path) before the Dock updates.
- `showFileDialog --bookmark-panel`: the native open panel appears on the active display, browses
  the filesystem and `Cancel` returns cleanly after activating the app after panel creation.

Issues found and fixed in this pass:

- `mouseEntered:` crashed in `[NSEvent subtype]`; tablet detection now checks the event type before
  querying `subtype` (`WindowCocoa.mm`).
- A status item with `setMenu` did not open reliably through the custom `popUpStatusItemMenu:` path;
  it now uses `NSStatusItem.menu` plus an `NSMenuDelegate` for the click callback.
- The empty-path tray fallback used the full app icon as a template, producing an anonymous white
  square; it now uses the template-friendly `c.circle` SF Symbol.
- Launch-time native file panels could run behind the previously active app; `showPlatformFileDialog`
  and `showNativeAlert` now activate the app first.

Still human-only after this pass:

- `NSColorPanel` OK/Cancel and `NSColorSampler` magnifier interaction;
- `PowerEvents` suspend/session/display transitions;
- VoiceOver live announcements/focus, CJK candidate window, Finder promise drags and notification
  authorization;
- Dock indeterminate animation (Normal 40% was captured).

![Dock icon and progress](images/macos-desktop-acceptance-dock.png)

![Status item menu](images/macos-desktop-acceptance-tray.png)

![Native open panel](images/macos-desktop-acceptance-filepanel.png)

![Acceptance menu open](images/macos-desktop-acceptance-acceptance-menu.png)

## 6h. Native Sheet acceptance

Launch the one-level sheet demo:

```sh
open -n cmake-build-debug/examples/ui/ui_demo.app --args --sheet-demo --toolbar
```

`ui_demo` creates a second `Window`, gives it a `Dialog` content root and presents it from the
gallery window with `Window::presentAsSheet()`. The parent keeps the sheet alive and the completion
runs once.

Expected:

- the parent dims and its controls stop accepting input;
- the sheet is an AppKit `NSWindow` whose `sheetParent` is the gallery window;
- `Cancel`/`Accept` call `sheet->dismissSheet(...)` and report `0`/`1` to the completion;
- closing the parent first dismisses the sheet and any nested sheet;
- `--nested-sheet-demo` presents a second sheet from the first; the native smoke also verifies the
  `sheetParent` chain and completion order.

The 2026-12-02 pass confirmed the AppKit sheet attachment, dimmed parent, `sheetParent` relation,
content rendering, pointer delivery into the sheet, and programmatic plus pointer-driven
`dismissSheet` completion. The sheet is bound to its parent frame loop before presentation, so
input reaches the child `Window` even though the child does not own its own run loop. On the current
macOS 26 WindowServer the system renders the sheet as a centered card. The native smoke covers
`dismissSheet`/completion programmatically; real keyboard focus/Esc behavior still needs a human
pass.

`presentAsSheet()` returns false for a second sheet on the same parent and for a window that is
already a sheet or already owns a sheet. Nested sheets are supported; `dismissSheet()` cascades from
the outermost parent. The headless and non-Cocoa fallback keeps the same parent/modal ownership
state without native attachment.

The Cocoa sheet canvas is made non-opaque before presentation. The native WindowServer still paints
its own sheet material/shadow, so a transparent sheet is not completely chrome-free; for a dialog
that should visually own the sheet, disable the Dialog scrim and let it fill the bounds:

```cpp
dialog->setDimmed(false);
dialog->setFillsBounds(true);
```

The `--sheet-demo` path uses that combination. This avoids the previous dark margin between the
system sheet card and the centered Dialog panel. Dialog messages are laid out with `TextLayout`, so
long copy wraps and grows the panel instead of drawing past the panel edge. The sheet window also
disables its AppKit shadow; the remaining rounded surface is drawn by the filling Dialog, not by a
separate system card. `Window::presentAsSheet()` focuses the first focusable control in the sheet;
the native smoke covers `NSWindow.sheetParent`, nested sheets, completion order and async close.

![Native AppKit sheet](images/macos-desktop-acceptance-sheet.png)

![Nested AppKit sheets](images/macos-desktop-acceptance-nested-sheet.png)

## 6i. Recent documents

`Application::addRecentDocument(path)` and `clearRecentDocuments()` use
`NSDocumentController` on macOS. They are intentionally application-level: a `Window` can be
represented by a file, but only the application knows whether the file belongs in the system recent
list.

Expected:

- `addRecentDocument("/tmp/example.coral")` adds the URL to the application's recent documents;
- a non-empty `Window::markDocumentSaved(path)` leaves the edited dot cleared and the represented
  file set; the product may then call `Application::addRecentDocument(path)`;
- `clearRecentDocuments()` clears the platform list.

Windows already provides the shell Jump List through
`ui/platform/win32/JumpList.h` (`SHAddToRecentDocs` / `clearJumpList`), and
`Application::addRecentDocument` now forwards to it. Linux recent-file integration and a custom Open
Recent menu for the framework's non-NSDocument windows remain follow-up work.

## 6j. Document close flow

Launch:

```sh
open -n cmake-build-debug/examples/ui/ui_demo.app --args --document-demo --toolbar
```

The gallery is marked edited. Close it with the window close button or Cmd+W; the close request
opens a native sheet with `Cancel`, `Discard`, and `Save`.

- `Cancel` completes the close handler with `false`, so the window stays open;
- `Discard` completes with `true` and closes without writing;
- `Save` writes `/tmp/coral-document.txt`, calls `markDocumentSaved(path)`, adds the path to the
  macOS recent-documents list and closes.

The sheet uses the same `Dialog::setDimmed(false)` + `setFillsBounds(true)` styling as the sheet
demo, and the first sheet control receives focus.

![Document close sheet](images/macos-desktop-acceptance-document-close.png)
