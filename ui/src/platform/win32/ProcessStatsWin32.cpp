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

#include <coral/ui/ProcessStats.h>

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>

namespace coral::ui {

ProcessStatistics processStatistics() {
  ProcessStatistics stats;
  PROCESS_MEMORY_COUNTERS counters{};
  counters.cb = sizeof(counters);
  if (::GetProcessMemoryInfo(::GetCurrentProcess(), &counters, sizeof(counters)) != FALSE) {
    stats.workingSetBytes = static_cast<uint64_t>(counters.WorkingSetSize);
    stats.privateBytes = static_cast<uint64_t>(counters.PagefileUsage);
  }
  DWORD handles = 0;
  if (::GetProcessHandleCount(::GetCurrentProcess(), &handles) != FALSE) {
    stats.handles = static_cast<uint32_t>(handles);
  }
  return stats;
}

} // namespace coral::ui