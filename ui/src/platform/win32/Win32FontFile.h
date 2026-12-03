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

#ifndef CORAL_UI_WIN32_FONTFILE_H
#define CORAL_UI_WIN32_FONTFILE_H

#include <memory>
#include <string>
#include <string_view>

namespace graphics {
class Font;
} // namespace graphics

namespace coral::ui::win32detail {

/** Resolve a Windows font family name ("Segoe UI") to its installed font file. */
[[nodiscard]] std::wstring fontFilePathForFamily(std::wstring_view family);

/** Load a system font family at @p pointSize, or null when the family/file is unavailable. */
[[nodiscard]] std::shared_ptr<const graphics::Font> fontForFamily(std::wstring_view family,
  float pointSize);

} // namespace coral::ui::win32detail

#endif // CORAL_UI_WIN32_FONTFILE_H
