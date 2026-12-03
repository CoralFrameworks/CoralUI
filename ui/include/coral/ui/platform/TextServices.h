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

#ifndef CORAL_UI_PLATFORM_TEXTSERVICES_H
#define CORAL_UI_PLATFORM_TEXTSERVICES_H

namespace coral::ui::platform {

/**
 * Optional platform text-services backend.
 *
 * Windows reports whether the opt-in TSF client is active. macOS reports whether the window's
 * `NSTextInputClient` bridge is installed; that bridge is always on, so this is the macOS analogue
 * of a text-services capability rather than a TSF-style opt-in service.
 */
class TextServices {
 public:
  virtual ~TextServices() = default;
  [[nodiscard]] virtual bool active() const = 0;
};

} // namespace coral::ui::platform

#endif // CORAL_UI_PLATFORM_TEXTSERVICES_H
