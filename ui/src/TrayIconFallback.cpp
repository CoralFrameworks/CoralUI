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

#include <coral/ui/TrayIcon.h>

namespace coral::ui {

struct TrayIcon::Impl {};

TrayIcon::TrayIcon(std::unique_ptr<Impl>) {}
TrayIcon::~TrayIcon() = default;

std::unique_ptr<TrayIcon> TrayIcon::create(const std::string_view, const std::string_view) {
  return nullptr;
}

bool TrayIcon::setIcon(const std::string_view) { return false; }
bool TrayIcon::setTooltip(const std::string_view) { return false; }
bool TrayIcon::setMenu(std::vector<TrayMenuItem>, std::function<void(uint32_t)>) { return false; }
void TrayIcon::setClickHandler(std::function<void()>) {}
void TrayIcon::setVisible(bool) {}

} // namespace coral::ui