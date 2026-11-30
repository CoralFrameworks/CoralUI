# Platform-ifdef audit

CoralUI is still pre-release, so common code should not contain platform branches. Platform code
belongs in `src/platform/<platform>/` and is selected by CMake.

## Rules

1. `include/ui/` outside `include/ui/platform/` contains no `#if` on `_WIN32`, `__APPLE__`, or
   `__linux__`.
2. Common translation units contain no platform-specific implementation. They call a small platform
   function declared in a common private header, or use a `WindowExtension` capability.
3. Platform-only public headers live under `include/ui/platform/<platform>/`.
4. `#ifndef` include guards are not platform branches.
5. CMake's `if (WIN32)` / `if (APPLE)` source selection is expected and is not part of this audit.

## Current status

The following common files were split in `f94cfe5`:

| Was | Now |
|---|---|
| `src/ColorDialog.cpp` | `src/platform/win32/ColorDialogWin32.cpp` + `src/ColorDialogFallback.cpp` |
| `src/ProcessStats.cpp` with Win32/Linux branches | common formatter + `ProcessStatsWin32.cpp` / `ProcessStatsLinux.cpp` / `ProcessStatsFallback.cpp` |
| `src/SystemLocale.cpp` with a Win32 branch | `SystemLocaleWin32.cpp` / `SystemLocaleFallback.cpp` |

Public `Window` platform methods were also removed from the common API: taskbar, native menus,
capture exclusion, backdrop, power events and accessibility announcements are now reached through
`Window::extension<T>()`. `Menu::showAt` uses `platform::NativeContextMenu`, and the tests use the
extension interfaces.

## Remaining common-code branches

None. `CrashReporter.cpp` was split into a common state/report layer plus
`src/platform/win32/CrashReporterWin32.cpp` and `src/platform/CrashReporterPosix.cpp`; the common
source now contains no `_WIN32`, `__APPLE__` or `__linux__` branch.

`Win32DragOut.h` no longer carries a redundant `_WIN32` wrapper; it is a Win32-only header under
`include/ui/platform/win32/`.
## Audit command

```powershell
$files = Get-ChildItem modules/ui/include/ui -Recurse -File -Filter *.h |
  Where-Object { $_.FullName -notmatch '\\platform\\' }
$files += Get-ChildItem modules/ui/src -Recurse -File -Include *.cpp,*.h |
  Where-Object { $_.FullName -notmatch '\\src\\platform\\' }
$files | Select-String -Pattern '#\s*(if|elif|ifdef|ifndef)\s+.*(_WIN32|__APPLE__|__linux__|CORAL_UI_(HAS|ENABLE|USE|ON|WINDOWS|APPLE|LINUX))' |
  Where-Object { $_.Line -notmatch '#ifndef CORAL_UI_' }
```

This command should report no common source or header branch.
