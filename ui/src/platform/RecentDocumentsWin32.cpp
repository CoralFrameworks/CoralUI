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

#include "../RecentDocuments.h"

#include <coral/ui/platform/win32/JumpList.h>

#include <ShlObj.h>

namespace coral::ui::detail {

void addRecentDocument(const std::string_view path) {
  if (path.empty()) return;
  (void) coral::ui::addJumpListRecentDocument(path);
}

void clearRecentDocuments() {
  // Clear the shell-owned recent-document list without deleting custom Jump List tasks.
  SHAddToRecentDocs(SHARD_PIDL, nullptr);
}

} // namespace coral::ui::detail
