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

#ifndef CORAL_UI_SYSTEMFONTSPATHS_H
#define CORAL_UI_SYSTEMFONTSPATHS_H

#include <string>
#include <vector>

namespace coral::ui::detail {

/** Font directories the platform searches for fallback faces. */
[[nodiscard]] std::vector<std::string> systemFontDirectories();

} // namespace coral::ui::detail

#endif // CORAL_UI_SYSTEMFONTSPATHS_H