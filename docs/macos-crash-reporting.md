# macOS crash reporting

CoralUI's portable crash API is `ui/CrashReporter.h`:

- `installCrashReporter(options)` installs signal handlers for `SIGSEGV`, `SIGABRT`, `SIGFPE`,
  `SIGILL` and `SIGBUS` and writes a text report (context + `backtrace_symbols_fd`) before re-raising
  the signal;
- `setCrashContext` attaches application state to the next report;
- `writeCrashTextReport` and `listCrashReports` are available on macOS;
- `writeMiniDump` returns **false** on macOS, because macOS has no native minidump format and CoralUI
  does not vendor a minidump writer.

## What is not built in

A production crash backend needs one of:

- **Crashpad/Breakpad** linked into the app, with a handler process or in-process minidump writer;
- **Apple crash reports** (`.ips`/`.crash`) collected by the system; these appear in
  `~/Library/Logs/DiagnosticReports` and can be uploaded by the product;
- **MetricKit** on macOS 12+ for hang and crash diagnostics in a shipped app.

`installCrashReporter`'s text report is intentionally best-effort and async-signal-safe; it is not a
replacement for a symbolized minidump. The product should keep the directory writable, attach the
report to its support flow, and symbolize the backtrace against the shipped dSYM.

## Recommended product shape

1. Call `installCrashReporter` early, with `writeMiniDump = false` on macOS.
2. Keep `setCrashContext` current (window/GPU/frame stats).
3. Add Crashpad if minidumps are required; its handler owns the Mach exception ports.
4. Ship dSYMs separately (the packaging scripts already produce an `.app`; notarization/stapling is
   documented in `docs/macos-manual-acceptance.md`).
