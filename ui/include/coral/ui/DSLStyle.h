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

#ifndef CORAL_UI_DSLSTYLE_H
#define CORAL_UI_DSLSTYLE_H

#include <coral/ui/Style.h>
#include <coral/ui/Theme.h>

#include <memory>

namespace coral::ui::dsl {

/**
 * The default named styles for DSL controls.
 *
 * Install it on the window with `Window::setStyleSheet`; a control names one through
 * `ButtonOptions::styleName` (for example "button.primary"). The sheet is built from @p theme, so
 * rebuild it when the window theme changes.
 */
[[nodiscard]] std::shared_ptr<const StyleSheet> defaultStyleSheet(const Theme& theme);

} // namespace coral::ui::dsl

#endif // CORAL_UI_DSLSTYLE_H
