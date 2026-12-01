# macOS shell integration and Dock menu

macOS has no runtime registry equivalent to Windows `Software\Classes`. File associations, URL
schemes and document types are declared **in the app bundle's `Info.plist`**, and LaunchServices
resolves them when the bundle is registered. CoralUI exposes the runtime half through
`ApplicationLifecycle` and the Dock menu; the declarations are a packaging concern.

## Info.plist declarations

The demo bundle template is `examples/ui/Info.plist.in`. A product adds the declarations it needs:

```xml
<key>CFBundleDocumentTypes</key>
<array>
  <dict>
    <key>CFBundleTypeName</key>
    <string>Coral document</string>
    <key>CFBundleTypeRole</key>
    <string>Editor</string>
    <key>LSHandlerRank</key>
    <string>Owner</string>
    <key>LSItemContentTypes</key>
    <array>
      <string>com.coral.document</string>
    </array>
  </dict>
</array>

<key>UTExportedTypeDeclarations</key>
<array>
  <dict>
    <key>UTTypeIdentifier</key>
    <string>com.coral.document</string>
    <key>UTTypeDescription</key>
    <string>Coral document</string>
    <key>UTTypeConformsTo</key>
    <array>
      <string>public.data</string>
    </array>
    <key>UTTypeTagSpecification</key>
    <dict>
      <key>public.filename-extension</key>
      <array>
        <string>coral</string>
      </array>
    </dict>
  </dict>
</array>

<key>CFBundleURLTypes</key>
<array>
  <dict>
    <key>CFBundleURLName</key>
    <string>com.coral.app</string>
    <key>CFBundleURLSchemes</key>
    <array>
      <string>coral</string>
    </array>
  </dict>
</array>
```

Then route the LaunchServices events:

```cpp
coral::ui::setOpenFilesHandler([](std::vector<std::string> files) {
  // Finder double-click / "Open With" / `open -a CoralUI file.coral`
});

coral::ui::setReopenHandler([] {
  // Dock click with no visible window
});
```

`CoralAppDelegate` already forwards `application:openFiles:`, `application:openURLs:` and
`applicationShouldHandleReopen:hasVisibleWindows:` to those handlers. A URL scheme arrives through
`application:openURLs:` as a file URL string (for example `coral://open?path=...`).

## Dock menu

macOS's Dock menu is the platform analogue of a Windows Jump List. CoralUI generates it from
`CommandRegistry`: commands with `CommandRegistry::Info{title, group, order, icon}` appear under their
group in `applicationDockMenu:`; the registry's enabled/checked state is mirrored. There is no
separate portable JumpList API for macOS, and recent documents are an application concern.

## Verification

```sh
# File association / document open
open -a out/examples/ui/ui_demo.app /tmp/sample.coral

# URL scheme
open "coral://open?path=/tmp/sample.coral"

# Dock menu: right-click the Dock icon and confirm the CommandRegistry groups/items.
```

LaunchServices caches declarations. After changing `Info.plist`, rebuild the `.app`, move it to a new
path or touch it, and run `lsregister -f <path>` when necessary.

## What is intentionally not in CoralUI

- Registering file types at runtime (macOS does not expose a supported per-user API).
- Replacing the Dock menu with an arbitrary menu tree (the AppKit delegate owns it; use
  `CommandRegistry::Info`).
- A portable custom-JumpList API. `Application::addRecentDocument` is the portable recent-document
  service; the Windows `JumpList.h` custom tasks/clear API remains Win32-only.
