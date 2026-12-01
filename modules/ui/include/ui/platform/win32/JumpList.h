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

#ifndef CORAL_UI_JUMPLIST_H
#define CORAL_UI_JUMPLIST_H

#include <string>
#include <string_view>
#include <vector>

namespace coral::ui {

/**
 * Sets the process AppUserModelID used by Jump Lists, notifications and taskbar identity.
 *
 * Call once before creating windows. Windows only; other platforms keep the value in the
 * application's own manifest/shortcut.
 */
[[nodiscard]] bool setAppUserModelId(std::string_view id);

/**
 * Creates or replaces the Start-menu shortcut that gives an unpackaged process its taskbar,
 * Jump List and Toast identity.
 *
 * Windows stores the shortcut under the user's Programs folder and sets
 * `PKEY_AppUserModel_ID`. Call `setAppUserModelId` as well so the running process uses the same id.
 * An empty @p executable means the current executable. @return false outside Windows or when the
 * shell cannot create the shortcut.
 */
[[nodiscard]] bool registerAppUserModelShortcut(std::string_view id, std::string_view displayName,
  std::string_view executable = {}, std::string_view arguments = {});
/** A custom Jump List task shown below the recent-document category. */
struct JumpListTask {
  std::string title;
  std::string path;
  std::string arguments;
  std::string iconPath;
};

/**
 * Replaces the application's custom Jump List tasks.
 *
 * Windows builds an `ICustomDestinationList` from shell links and their `PKEY_Title`; recent
 * documents added with `addJumpListRecentDocument` remain in the shell-owned category.
 */
[[nodiscard]] bool setJumpListTasks(std::vector<JumpListTask> tasks);
/**
 * Adds a recent document to the shell's Jump List.
 *
 * Windows uses `SHAddToRecentDocs`, so the shell owns the list and updates it as documents are
 * opened. Other platforms return false.
 */
[[nodiscard]] bool addJumpListRecentDocument(std::string_view path);

/** Removes the current application's Jump List, including its recent-document category. */
[[nodiscard]] bool clearJumpList();

} // namespace coral::ui

#endif // CORAL_UI_JUMPLIST_H
