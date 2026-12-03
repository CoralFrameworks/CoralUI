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

#ifndef CORAL_UI_WIN32_WGCCAPTURE_H
#define CORAL_UI_WIN32_WGCCAPTURE_H

namespace graphics {
class Bitmap;
}

namespace coral::ui::detail {

/** True when the OS exposes Windows Graphics Capture APIs. */
[[nodiscard]] bool graphicsCaptureSupported();

/**
 * Captures the client area through GraphicsCaptureItem/Direct3D11CaptureFramePool.
 *
 * Returns false when WGC is unavailable, the capture item cannot be created, no frame arrives, or
 * the GPU readback fails; the caller falls back to PrintWindow/BitBlt.
 */
[[nodiscard]] bool captureWindowWithGraphicsCapture(void* hwnd, graphics::Bitmap* out);

} // namespace coral::ui::detail

#endif // CORAL_UI_WIN32_WGCCAPTURE_H
