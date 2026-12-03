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

#include <coral/ui/Translation.h>

#include <cstdlib>
#include <string>

namespace coral::ui {

namespace {

[[nodiscard]] std::string fromPosixEnvironment() {
  for (const char* name: { "LC_ALL", "LC_MESSAGES", "LANG" }) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') continue;
    std::string tag(value);
    if (const std::size_t cut = tag.find_first_of("."); cut != std::string::npos) tag.resize(cut);
    if (const std::size_t cut = tag.find('@'); cut != std::string::npos) tag.resize(cut);
    for (char& character: tag) {
      if (character == '_') character = '-';
    }
    if (tag == "C" || tag == "POSIX" || tag.empty()) continue;
    return tag;
  }
  return {};
}

} // namespace

Locale Locale::system() {
  const std::string tag = fromPosixEnvironment();
  return tag.empty() ? Locale{} : parse(tag);
}

} // namespace coral::ui