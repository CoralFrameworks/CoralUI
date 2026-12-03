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

#include "AtspiBridge.h"

namespace coral::ui::detail {

std::unique_ptr<AtspiBridge> createAtspiBridge(std::function<AccessibilityNode()>,
    AccessibilityActionInvoker, std::string) {
  // A Linux build without libdbus has no accessibility bus to publish to; the window still works,
  // it just has no AT-SPI tree.
  return nullptr;
}

} // namespace coral::ui::detail
