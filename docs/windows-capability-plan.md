# Windows capability status

This document tracks the Windows desktop-framework boundary after the native-services pass. The
cross-platform controls remain the product UI; the `Native*` wrappers have been removed on Windows and macOS.
`NativeViewLayer` remains the generic host for application-owned HWNDs. System popups (menus,
file/color/font dialogs, notifications, print) remain platform services.

## Implemented

| Area | Status | Entry point |
|---|---|---|
| Native window and GPU surface | Win32 `WS_OVERLAPPEDWINDOW`, per-monitor v2 DPI | `Window` |
| Headless and raster fallback | Raster used when a headless Auto surface has no GPU | `Window::create` |
| Client-side chrome | `WM_NCCALCSIZE` / `WM_NCHITTEST`, DWM dark title and rounded corners | `WindowChrome` |
| DWM backdrop | Optional Mica / Acrylic through `DWMWA_SYSTEMBACKDROP_TYPE` | `Window::setBackdrop` |
| Window opacity | `WS_EX_LAYERED` + `SetLayeredWindowAttributes`; removed at 1.0 | `Window::setOpacity` |
| Window icon | Owned `HICON`, loaded with `LoadImageW` | `Window::setIcon` |
| Taskbar progress | `ITaskbarList3`, TaskbarButtonCreated handshake | `Window::setTaskbarProgress` |
| Taskbar overlay icon | `ITaskbarList3::SetOverlayIcon` with owned HICON | `Window::setTaskbarOverlayIcon` |\n| Thumbnail toolbar | `ITaskbarList3::ThumbBarAddButtons` / `ThumbBarUpdateButtons` | `Window::setTaskbarThumbnailButtons` |
| Window capture | Windows Graphics Capture frame readback with PrintWindow/BitBlt fallback; capture exclusion via display affinity | `platform::WindowCapture`, `platform::CaptureExclusion` |
| Attention request | `FlashWindowEx` | `Window::requestUserAttention` |
| Native context menu | `TrackPopupMenuEx`, nested items and checked/disabled state | `Window::showNativeContextMenu` |
| Native menu bar | `HMENU`, accelerator table (`ACCEL`), `WM_COMMAND` routing | `Window::setNativeMenuBar` |
| Native print | `PrintDlg` and GDI printer DC | `Window::printWindow` |
| Print to file | Microsoft Print to PDF, default-printer fallback | `Window::printToFile` |
| Clipboard | UTF-8 text, CF_HTML, PNG, RTF, CF_DIB/CF_DIBV5 (image/bmp), registered custom MIME, HDROP, promised `CFSTR_FILEDESCRIPTORW`/`CFSTR_FILECONTENTS` | `Clipboard` |
| File dialogs | `IFileOpenDialog`/`IFileSaveDialog`, including `FOS_PICKFOLDERS` | `showFileDialog` |\n| Shell associations | Per-user file extensions and URL protocols under `Software\\Classes`, plus `SHChangeNotify` | `ShellAssociation`, `registerFileAssociation`, `registerUrlProtocol` |
| Native alerts | `TaskDialogIndirect`, `MessageBoxW` fallback | `showNativeAlert` |
| System UI font | Registry-resolved shell face, Segoe UI fallback | `systemUIFont` |
| System symbols | Segoe Fluent Icons / Segoe MDL2 Assets rasterised through GDI | `systemSymbolImage` |
| Color panel | `ChooseColorW` | `showColorPanel` |
| Font panel | `ChooseFontW` + installed-font resolution | `showFontPanel` |
| Spell checking | Windows Spell Checking API, COM/UTF-16 RAII | `spellCheck` |
| Notifications | WinRT `ToastNotificationManager`; notification-area fallback; click activation callback | `postUserNotification` |
| Screen-capture access | Windows has no per-app prompt; reports Granted | `screenCaptureAccess` |
| System locale/input changes | `WM_SETTINGCHANGE` / `WM_INPUTLANGCHANGE` | `SystemSettings`, `InputSource` |
| Gestures | `WM_GESTURE` zoom/rotate/pan into `GestureEvent` | `Window::gesture` |
| Drag and drop | OLE drop target, pointer-threshold `DragSource` and drag-out | `DragPayload` |
| Accessibility | UI Automation provider including ExpandCollapse, Window, Transform, DropTarget and Drag; `LiveSetting` and live announcements | `Accessibility`, `Window::announceAccessibility` |
| Tray icon | Owned NOTIFYICONDATA, HICON and HMENU with click/menu callbacks | `TrayIcon` |\n| Jump List | Recent documents, custom tasks and clear through `ICustomDestinationList`; Start-menu AUMID shortcut helper | `addJumpListRecentDocument`, `setJumpListTasks`, `clearJumpList`, `registerAppUserModelShortcut` |\n| Single instance | Named mutex + hidden `WM_COPYDATA` activation window | `SingleInstance::acquire` |
| Power/session | Suspend/resume, session lock/unlock and display changes | `Window::setPowerEventHandler` |\n| Session end | `WM_QUERYENDSESSION` honors the shared terminate veto | `setShouldTerminateHandler` |
| Crash reporting | minidump + text report | `installCrashReporter` |

