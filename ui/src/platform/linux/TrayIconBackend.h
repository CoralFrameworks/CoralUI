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

#ifndef CORAL_UI_TRAY_ICON_BACKEND_H
#define CORAL_UI_TRAY_ICON_BACKEND_H

#include <coral/ui/TrayIcon.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace coral::ui::detail {

class TrayIconBackend {
 public:
  virtual ~TrayIconBackend() = default;
  virtual bool setIcon(std::string_view iconPath) = 0;
  virtual bool setTooltip(std::string_view tooltip) = 0;
  virtual bool setMenu(std::vector<TrayMenuItem> items,
    std::function<void(uint32_t)> handler) = 0;
  virtual void setClickHandler(std::function<void()> handler) = 0;
  virtual void setVisible(bool visible) = 0;
};

std::unique_ptr<TrayIconBackend> createX11TrayIconBackend(std::string_view iconPath,
  std::string_view tooltip);
std::unique_ptr<TrayIconBackend> createWaylandTrayIconBackend(std::string_view iconPath,
  std::string_view tooltip);

} // namespace coral::ui::detail

#endif // CORAL_UI_TRAY_ICON_BACKEND_H