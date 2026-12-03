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

#ifndef CORAL_UI_SHELLINTEGRATION_H
#define CORAL_UI_SHELLINTEGRATION_H

#include <string>
#include <string_view>

namespace coral::ui {

/**
 * One per-user file association or URL protocol registration.
 *
 * `extension` is ".coral" (a leading dot is optional) for a file association, or "coral" for a URL
 * protocol. `arguments` is appended to the quoted executable; the default opens the passed path.
 */
struct ShellAssociation {
  std::string extension;
  std::string progId;
  std::string description;
  /** Empty means the current executable. */
  std::string executable;
  /** Defaults to `"%1"` for files and `"%1"` for URLs. */
  std::string arguments;
  /** Optional icon path; defaults to the executable. */
  std::string iconPath;
};

/**
 * Registers a file association under the current user's `Software\Classes`.
 *
 * The function never requests elevation and does not change the machine-wide default handler; the
 * user still chooses the default app. @return false outside Windows or when the registry write fails.
 */
[[nodiscard]] bool registerFileAssociation(const ShellAssociation& association);

/** Removes the extension key and the ProgID created by `registerFileAssociation`. */
[[nodiscard]] bool unregisterFileAssociation(std::string_view extension,
  std::string_view progId = {});

/** Registers a URL protocol handler such as `coral://open...` under the current user. */
[[nodiscard]] bool registerUrlProtocol(const ShellAssociation& association);

/** Removes a URL protocol handler and its ProgID. */
[[nodiscard]] bool unregisterUrlProtocol(std::string_view scheme,
  std::string_view progId = {});

/** Tells Explorer that associations changed so the shell refreshes its caches. */
void notifyShellAssociationsChanged();

} // namespace coral::ui

#endif // CORAL_UI_SHELLINTEGRATION_H