### Default-enablement checklist

TSF stays opt-in until all of the following hold:

1. `Window::Options::textServices` initialisation is verified on a real desktop session.
2. A manual IME matrix passes for Chinese, Japanese and Korean input, including candidate
   selection, composition cancel, commit, and focus changes between text fields.
3. `TsfInput` falls back to IMM32 cleanly when thread-manager activation fails.
4. Composition tests cover at least start/update/end and target commit deferral.
5. No accessibility, clipboard, notification or window-service regression appears in the Windows
   CI suite.
## Remaining Windows gaps

These are product-level or platform-service gaps, not regressions in the cross-platform widgets.

- **TSF input**: an opt-in TSF client now exists. Set `Window::Options::textServices = true` (or `CORAL_UI_TSF=1`) to create the
  `ITfThreadMgr`/`ITfDocumentMgr`/`ITfContext` and route the focused `TextInput` through
  `TsfTextStore` (`ITextStoreACP`). The default remains IMM32. `ITfContextOwnerCompositionSink` now forwards composition text to the
  focused editor as a marked preedit; candidate anchoring is supplied through `ITextStoreACP::GetTextExt`; candidate-window behaviour and
  commit/cancel edge cases still need real desktop IME testing.
- **Notification identity**: `registerAppUserModelShortcut` can create the Start-menu shortcut with\n  `PKEY_AppUserModel_ID`; the caller still owns choosing the AUMID, installing/updating the helper,\n  and calling `setAppUserModelId` before creating windows. Package identity remains an installer\n  concern.\n- **Taskbar extras**: recent documents, custom Jump List tasks and clearing are exposed through
  `ui/platform/win32/JumpList.h`; `Application::addRecentDocument` /
  `Application::clearRecentDocuments` cover the portable recent-document service. The Win32 advanced
  entry point is `addJumpListRecentDocument`; `clearRecentDocuments` uses the shell recent list and
  does not delete custom tasks. User-pinned Jump List items remain shell-owned.
  Progress, attention, overlay icons, thumbnail toolbar and tray icons are implemented.
- **Mica / Acrylic**: available through `Window::setBackdrop` on Windows 11 22H2+; the caller still
  owns the transparent content/clear-colour choice.
- **Application lifecycle**: `setOpenFilesHandler` and `setReopenHandler` are still macOS AppKit
  paths, but Windows secondary processes can forward files/reopen through `SingleInstance`.
- **Screen capture data**: window capture is `PrintWindow`/`BitBlt`; a Windows Graphics Capture
  helper for protected/occluded windows is not exposed yet.
- **Accessibility depth**: `DragSource` reports `IsGrabbed` and its own provider through
  `GetGrabbedItems` while a drag is active; custom controls can opt in with
  `setAccessibleDragSource(true)`. DropTarget, Window, Transform and ExpandCollapse are mapped.
  Application-owned child HWNDs still own their own UIA tree.
- **System symbol vocabulary**: Windows accepts curated SF-name aliases and explicit `u:E713` /
  `0xE713` codepoint escapes for arbitrary Segoe glyphs; arbitrary SF Symbol names do not resolve.
- **Legacy Native* controls**: the Windows and macOS wrappers are removed. Application-owned native
  views still use `NativeViewLayer` and its airspace limits.
- **Clipboard depth**: RTF and arbitrary registered MIME names now round-trip; `CF_DIB`/`CF_DIBV5`\n  and promised/virtual files are still not produced, and the OLE drop target still accepts only files, text\n  and HTML.\n- **Shell install depth**: per-user file associations and URL protocols are registered; default-app\n  selection, machine-wide registration, protocol activation arguments and installer/uninstaller\n  integration remain product/installer work.\n- **Native menu depth**: keyboard accelerators are rendered and routed through `TranslateAccelerator`.\n  Icons and a dark owner-drawn menu appearance are still not implemented.\n- **Platform-native component set**: there is no Win32 equivalent for a native color well or
  segmented control; the cross-platform `ColorPicker` and `SegmentedControl` remain the portable
  choice.

## CI notes

The GitHub Windows runner has no Vulkan loader and no OpenGL 4.1 context. Headless Auto windows fall
back to the CPU raster sink, and tests that assert GPU recording skip when that fallback is active.
`UiWin32.*` covers the services that can run headlessly; native window tests skip without a desktop.
