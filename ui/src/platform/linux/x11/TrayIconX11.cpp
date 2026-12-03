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

#include "../TrayIconBackend.h"

#include "../X11Handles.h"

#include <coral/graphics/Data.h>
#include <coral/graphics/Image.h>

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <poll.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace coral::ui::detail {
namespace {

constexpr int kIconSize = 22;
constexpr int kMenuRowHeight = 24;
constexpr int kMenuSeparatorHeight = 8;
constexpr int kMenuWidth = 180;

graphics::Image loadImage(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) return {};
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
    std::istreambuf_iterator<char>());
  if (bytes.empty()) return {};
  return graphics::Image::decode(graphics::Data::makeCopy(bytes));
}

} // namespace

struct X11TrayIconState {
  explicit X11TrayIconState(std::string icon, std::string tip)
      : iconPath(std::move(icon)), tooltip(std::move(tip)) {}

  ~X11TrayIconState() {
    running.store(false, std::memory_order_release);
    if (thread.joinable()) thread.join();
    // The window belongs to the display: release it first, then the connection.
    window.reset();
    display.reset();
  }

  bool initialize() {
    display.reset(XOpenDisplay(nullptr));
    if (!display) return false;
    const int screen = DefaultScreen(display.get());
    root = RootWindow(display.get(), screen);
    const std::string selectionName = "_NET_SYSTEM_TRAY_S" + std::to_string(screen);
    systemTrayAtom = XInternAtom(display.get(), selectionName.c_str(), False);
    opcodeAtom = XInternAtom(display.get(), "_NET_SYSTEM_TRAY_OPCODE", False);
    xEmbedInfoAtom = XInternAtom(display.get(), "_XEMBED_INFO", False);
    trayOwner = XGetSelectionOwner(display.get(), systemTrayAtom);
    if (trayOwner == None) return false;

    XSetWindowAttributes attributes{};
    attributes.override_redirect = True;
    attributes.event_mask = ExposureMask | ButtonPressMask | ButtonReleaseMask |
      StructureNotifyMask | EnterWindowMask;
    window.reset(XCreateWindow(display.get(), root, 0, 0, kIconSize, kIconSize, 0,
      CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWEventMask, &attributes));
    if (!window) return false;
    XStoreName(display.get(), window.get(), tooltip.c_str());
    const unsigned long embedInfo[2] = { 0, 1 };
    XChangeProperty(display.get(), window.get(), xEmbedInfoAtom, XA_CARDINAL, 32, PropModeReplace,
      reinterpret_cast<const unsigned char*>(embedInfo), 2);
    sendDock();
    XMapWindow(display.get(), window.get());
    iconDirty = true;
    running.store(true, std::memory_order_release);
    thread = std::thread([this] { run(); });
    return true;
  }

  void sendDock() {
    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.window = trayOwner;
    event.xclient.message_type = opcodeAtom;
    event.xclient.format = 32;
    event.xclient.data.l[0] = CurrentTime;
    event.xclient.data.l[1] = 0; // SYSTEM_TRAY_REQUEST_DOCK
    event.xclient.data.l[2] = static_cast<long>(window.get());
    XSendEvent(display.get(), trayOwner, False, NoEventMask, &event);
    XFlush(display.get());
  }

  void run() {
    while (running.load(std::memory_order_acquire)) {
      while (XPending(display.get()) > 0) {
        XEvent event{};
        XNextEvent(display.get(), &event);
        handle(event);
      }
      applyPending();
      struct pollfd descriptor{};
      descriptor.fd = ConnectionNumber(display.get());
      descriptor.events = POLLIN;
      ::poll(&descriptor, 1, 50);
    }
  }

  void applyPending() {
    bool redraw = false;
    bool mapChanged = false;
    bool visibleNow = true;
    std::string title;
    {
      const std::lock_guard lock(mutex);
      if (iconDirty) {
        iconDirty = false;
        redraw = true;
      }
      if (tooltipDirty) {
        tooltipDirty = false;
        title = tooltip;
      }
      if (visibilityDirty) {
        visibilityDirty = false;
        mapChanged = true;
        visibleNow = visible;
      }
    }
    if (!title.empty()) XStoreName(display.get(), window.get(), title.c_str());
    if (mapChanged) {
      if (visibleNow) XMapWindow(display.get(), window.get());
      else XUnmapWindow(display.get(), window.get());
    }
    if (redraw) drawIcon();
  }

