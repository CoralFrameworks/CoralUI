# Platform API contract

Read this file before adding a platform capability or a platform-specific service. The platform
plans and acceptance checklists describe implementations; this file is the source of truth for
**which public API owns a capability**.

## Three API layers

### 1. Portable services

A portable service lives in `include/ui/` outside `include/ui/platform/`, is callable from shared
code, and has a fallback on every platform. A fallback may return `false`, an empty value, or do
nothing. Do not expose a platform type from a portable service.

Examples:

- `Window`, `Application`, `Clipboard`, `FileDialog`, `Notification`, `TrayIcon`, `SingleInstance`
- `Application::addRecentDocument` / `Application::clearRecentDocuments`

### 2. Cross-platform capability interfaces

A capability that only some backends can provide lives in `include/ui/platform/<Capability>.h` and is
reached through `Window::extension<T>()`. A null extension is a capability answer, not an error.
Platform backends implement the interface in `platform::win32::Win32WindowExtension`,
`platform::cocoa::CocoaWindowExtension` or `platform::linux_platform::LinuxWindowExtension`.

Examples: `platform::Taskbar`, `platform::NativeMenuBar`, `platform::NativeContextMenu`,
`platform::WindowCapture`, `platform::CaptureExclusion`, `platform::Backdrop`,
`platform::PowerEvents`, `platform::AccessibilityAnnouncement`, `platform::TextServices`.

These interfaces are portable types; the backend behind the extension is not.

### 3. Platform-only advanced APIs

An operation with no portable equivalent stays under
`include/ui/platform/<platform>/`. Shared code must not include these headers. Use them only from
code that is already platform-specific, and name the capability explicitly so it cannot be confused
with a portable service.

Current platform-only APIs:

- `ui/platform/win32/JumpList.h` — custom Jump List tasks, AUMID shortcut and the advanced
  `addJumpListRecentDocument` / `clearJumpList` entry points;
- `ui/platform/win32/ShellIntegration.h` — Win32 file/URL registry writes;
- `ui/platform/win32/Win32DragOut.h` — Win32 OLE drag-out;
- `include/ui/platform/cocoa/`, `include/ui/platform/linux/` — backend extension classes. Products
  normally reach capabilities through the portable interfaces in layer 2.

## Current ownership matrix

| Capability | Portable API | Cross-platform interface | Platform-only advanced API | Linux fallback |
|---|---|---|---|---|
| Recent documents | `Application::addRecentDocument`, `clearRecentDocuments` | — | Win32 `addJumpListRecentDocument`; macOS `NSDocumentController` | No-op |
| Custom Jump List / Dock menu | — | — | Win32 `setJumpListTasks`; macOS `CommandRegistry` Dock menu | No-op / custom menu |
| Taskbar progress/overlay | — | `platform::Taskbar` | — | Not exposed |
| Native menu bar | — | `platform::NativeMenuBar` | — | Custom `MenuBar` only |
| Native context menu | — | `platform::NativeContextMenu` | — | Custom `Menu` only |
| Window capture | — | `platform::WindowCapture` | — | X11; Wayland same-process |
| Capture exclusion | — | `platform::CaptureExclusion` | — | Not exposed |
| Backdrop/material | — | `platform::Backdrop` | — | Not exposed |
| Power/session events | — | `platform::PowerEvents` | — | logind |
| Accessibility announcement | — | `platform::AccessibilityAnnouncement` | — | AT-SPI |
| Text services/IME | — | `platform::TextServices` | — | Backend IME |
| Shell file/URL associations | — | — | Win32 `ShellIntegration.h`; macOS Info.plist / `ApplicationLifecycle` | Packaging concern |
| Drag-out | — | — | Win32 `Win32DragOut.h` | XDND / Wayland data device |

## Adding or changing a capability

1. Search this file and the platform plans first. Do not add a second entry point for an existing
   capability.
2. If every platform can support it, add a portable service with fallbacks.
3. If only some backends can support it, add a capability interface under `ui/platform/` and
   implement it from each backend's extension.
4. Only if there is genuinely no portable equivalent, add a platform-only advanced API under
   `ui/platform/<platform>/`; use an unprefixed platform namespace and a capability-qualified name.
5. Update this matrix, the affected platform plan and the manual acceptance checklist in the same
   change.
6. Keep platform branches in CMake and `src/platform/<platform>/`; shared translation units must not
   grow `_WIN32` / `__APPLE__` / `__linux__` branches.

## Recent window/document APIs

These APIs were added together during the sheet/document lifecycle work. Their ownership is:

