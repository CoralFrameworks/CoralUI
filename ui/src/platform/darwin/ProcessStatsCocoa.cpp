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

#include <libproc.h>
#include <mach/mach.h>
#include <sys/proc_info.h>
#include <unistd.h>

#include <cstdint>

namespace coral::ui {

ProcessStatistics processStatistics() {
  ProcessStatistics stats;

  // `phys_footprint` is the number Activity Monitor calls "Memory"; resident size alone excludes
  // compressed pages and includes shared pages, so it is kept as the working-set fallback.
  task_vm_info_data_t vmInfo{};
  mach_msg_type_number_t vmCount = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&vmInfo),
        &vmCount) == KERN_SUCCESS) {
    stats.privateBytes = static_cast<uint64_t>(vmInfo.phys_footprint);
  }

  proc_taskinfo taskInfo{};
  const int taskBytes = proc_pidinfo(getpid(), PROC_PIDTASKINFO, 0, &taskInfo,
    PROC_PIDTASKINFO_SIZE);
  if (taskBytes == PROC_PIDTASKINFO_SIZE) {
    stats.workingSetBytes = static_cast<uint64_t>(taskInfo.pti_resident_size);
    if (stats.privateBytes == 0) {
      stats.privateBytes = static_cast<uint64_t>(taskInfo.pti_virtual_size);
    }
  }

  const int fdBytes = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, nullptr, 0);
  if (fdBytes > 0) {
    stats.handles = static_cast<uint32_t>(fdBytes / PROC_PIDLISTFD_SIZE);
  }
  return stats;
}

} // namespace coral::ui
