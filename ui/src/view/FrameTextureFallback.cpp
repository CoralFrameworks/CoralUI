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

#include "FrameTextureInternal.h"

namespace coral::view::detail {

std::unique_ptr<FrameTextureSink> createPlatformFrameTextureSink(backend::Device* device) {
  // The platform ring is what lets a `TextureView` sample a producer's surface without tearing.
  // A backend that has no native-to-RHI import for the platform's frame surface cannot provide it;
  // `TextureView::createFrameTexture` then returns null and the caller keeps the direct
  // `setTexture()` path. This translation unit is the answer for the platforms with no sink of their
  // own (iOS and any platform without a media view backend): Apple, Windows and Linux select their
  // sink in ui/CMakeLists.txt.
  (void) device;
  return nullptr;
}

} // namespace coral::view::detail
