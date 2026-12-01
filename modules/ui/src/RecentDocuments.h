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

#ifndef CORAL_UI_RECENTDOCUMENTS_H
#define CORAL_UI_RECENTDOCUMENTS_H

#include <string_view>

namespace coral::ui::detail {

/** Platform hook for Application::addRecentDocument; no-op where unsupported. */
void addRecentDocument(std::string_view path);
/** Platform hook for Application::clearRecentDocuments; no-op where unsupported. */
void clearRecentDocuments();

} // namespace coral::ui::detail

#endif // CORAL_UI_RECENTDOCUMENTS_H
