# Native control extensions

CoralUI's cross-platform UI contract is the custom-drawn control set under `ui/`. Platform-native
widget wrappers are not part of that contract.

## NativeViewLayer

`ui/NativeViewLayer.h` is the platform-neutral host for an application-owned native view:

```cpp
auto layer = std::make_shared<NativeViewLayer>(nativeHandle);
layer->setBounds(Rect::MakeLTRB(20.0f, 20.0f, 180.0f, 60.0f));
root->addChild(layer);
```

The generic window API positions it:

```cpp
Window::setNativeViewBounds(void* nativeView, Rect bounds, bool visible)
Window::removeNativeView(void* nativeView)
```

A backend without native-view hooks keeps `NativeViewLayer` inert. The layer only borrows the handle;
the application or platform wrapper owns it.

## Platform wrappers

The Windows `ui/win32/Native*` and macOS `ui/macos/Native*` control wrappers were removed. They were
child-view airspace overlays rather than part of the layer frame, and the cross-platform controls
cover the same use cases. System popups remain platform services: file, colour and font dialogs,
menus, notifications and print.

Linux has no general native-control embedding extension. X11 could host a child window, but Wayland
has no cross-client embedding protocol and GTK4 removed `GtkSocket`/`GtkPlug`.

## Airspace limitations

A native child view is an **airspace overlay**, not a texture composited into the Layer's frame:

- it is always above GPU-rendered content; CoralUI `Popup`/`Overlay`/`Dialog` cannot draw over it;
- opacity, blend mode, scale, rotation, rounded clips and shadows do not apply to it;
- `Window::snapshot`, headless rendering and golden tests do not contain it;
- the platform owns focus, keyboard, IME and its own accessibility tree; CoralUI focus traversal
  does not automatically include it;
- the control uses the system theme and does not follow CoralUI theme tokens;
- DPI changes reposition the child, but fractional-scale and multi-monitor cases need a real
  desktop check.

These limits are why the platform wrappers are gone: a custom-drawn control can participate in the
layer/theme/accessibility system, while a child HWND cannot.

## Rules

1. Do not add a platform-native control to the `coral::ui` namespace.
2. Core controls are always available and custom-drawn; they never return null because a platform
   lacks a native implementation.
3. `NativeViewLayer` is the only platform-neutral native-view primitive. It borrows, positions,
   shows/hides and detaches; it does not destroy a view the application owns.
4. System popups (file/colour/font dialogs, menus, notifications) stay platform services and are
   documented separately in [windows-capability-plan.md](windows-capability-plan.md).

## Related

- [cross-platform-controls.md](cross-platform-controls.md)
- [windows-capability-plan.md](windows-capability-plan.md)