| Concern | Canonical API | Compatibility / advanced form | Decision |
|---|---|---|---|
| Sheet presentation | `Window::presentAsSheet`, `dismissSheet`, `isSheet`, `sheetParent`, `presentedSheet` | — | One parent-owned API; no platform-specific sheet header |
| Document path | `Window::setRepresentedFile`, `representedFile` | `markDocumentSaved(path)` convenience | `documentPath()` removed; it was a pure alias |
| Document dirty state | `Window::setDocumentEdited`, `isDocumentEdited` | `markDocumentSaved()` clears dirty | `markDocumentEdited()` removed; use `setDocumentEdited(true)` |
| Save completion | `Window::markDocumentSaved(path)` | — | Convenience for path + clear dirty; does not perform file IO |
| Close negotiation | `Window::setCloseRequestHandler` (async) | `setCloseRequestedCallback` (sync, preflight) | Async is canonical; sync remains for `WindowPlatform::canClose()` preflight compatibility |
| Recent documents | `Application::addRecentDocument`, `clearRecentDocuments` | Win32 `addJumpListRecentDocument` | Portable API owns the capability; Win32 function is the advanced shell entry point |
| Custom Jump List | Win32 `setJumpListTasks`, `clearJumpList` | macOS `CommandRegistry` Dock menu | No portable custom-JumpList API; document-specific menu remains platform behavior |
| Sheet visuals | `Dialog::setDimmed`, `setFillsBounds` | — | Dialog owns its surface; no platform-specific style API |

The synchronous close callback cannot be removed yet because `WindowPlatform::canClose()` is a
synchronous veto preflight used by AppKit termination. New code should use
`setCloseRequestHandler`; a later cleanup can express the preflight separately and remove the sync
callback.

## Duplicate audit

The following were duplicates or near-duplicates found while reconciling the platform docs:

| Duplicate | Resolution |
|---|---|
| `win32::addRecentDocument` vs `Application::addRecentDocument` | Renamed the Win32 advanced function to `addJumpListRecentDocument` |
| `Window::documentPath()` vs `representedFile()` | Removed `documentPath()` |
| `Window::markDocumentEdited()` vs `setDocumentEdited(true)` | Removed `markDocumentEdited()` |
| `Application::clearRecentDocuments()` vs `win32::clearJumpList()` | Kept both with different scope: portable recent list vs complete Jump List |
| `platform::WindowCapture` vs `screenCaptureAccess()` | Kept both: capture capability vs OS permission state |
| `MenuBar` / `Menu` vs `platform::NativeMenuBar` / `NativeContextMenu` | Kept both: custom-drawn controls vs native menus |
| `platform::Taskbar` extension vs private `Window::setTaskbar*` bridge | Window methods are private compatibility implementation; public API remains the extension |
| `Window::captureWindow` / `supportsWindowCapture` vs `platform::WindowCapture` | **Unresolved duplicate.** Both are public and implemented. Proposed canonical: `platform::WindowCapture` (it also supports target capture); keep `Window::captureWindow` as a portable convenience delegating to it, or remove it in a follow-up. |
| `Window::setBackgroundMaterial` vs `platform::Backdrop` | **Unresolved overlap.** `BackgroundMaterial` is the macOS material detail, `Backdrop` is the cross-platform capability. Proposed: keep `platform::Backdrop` as the capability and move the macOS material enum behind the Cocoa extension. |
| Sync close callback vs async close handler | **Retained for now.** Async is canonical; sync remains for `WindowPlatform::canClose()` preflight. |

## Naming rules

- Portable service: verb first, no platform word (`Application::addRecentDocument`).
- Capability interface: capability noun (`platform::Taskbar`, `platform::NativeMenuBar`).
- Advanced platform API: platform-specific behavior in the name
  (`win32::addJumpListRecentDocument`, `win32::clearJumpList`).
- Do not give a platform-only function the same name as a portable method. The Windows recent-document
  advanced entry point was renamed from `addRecentDocument` to `addJumpListRecentDocument` for this
  reason.

## Related documents

- [platform-extensions.md](platform-extensions.md) — extension model and per-platform coverage.
- [platform-parity-audit.md](platform-parity-audit.md) — current gaps across Windows/Linux/macOS.
- [platform-ifdef-audit.md](platform-ifdef-audit.md) — no-platform-branches rule.
- [windows-capability-plan.md](windows-capability-plan.md) — Win32 implementation details.
- [macOS-capability-plan.md](macOS-capability-plan.md) — AppKit implementation details.
- [macos-shell-integration.md](macos-shell-integration.md) — bundle declarations and Dock menu.


## Open consolidation decisions

These are the remaining API-level decisions before the contract is fully settled:

1. **Window capture**: make `platform::WindowCapture` the only public entry point, with
   `Window::captureWindow` delegating to it (compatibility) or remove the Window method. Tests and
   the demo already exercise both paths.
2. **Backdrop/material**: decide whether `Window::setBackgroundMaterial` remains a portable macOS
   convenience or moves under the Cocoa extension. `platform::Backdrop` already covers the
   cross-platform Mica/Acrylic/None contract.
3. **Synchronous close**: express the AppKit termination preflight separately from the async close
   handler, then remove `setCloseRequestedCallback`.
4. **Platform-only advanced APIs**: keep `win32::ShellIntegration`, `JumpList` and `Win32DragOut`
   under `ui/platform/win32/`; do not add portable wrappers unless a product needs the operation on
   another platform.

Until those decisions are made, do not add another entry point for the same capability.
