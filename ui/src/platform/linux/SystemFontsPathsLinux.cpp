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

#include "../../SystemFontsPaths.h"

#include <cstdlib>

namespace coral::ui::detail {

std::vector<std::string> systemFontDirectories() {
  // The fontconfig search roots. The per-user directories come first so a user-installed face wins
  // over the distribution copy of the same family.
  std::vector<std::string> directories;
  if (const char* home = std::getenv("HOME")) {
    directories.emplace_back(std::string(home) + "/.local/share/fonts");
    directories.emplace_back(std::string(home) + "/.fonts");
  }
  if (const char* dataHome = std::getenv("XDG_DATA_HOME")) {
    if (*dataHome != '\0') directories.emplace_back(std::string(dataHome) + "/fonts");
  }
  directories.emplace_back("/usr/local/share/fonts");
  directories.emplace_back("/usr/share/fonts");
  return directories;
}

} // namespace coral::ui::detail
