/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <ui/CrashReporter.h>

#include "CrashReporterPlatform.h"
#include "CrashReporterState.h"

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "Win32Handles.h"
#include <dbghelp.h>

#include <filesystem>
#include <string>

namespace coral::ui::detail {

namespace {

LPTOP_LEVEL_EXCEPTION_FILTER gPreviousFilter = nullptr;

LONG WINAPI handleUnhandledException(EXCEPTION_POINTERS* info) {
  CrashReporterOptions options;
  {
    const std::lock_guard<std::mutex> lock(crashReporterState.mutex);
    options = crashReporterState.options;
  }
  if (options.writeMiniDump) {
    const std::string path = crashReportPath(".dmp");
    const win32detail::UniqueKernelHandle file(::CreateFileW(
      std::filesystem::u8path(path).wstring().c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
      FILE_ATTRIBUTE_NORMAL, nullptr));
    if (file) {
      MINIDUMP_EXCEPTION_INFORMATION exceptionInfo{};
      exceptionInfo.ThreadId = ::GetCurrentThreadId();
      exceptionInfo.ExceptionPointers = info;
      exceptionInfo.ClientPointers = FALSE;
      ::MiniDumpWriteDump(::GetCurrentProcess(), ::GetCurrentProcessId(), file.get(), MiniDumpNormal,
        info != nullptr ? &exceptionInfo : nullptr, nullptr, nullptr);
    }
  }
  if (options.writeTextReport) writeCrashTextReport(crashReportPath(".txt"));
  return EXCEPTION_EXECUTE_HANDLER;
}

} // namespace

bool installCrashHandler() {
  gPreviousFilter = ::SetUnhandledExceptionFilter(&handleUnhandledException);
  return true;
}

void uninstallCrashHandler() {
  ::SetUnhandledExceptionFilter(gPreviousFilter);
  gPreviousFilter = nullptr;
}

void setPlatformCrashContext(std::string_view) {
}

bool writePlatformMiniDump(const std::string& path) {
  if (path.empty()) return false;
  const HANDLE file = ::CreateFileW(std::filesystem::u8path(path).wstring().c_str(),
    GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  const BOOL written = ::MiniDumpWriteDump(::GetCurrentProcess(), ::GetCurrentProcessId(), file,
    MiniDumpNormal, nullptr, nullptr, nullptr);
  ::CloseHandle(file);
  return written != FALSE;
}

unsigned long platformProcessId() {
  return ::GetCurrentProcessId();
}

std::string platformSystemDescription() {
  const auto readValue = [](const wchar_t* name) -> std::string {
    wchar_t buffer[256] = {};
    DWORD size = sizeof(buffer);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", name,
          RRF_RT_REG_SZ, nullptr, buffer, &size) != ERROR_SUCCESS) {
      return {};
    }
    const int utf8Size = WideCharToMultiByte(CP_UTF8, 0, buffer, -1, nullptr, 0, nullptr, nullptr);
    if (utf8Size <= 1) return {};
    std::string utf8(static_cast<size_t>(utf8Size - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, buffer, -1, utf8.data(), utf8Size - 1, nullptr, nullptr);
    return utf8;
  };
  const std::string product = readValue(L"ProductName");
  const std::string display = readValue(L"DisplayVersion");
  const std::string build = readValue(L"CurrentBuild");
  std::string description = product.empty() ? "Windows" : product;
  if (!display.empty()) description += " " + display;
  if (!build.empty()) description += " (build " + build + ")";
  return description;
}

} // namespace coral::ui::detail
