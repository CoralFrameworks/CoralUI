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

#include <coral/ui/InputSource.h>

#if defined(CORAL_UI_X11)
#include <X11/XKBlib.h>
#include <X11/Xlib.h>

#include "X11Handles.h"
#endif

#include <string>

namespace coral::ui {

KeyboardInputSource currentKeyboardInputSource() {
#if defined(CORAL_UI_X11)
  // One short-lived connection: the wrapper closes it on every return path, including the error
  // ones that used to repeat `XCloseDisplay` by hand.
  linuxdetail::UniqueX11Display display(XOpenDisplay(nullptr));
  if (!display) return {};

  XkbStateRec state{};
  if (XkbGetState(display.get(), XkbUseCoreKbd, &state) != Success) {
    return {};
  }

  std::string groupName;
  XkbDescPtr description = XkbGetKeyboard(display.get(), XkbGBN_AllComponentsMask, XkbUseCoreKbd);
  if (description != nullptr && description->names != nullptr &&
      state.group < XkbNumKbdGroups) {
    const Atom atom = description->names->groups[state.group];
    if (atom != None) {
      char* name = XGetAtomName(display.get(), atom);
      if (name != nullptr) {
        groupName = name;
        XFree(name);
      }
    }
  }
  if (description != nullptr) XkbFreeKeyboard(description, XkbAllComponentsMask, True);

  KeyboardInputSource source;
  source.id = groupName.empty() ? "group-" + std::to_string(state.group)
    : "group-" + std::to_string(state.group) + ":" + groupName;
  source.name = groupName.empty() ? "Layout " + std::to_string(state.group + 1) : groupName;
  return source;
#else
  // A Wayland-only build reads the compositor's layout through the text-input protocol, which is
  // part of the window backend's IME path rather than a portable XKB query.
  return {};
#endif
}

void setInputSourceChangedHandler(std::function<void()>) {
  // XKB state-change events are delivered on the display connection owned by the window backend.
  // This service opens its own short-lived connection to answer `currentKeyboardInputSource()`;
  // wiring a handler would mean selecting XkbStateNotify on the window connection and dispatching
  // it from the frame loop, which is a window-backend concern rather than a portable-service one.
}

bool supportsInputSourceMonitoring() noexcept {
  return false;
}

} // namespace coral::ui
