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

#ifndef CORAL_UI_TRAYICON_H
#define CORAL_UI_TRAYICON_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace coral::ui {

/** One entry in a tray icon's context menu. */
struct TrayMenuItem {
  uint32_t id = 0;
  std::string label;
  bool separator = false;
  bool enabled = true;
  bool checked = false;
  /** Optional image path for the menu item; ignored by backends without native menu icons. */
  std::string iconPath;
};

/**
 * A native notification-area icon with a context menu and click callback.
 *
 * Windows creates one hidden message window and owns the NOTIFYICONDATA entry, HICON and HMENU for
 * the tray icon's lifetime. Linux uses X11 XEmbed when a tray owner is available and falls back to
 * the StatusNotifierItem D-Bus protocol on Wayland; it returns null when neither host is running.
 * macOS owns an `NSStatusItem` in the menu bar; a click invokes the click handler and, when a menu
 * is set, also pops that menu (so both callbacks remain usable). The tooltip is also the status
 * button's accessibility label, and menu items may carry an optional icon path.
 */
class TrayIcon final {
 public:
  static std::unique_ptr<TrayIcon> create(std::string_view iconPath,
    std::string_view tooltip = {});
  ~TrayIcon();

  TrayIcon(const TrayIcon&) = delete;
  TrayIcon& operator=(const TrayIcon&) = delete;

  bool setIcon(std::string_view iconPath);
  bool setTooltip(std::string_view tooltip);
  bool setMenu(std::vector<TrayMenuItem> items, std::function<void(uint32_t)> handler = {});
  void setClickHandler(std::function<void()> handler);

  /** Shows or hides the icon without destroying the menu/click handlers. */
  void setVisible(bool visible);

 private:
  struct Impl;
  explicit TrayIcon(std::unique_ptr<Impl> impl);

  std::unique_ptr<Impl> mImpl;
};

} // namespace coral::ui

#endif // CORAL_UI_TRAYICON_H
