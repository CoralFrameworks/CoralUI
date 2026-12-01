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

#ifndef CORAL_UI_SINGLEINSTANCE_H
#define CORAL_UI_SINGLEINSTANCE_H

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace coral::ui {

/**
 * A process-wide single-instance guard with open-file/reopen forwarding.
 *
 * The first `acquire` owns the instance; later processes forward their file arguments and exit.
 * Windows uses a named mutex plus a hidden top-level message window and WM_COPYDATA. macOS uses a
 * file lock for primary ownership and `NSDistributedNotificationCenter` for activation. Other
 * platforms return null until a native activation protocol is implemented; the application can
 * then fall back to its normal command-line handling.
 *
 * Register `setOpenFilesHandler`/`setReopenHandler` before calling `activate` on a secondary
 * instance, because activation is synchronous.
 */
class SingleInstance final {
 public:
  struct Impl;

  static std::unique_ptr<SingleInstance> acquire(std::string_view id);
  ~SingleInstance();

  SingleInstance(const SingleInstance&) = delete;
  SingleInstance& operator=(const SingleInstance&) = delete;

  /** True for the process that owns the instance. */
  [[nodiscard]] bool isPrimary() const noexcept;

  /**
   * Sends @p files to the primary process and raises its reopen handler.
   *
   * On the primary, the handlers are invoked directly. An empty list invokes the reopen handler.
   */
  bool activate(const std::vector<std::string>& files = {});

 private:
  explicit SingleInstance(std::unique_ptr<Impl> impl);

  std::unique_ptr<Impl> mImpl;
};

} // namespace coral::ui

#endif // CORAL_UI_SINGLEINSTANCE_H
