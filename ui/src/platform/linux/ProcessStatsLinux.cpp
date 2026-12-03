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

#include <dirent.h>
#include <unistd.h>

#include <cstdio>

namespace coral::ui {

ProcessStatistics processStatistics() {
  ProcessStatistics stats;
  long pages = 0;
  long resident = 0;
  if (FILE* file = std::fopen("/proc/self/statm", "r")) {
    if (std::fscanf(file, "%ld %ld", &pages, &resident) == 2) {
      const long pageSize = ::sysconf(_SC_PAGESIZE);
      if (pageSize > 0 && resident > 0) {
        stats.workingSetBytes = static_cast<uint64_t>(resident) * static_cast<uint64_t>(pageSize);
      }
    }
    std::fclose(file);
  }
  if (FILE* status = std::fopen("/proc/self/status", "r")) {
    char line[256];
    while (std::fgets(line, sizeof(line), status) != nullptr) {
      unsigned long long kilobytes = 0;
      if (std::sscanf(line, "RssAnon: %llu kB", &kilobytes) == 1) {
        stats.privateBytes = static_cast<uint64_t>(kilobytes) * 1024u;
      }
    }
    std::fclose(status);
  }
  if (DIR* directory = ::opendir("/proc/self/fd")) {
    uint32_t count = 0;
    while (::readdir(directory) != nullptr) ++count;
    ::closedir(directory);
    stats.handles = count >= 3 ? count - 3 : 0;
  }
  return stats;
}

} // namespace coral::ui