  void drawIcon() {
    std::string path;
    {
      const std::lock_guard lock(mutex);
      path = iconPath;
    }
    const graphics::Image image = loadImage(path);
    if (image.isEmpty()) {
      XSetWindowBackground(display.get(), window.get(), 0x003A6EA5);
      XClearWindow(display.get(), window.get());
      return;
    }
    const int width = kIconSize;
    const int height = kIconSize;
    linuxdetail::UniqueX11Image ximage(XCreateImage(display.get(),
      DefaultVisual(display.get(), DefaultScreen(display.get())),
      DefaultDepth(display.get(), DefaultScreen(display.get())), ZPixmap, 0, nullptr, width, height, 32, 0));
    if (!ximage) return;
    const graphics::Pixmap source = image.makePixmap();
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        const int sx = std::min(image.width() - 1, x * image.width() / width);
        const int sy = std::min(image.height() - 1, y * image.height() / height);
        const uint32_t argb = source.getPixelARGB32(sx, sy);
        const unsigned long pixel = ((argb >> 16) & 0xFFu) << 16 |
          ((argb >> 8) & 0xFFu) << 8 | (argb & 0xFFu);
        XPutPixel(ximage.get(), x, y, pixel);
      }
    }
    // A failed pixmap or GC used to be used anyway; both are checked now that they own themselves.
    linuxdetail::UniqueX11Pixmap pixmap(display.get(), XCreatePixmap(display.get(), window.get(), width, height,
      DefaultDepth(display.get(), DefaultScreen(display.get()))));
    if (!pixmap) return;
    linuxdetail::UniqueX11Gc gc(display.get(), XCreateGC(display.get(), pixmap.get(), 0, nullptr));
    if (!gc) return;
    XPutImage(display.get(), pixmap.get(), gc.get(), ximage.get(), 0, 0, 0, 0, width, height);
    XSetWindowBackgroundPixmap(display.get(), window.get(), pixmap.get());
    XClearWindow(display.get(), window.get());
    XFlush(display.get());
  }

  void handle(const XEvent& event) {
    if (event.type == Expose) {
      drawIcon();
      return;
    }
    if (event.type == ButtonPress) {
      if (event.xbutton.button == Button1) {
        std::function<void()> callback;
        {
          const std::lock_guard lock(mutex);
          callback = clickHandler;
        }
        if (callback) callback();
      } else if (event.xbutton.button == Button3) {
        showMenu();
      }
    }
  }

  void showMenu() {
    std::vector<TrayMenuItem> entries;
    std::function<void(uint32_t)> callback;
    {
      const std::lock_guard lock(mutex);
      entries = menu;
      callback = menuHandler;
    }
    if (entries.empty()) return;
    int height = 0;
    for (const TrayMenuItem& item: entries) {
      height += item.separator ? kMenuSeparatorHeight : kMenuRowHeight;
    }
    XWindowAttributes rootAttributes{};
    XGetWindowAttributes(display.get(), root, &rootAttributes);
    int rootX = 0;
    int rootY = 0;
    ::Window child = 0;
    int windowX = 0;
    int windowY = 0;
    unsigned int mask = 0;
    XQueryPointer(display.get(), root, &root, &child, &rootX, &rootY, &windowX, &windowY, &mask);
    const int x = std::min(rootX, rootAttributes.width - kMenuWidth);
    const int y = std::min(rootY, rootAttributes.height - height);

    XSetWindowAttributes attributes{};
    attributes.override_redirect = True;
    attributes.background_pixel = 0x00202020;
    attributes.event_mask = ExposureMask | ButtonReleaseMask | ButtonPressMask;
    linuxdetail::UniqueX11Window popup(display.get(), XCreateWindow(display.get(), root, std::max(0, x),
      std::max(0, y), kMenuWidth, height, 1, CopyFromParent, InputOutput, CopyFromParent,
      CWOverrideRedirect | CWBackPixel | CWEventMask, &attributes));
    if (!popup) return;
    XStoreName(display.get(), popup.get(), "Coral tray menu");
    XGrabPointer(display.get(), popup.get(), True, ButtonReleaseMask | ButtonPressMask, GrabModeAsync,
      GrabModeAsync, None, None, CurrentTime);
    XMapRaised(display.get(), popup.get());
    XFlush(display.get());

    bool open = true;
    while (open && running.load(std::memory_order_acquire)) {
      while (XPending(display.get()) > 0) {
        XEvent event{};
        XNextEvent(display.get(), &event);
        if (event.type == Expose) {
          linuxdetail::UniqueX11Gc gc(display.get(), XCreateGC(display.get(), popup.get(), 0, nullptr));
          if (!gc) continue;
          XSetForeground(display.get(), gc.get(), 0x00E0E0E0);
          int row = 0;
          for (const TrayMenuItem& item: entries) {
            const int rowHeight = item.separator ? kMenuSeparatorHeight : kMenuRowHeight;
            if (item.separator) {
              XSetForeground(display.get(), gc.get(), 0x00606060);
              XDrawLine(display.get(), popup.get(), gc.get(), 8, row + rowHeight / 2, kMenuWidth - 8,
                row + rowHeight / 2);
              XSetForeground(display.get(), gc.get(), 0x00E0E0E0);
            } else {
              const std::string label = item.checked ? "* " + item.label : item.label;
              XDrawString(display.get(), popup.get(), gc.get(), 22, row + 16, label.c_str(),
                static_cast<int>(label.size()));
            }
            row += rowHeight;
          }
        } else if (event.type == ButtonRelease) {
          const int localY = event.xbutton.y;
          int row = 0;
          for (const TrayMenuItem& item: entries) {
            const int rowHeight = item.separator ? kMenuSeparatorHeight : kMenuRowHeight;
            if (!item.separator && localY >= row && localY < row + rowHeight) {
              if (item.enabled && callback) callback(item.id);
              open = false;
              break;
            }
            row += rowHeight;
          }
          if (event.xbutton.window != popup.get()) open = false;
        } else if (event.type == ButtonPress && event.xbutton.window != popup.get()) {
          open = false;
        }
      }
      if (!open) break;
      struct pollfd descriptor{};
      descriptor.fd = ConnectionNumber(display.get());
      descriptor.events = POLLIN;
      ::poll(&descriptor, 1, 50);
    }
    XUngrabPointer(display.get(), CurrentTime);
    popup.reset();
    XFlush(display.get());
  }

    linuxdetail::UniqueX11Display display;
  ::Window root = 0;
  linuxdetail::UniqueX11Window window;
  ::Window trayOwner = 0;
  Atom systemTrayAtom = 0;
  Atom opcodeAtom = 0;
  Atom xEmbedInfoAtom = 0;
  std::thread thread;
  std::atomic<bool> running{ false };
  std::mutex mutex;
  std::string iconPath;
  std::string tooltip;
  bool iconDirty = false;
  bool tooltipDirty = false;
  bool visibilityDirty = false;
  bool visible = true;
  std::vector<TrayMenuItem> menu;
  std::function<void(uint32_t)> menuHandler;
  std::function<void()> clickHandler;
};


