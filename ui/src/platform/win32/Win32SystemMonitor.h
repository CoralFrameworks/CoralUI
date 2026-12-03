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

#ifndef CORAL_UI_WIN32_SYSTEMMONITOR_H
#define CORAL_UI_WIN32_SYSTEMMONITOR_H

namespace coral::ui::detail {

/** Called by WindowWin32 from WM_SETTINGCHANGE on the UI thread. */
void notifySystemLocaleChanged();

/** Called by WindowWin32 from WM_INPUTLANGCHANGE on the UI thread. */
void notifyInputSourceChanged();

} // namespace coral::ui::detail

#endif // CORAL_UI_WIN32_SYSTEMMONITOR_H
