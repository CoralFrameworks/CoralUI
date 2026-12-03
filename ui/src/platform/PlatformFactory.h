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

#ifndef CORAL_UI_PLATFORM_FACTORY_H
#define CORAL_UI_PLATFORM_FACTORY_H

#include <coral/ui/Window.h>

#include <coral/backend/Types.h>

#include <memory>
#include <string>

namespace coral::ui::detail {

class WindowPlatform;

[[nodiscard]] std::unique_ptr<WindowPlatform>
createWindowPlatform(const Window::Options& options, backend::Device* sharedDevice, std::string* diagnostics);

[[nodiscard]] std::unique_ptr<WindowPlatform>
createHeadlessPlatform(const Window::Options& options, backend::Device* sharedDevice, std::string* diagnostics);

[[nodiscard]] std::unique_ptr<WindowPlatform>
createRasterPlatform(const Window::Options& options, backend::Device* sharedDevice, std::string* diagnostics);

[[nodiscard]] std::unique_ptr<WindowPlatform>
createWin32Platform(const Window::Options& options, backend::Device* sharedDevice, std::string* diagnostics);

[[nodiscard]] std::unique_ptr<WindowPlatform>
createCocoaPlatform(const Window::Options& options, backend::Device* sharedDevice, std::string* diagnostics);

[[nodiscard]] std::unique_ptr<WindowPlatform>
createX11Platform(const Window::Options& options, backend::Device* sharedDevice, std::string* diagnostics);

[[nodiscard]] std::unique_ptr<WindowPlatform>
createWaylandPlatform(const Window::Options& options, backend::Device* sharedDevice, std::string* diagnostics);

} // namespace coral::ui::detail

#endif // CORAL_UI_PLATFORM_FACTORY_H