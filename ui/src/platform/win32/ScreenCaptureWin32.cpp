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

#include <coral/ui/ScreenCapture.h>

namespace coral::ui {

// Windows does not gate desktop screen capture behind a per-app permission prompt. Report granted so
// a caller can use Windows Graphics Capture / GDI capture without a macOS-style permission dance.
ScreenCaptureAccess screenCaptureAccess() noexcept {
  return ScreenCaptureAccess::Granted;
}

bool requestScreenCaptureAccess() {
  return true;
}

} // namespace coral::ui
