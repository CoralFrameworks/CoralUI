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

#include "../LinuxWindowCapture.h"

#include <coral/ui/Window.h>

#include <coral/graphics/Bitmap.h>

#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <cstdint>
#include <memory>

namespace coral::ui::linux_platform::x11 {

namespace {

struct DisplayCloser {
  void operator()(Display* display) const {
    if (display != nullptr) XCloseDisplay(display);
  }
};

struct ImageDestroyer {
  void operator()(XImage* image) const {
    if (image != nullptr) XDestroyImage(image);
  }
};

uint8_t channel(const unsigned long pixel, const unsigned long mask) {
  if (mask == 0) return 0;
  int shift = 0;
  unsigned long value = mask;
  while ((value & 1u) == 0) {
    value >>= 1;
    ++shift;
  }
  const unsigned long maximum = mask >> shift;
  if (maximum == 0) return 0;
  return static_cast<uint8_t>(((pixel & mask) >> shift) * 255u / maximum);
}

} // namespace

bool capture(const Window& window, graphics::Bitmap* out) {
  if (out == nullptr || window.nativePlatform() != Window::NativePlatform::X11) return false;
  const auto xid = reinterpret_cast<::Window>(window.nativeHandle());
  if (xid == 0) return false;
  std::unique_ptr<Display, DisplayCloser> display(XOpenDisplay(nullptr));
  if (display == nullptr) return false;
  XWindowAttributes attributes{};
  if (XGetWindowAttributes(display.get(), xid, &attributes) == 0) return false;
  if (attributes.width <= 0 || attributes.height <= 0) return false;
  if (attributes.map_state != IsViewable) return false;
  std::unique_ptr<XImage, ImageDestroyer> image(XGetImage(display.get(), xid, 0, 0,
    static_cast<unsigned int>(attributes.width), static_cast<unsigned int>(attributes.height),
    AllPlanes, ZPixmap));
  if (image == nullptr) return false;
  graphics::Bitmap bitmap = graphics::Bitmap::allocate(attributes.width, attributes.height);
  if (bitmap.isEmpty()) return false;
  graphics::Pixmap pixels = bitmap.makePixmap();
  const unsigned long redMask = attributes.visual != nullptr ? attributes.visual->red_mask : 0;
  const unsigned long greenMask = attributes.visual != nullptr ? attributes.visual->green_mask : 0;
  const unsigned long blueMask = attributes.visual != nullptr ? attributes.visual->blue_mask : 0;
  for (int y = 0; y < attributes.height; ++y) {
    for (int x = 0; x < attributes.width; ++x) {
      const unsigned long pixel = XGetPixel(image.get(), x, y);
      pixels.setPixelARGB32(x, y, 0xFF000000u |
        (static_cast<uint32_t>(channel(pixel, redMask)) << 16) |
        (static_cast<uint32_t>(channel(pixel, greenMask)) << 8) |
        static_cast<uint32_t>(channel(pixel, blueMask)));
    }
  }
  *out = std::move(bitmap);
  return true;
}

} // namespace coral::ui::linux_platform::x11