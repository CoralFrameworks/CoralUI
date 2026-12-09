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

#include "TrayIconBackend.h"

#include <cstdlib>
#include <memory>
#include <string>

namespace coral::ui {

struct TrayIcon::Impl {
  std::unique_ptr<detail::TrayIconBackend> backend;
};

TrayIcon::TrayIcon(std::unique_ptr<Impl> impl) : mImpl(std::move(impl)) {}
TrayIcon::~TrayIcon() = default;

std::unique_ptr<TrayIcon> TrayIcon::create(const std::string_view iconPath,
  const std::string_view tooltip) {
  // StatusNotifierItem (org.kde.StatusNotifierWatcher) is the desktop-independent tray protocol: KDE,
  // GNOME with the AppIndicator extension, and every session that hosts the watcher service accept
  // it over D-Bus, whether the session is X11 or Wayland. Try it first in both session types; the
  // legacy XEmbed tray is the fallback for a bare X11 desktop without a StatusNotifier host. The
  // previous order only asked for it under Wayland, so a GNOME X11 session silently lost the icon
  // even though its AppIndicator extension could have shown it.
  std::unique_ptr<detail::TrayIconBackend> backend =
    detail::createWaylandTrayIconBackend(iconPath, tooltip);
  if (backend == nullptr) backend = detail::createX11TrayIconBackend(iconPath, tooltip);
  if (backend == nullptr) return nullptr;
  auto impl = std::make_unique<Impl>();
  impl->backend = std::move(backend);
  return std::unique_ptr<TrayIcon>(new TrayIcon(std::move(impl)));
}

bool TrayIcon::setIcon(const std::string_view iconPath) {
  return mImpl != nullptr && mImpl->backend != nullptr && mImpl->backend->setIcon(iconPath);
}

bool TrayIcon::setTooltip(const std::string_view tooltip) {
  return mImpl != nullptr && mImpl->backend != nullptr && mImpl->backend->setTooltip(tooltip);
}

bool TrayIcon::setMenu(std::vector<TrayMenuItem> items,
  std::function<void(uint32_t)> handler) {
  return mImpl != nullptr && mImpl->backend != nullptr &&
    mImpl->backend->setMenu(std::move(items), std::move(handler));
}

void TrayIcon::setClickHandler(std::function<void()> handler) {
  if (mImpl != nullptr && mImpl->backend != nullptr) {
    mImpl->backend->setClickHandler(std::move(handler));
  }
}

void TrayIcon::setVisible(const bool visible) {
  if (mImpl != nullptr && mImpl->backend != nullptr) mImpl->backend->setVisible(visible);
}

} // namespace coral::ui