class X11TrayIconBackend final : public TrayIconBackend {
 public:
  X11TrayIconBackend(std::string icon, std::string tooltip)
      : state(std::make_unique<X11TrayIconState>(std::move(icon), std::move(tooltip))) {
    started = state->initialize();
  }

  [[nodiscard]] bool startedSuccessfully() const { return started; }

  bool setIcon(const std::string_view iconPath) override {
    const std::lock_guard lock(state->mutex);
    state->iconPath = std::string(iconPath);
    state->iconDirty = true;
    return true;
  }

  bool setTooltip(const std::string_view tooltip) override {
    const std::lock_guard lock(state->mutex);
    state->tooltip = std::string(tooltip);
    state->tooltipDirty = true;
    return true;
  }

  bool setMenu(std::vector<TrayMenuItem> items,
    std::function<void(uint32_t)> handler) override {
    const std::lock_guard lock(state->mutex);
    state->menu = std::move(items);
    state->menuHandler = std::move(handler);
    return true;
  }

  void setClickHandler(std::function<void()> handler) override {
    const std::lock_guard lock(state->mutex);
    state->clickHandler = std::move(handler);
  }

  void setVisible(const bool visible) override {
    const std::lock_guard lock(state->mutex);
    state->visible = visible;
    state->visibilityDirty = true;
  }

 private:
  std::unique_ptr<X11TrayIconState> state;
  bool started = false;
};

std::unique_ptr<TrayIconBackend> createX11TrayIconBackend(const std::string_view iconPath,
  const std::string_view tooltip) {
  auto backend = std::make_unique<X11TrayIconBackend>(std::string(iconPath), std::string(tooltip));
  if (!backend->startedSuccessfully()) return nullptr;
  return backend;
}

} // namespace coral::ui::detail