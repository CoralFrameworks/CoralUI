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

#include <coral/ui/CrashReporter.h>

#include "CrashReporterPlatform.h"
#include "CrashReporterState.h"

#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <execinfo.h>
#include <fcntl.h>
#include <sys/utsname.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <string>

namespace coral::ui::detail {

namespace {

constexpr int kCrashSignals[] = { SIGSEGV, SIGABRT, SIGFPE, SIGILL, SIGBUS };
constexpr size_t kCrashSignalCount = sizeof(kCrashSignals) / sizeof(kCrashSignals[0]);
struct sigaction gPreviousActions[kCrashSignalCount]{};
bool gInstalled = false;
char gReportDirectory[1024] = {};
char gContextBuffer[4096] = {};
size_t gContextLength = 0;

void writeAll(const int descriptor, const char* text, const size_t length) {
  size_t written = 0;
  while (written < length) {
    const ssize_t count = ::write(descriptor, text + written, length - written);
    if (count <= 0) return;
    written += static_cast<size_t>(count);
  }
}

void writeLiteral(const int descriptor, const char* text) {
  writeAll(descriptor, text, std::strlen(text));
}

void handleSignal(const int signal) {
  char path[1200];
  const char* directory = gReportDirectory;
  const size_t directoryLength = std::strlen(directory);
  const bool needsSeparator = directoryLength > 0 && directory[directoryLength - 1] != '/';
  const long pid = static_cast<long>(::getpid());
  const long seconds = static_cast<long>(std::chrono::duration_cast<std::chrono::seconds>(
    std::chrono::system_clock::now().time_since_epoch()).count());
  std::snprintf(path, sizeof(path), "%s%scrash-%ld-%ld.txt", directory, needsSeparator ? "/" : "",
    pid, seconds);

  const int descriptor = ::open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (descriptor < 0) {
    ::signal(signal, SIG_DFL);
    ::raise(signal);
    return;
  }
  writeLiteral(descriptor, "coral ui crash report\n");
  char line[64];
  std::snprintf(line, sizeof(line), "pid %ld\n", pid);
  writeLiteral(descriptor, line);
  std::snprintf(line, sizeof(line), "signal %d\n", signal);
  writeLiteral(descriptor, line);
  if (gContextLength > 0) {
    writeLiteral(descriptor, "context\n");
    writeAll(descriptor, gContextBuffer, gContextLength);
    writeLiteral(descriptor, "\n");
  }
  writeLiteral(descriptor, "backtrace\n");
  void* frames[64];
  const int frameCount = ::backtrace(frames, 64);
  if (frameCount > 0) ::backtrace_symbols_fd(frames, frameCount, descriptor);
  ::close(descriptor);
  ::signal(signal, SIG_DFL);
  ::raise(signal);
}

void handleSignalAction(const int signal, siginfo_t*, void*) {
  handleSignal(signal);
}

} // namespace

bool installCrashHandler() {
  {
    const std::lock_guard<std::mutex> lock(crashReporterState.mutex);
    std::snprintf(gReportDirectory, sizeof(gReportDirectory), "%s",
      crashReporterState.options.directory.c_str());
    gContextLength = std::min(crashReporterState.context.size(), sizeof(gContextBuffer) - 1);
    std::memcpy(gContextBuffer, crashReporterState.context.data(), gContextLength);
    gContextBuffer[gContextLength] = '\0';
  }
  if (gInstalled) return true;
  struct sigaction action {};
  action.sa_sigaction = &handleSignalAction;
  sigemptyset(&action.sa_mask);
  action.sa_flags = SA_SIGINFO | SA_RESETHAND;
  bool installed = true;
  for (size_t index = 0; index < kCrashSignalCount; ++index) {
    if (::sigaction(kCrashSignals[index], &action, &gPreviousActions[index]) != 0) {
      installed = false;
    }
  }
  gInstalled = installed;
  return installed;
}

void uninstallCrashHandler() {
  if (!gInstalled) return;
  for (size_t index = 0; index < kCrashSignalCount; ++index) {
    ::sigaction(kCrashSignals[index], &gPreviousActions[index], nullptr);
  }
  gInstalled = false;
}

void setPlatformCrashContext(const std::string_view context) {
  gContextLength = std::min(context.size(), sizeof(gContextBuffer) - 1);
  std::memcpy(gContextBuffer, context.data(), gContextLength);
  gContextBuffer[gContextLength] = '\0';
}

bool writePlatformMiniDump(const std::string&) {
  return false;
}

unsigned long platformProcessId() {
  return static_cast<unsigned long>(::getpid());
}

std::string platformSystemDescription() {
  struct utsname info {};
  if (::uname(&info) == 0) return std::string(info.sysname) + " " + info.release;
  return "unknown";
}

} // namespace coral::ui::detail
