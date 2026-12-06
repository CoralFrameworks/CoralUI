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
  // `setTexture()` path.
  // The Windows (D3D11 shared texture) and Linux (GL texture / dmabuf) sinks are the next ports;
  // both need a producer-side surface type before the copy has a handle to import.
  (void) device;
  return nullptr;
}

} // namespace coral::view::detail
