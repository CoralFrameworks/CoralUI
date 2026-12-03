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

#include <cstdio>

namespace coral::ui {

std::string formatProcessStatistics(const ProcessStatistics& statistics) {
  char buffer[160];
  std::snprintf(buffer, sizeof(buffer), "mem %.1f MiB  private %.1f MiB  handles %u",
    static_cast<double>(statistics.workingSetBytes) / (1024.0 * 1024.0),
    static_cast<double>(statistics.privateBytes) / (1024.0 * 1024.0), statistics.handles);
  return buffer;
}

} // namespace coral::ui