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

// A macOS native-window smoke for the two pieces that only exist in the AppKit backend:
// the NSAccessibility element tree/actions and the NSTextInputClient text path. A session with no
// window server reports 77 so CTest shows a skip instead of a false pass.

#import <Cocoa/Cocoa.h>

#include <coral/ui/ApplicationLifecycle.h>
#include <coral/ui/Button.h>
#include <coral/ui/ColorLayer.h>
#include <coral/ui/ColorPanel.h>
#include <coral/ui/DatePickerPanel.h>
#include <coral/ui/Command.h>
#include <coral/ui/Flex.h>
#include <coral/ui/FontPanel.h>
#include <array>
#include <filesystem>
#include <coral/ui/InputSource.h>
#include <coral/ui/NativeAlert.h>
#include <coral/ui/NativeViewLayer.h>
#include <coral/ui/Notification.h>
#include <coral/ui/ScreenCapture.h>
#include <coral/ui/SecurityScopedBookmark.h>
#include <coral/ui/SpellCheck.h>
#include <coral/ui/Table.h>
#include <coral/ui/SystemImage.h>
#include <coral/ui/DateFormat.h>
#include <coral/ui/NumberFormat.h>
#include <coral/ui/SystemFonts.h>
#include <coral/ui/SystemSettings.h>
#include <coral/ui/ProcessStats.h>
#include <coral/ui/SingleInstance.h>
#include <coral/ui/TextInput.h>
#include <coral/ui/Translation.h>
#include <coral/ui/TrayIcon.h>
#include <coral/ui/Window.h>
#include <coral/ui/platform/AccessibilityAnnouncement.h>
#include <coral/ui/platform/Backdrop.h>
#include <coral/ui/platform/CaptureExclusion.h>
#include <coral/ui/platform/NativeMenuBar.h>
#include <coral/ui/platform/PowerEvents.h>
#include <coral/ui/platform/Taskbar.h>
#include <coral/ui/platform/TextServices.h>
#include <coral/ui/platform/WindowCapture.h>

#include <cstdio>
#include <memory>
#include <string>

namespace {

NSView* findCoralContentView(NSView* root) {
  if (root == nil) return nil;
  if ([root respondsToSelector:@selector(setMarkedText:selectedRange:replacementRange:)]) {
    return root;
  }
  for (NSView* child in root.subviews) {
    if (NSView* found = findCoralContentView(child)) return found;
  }
  return nil;
}

NSMenuItem* findMenuItem(NSMenu* menu, NSString* title) {
  if (menu == nil) return nil;
  for (NSMenuItem* item in menu.itemArray) {
    if ([item.title isEqualToString:title]) return item;
    if (NSMenuItem* nested = findMenuItem(item.submenu, title)) return nested;
  }
  return nil;
}

NSVisualEffectView* findVisualEffectView(NSView* root) {
  if (root == nil) return nil;
  if ([root isKindOfClass:[NSVisualEffectView class]]) return (NSVisualEffectView*)root;
  for (NSView* child in root.subviews) {
    if (NSVisualEffectView* found = findVisualEffectView(child)) return found;
  }
  return nil;
}

NSSegmentedControl* findSegmentedControl(NSView* root) {
  if (root == nil) return nil;
  if ([root isKindOfClass:[NSSegmentedControl class]]) return (NSSegmentedControl*)root;
  for (NSView* child in root.subviews) {
    if (NSSegmentedControl* found = findSegmentedControl(child)) return found;
  }
  return nil;
}

NSTableView* findTableView(NSView* root) {
  if (root == nil) return nil;
  if ([root isKindOfClass:[NSTableView class]]) return (NSTableView*)root;
  for (NSView* child in root.subviews) {
    if (NSTableView* found = findTableView(child)) return found;
  }
  return nil;
}

id findElementByLabel(id root, const std::string& wanted) {
  NSMutableArray* pending = [NSMutableArray arrayWithObject:root];
  while (pending.count > 0) {
    id element = pending.firstObject;
    [pending removeObjectAtIndex:0];
    const char* label = [[element accessibilityLabel] UTF8String];
    if (label != nullptr && wanted == label) return element;
    [pending addObjectsFromArray:[element accessibilityChildren]];
  }
  return nil;
}

} // namespace

int main() {
  @autoreleasepool {
    coral::ui::Window::Options options;
    options.headless = false;
    options.width = 400;
    options.height = 300;
    auto window = coral::ui::Window::create(options);
    if (window == nullptr) {
      std::fprintf(stderr, "SKIP: no native Cocoa window in this session\n");
      return 77;
    }

    auto root = std::make_shared<coral::ui::Flex>(coral::ui::Axis::Column);
    auto button = std::make_shared<coral::ui::Button>("Press me", nullptr);
    auto input = std::make_shared<coral::ui::TextInput>("", nullptr);
    input->setAccessibleName("Search");
    auto table = std::make_shared<coral::ui::Table>();
    table->setAccessibleName("Grid");
    table->setRows({ { nullptr, nullptr }, { nullptr, nullptr } });
    root->addChild(button);
    root->addChild(input);
    root->addChild(table);
    window->setRoot(root);
    window->focusLayer(input.get());
    bool clicked = false;
    button->setOnClick([&clicked] { clicked = true; });
    window->renderFrame();
    window->pump();

    // Platform extensions: the refactored capability interfaces must resolve to the Cocoa
    // implementation, and the AppKit effects (menu bar, sharing type) must actually apply.
    auto* taskbar = window->extension<coral::ui::platform::Taskbar>();
    auto* menuBar = window->extension<coral::ui::platform::NativeMenuBar>();
    auto* exclusion = window->extension<coral::ui::platform::CaptureExclusion>();
    auto* backdrop = window->extension<coral::ui::platform::Backdrop>();
    auto* power = window->extension<coral::ui::platform::PowerEvents>();
    auto* announcement = window->extension<coral::ui::platform::AccessibilityAnnouncement>();
    auto* textServices = window->extension<coral::ui::platform::TextServices>();
    auto* capture = window->extension<coral::ui::platform::WindowCapture>();
    if (taskbar == nullptr || menuBar == nullptr || exclusion == nullptr || backdrop == nullptr ||
        power == nullptr || announcement == nullptr || textServices == nullptr ||
        capture == nullptr) {
      std::fprintf(stderr, "FAIL: CocoaWindowExtension does not expose every capability\n");
      return 1;
    }
    if (!textServices->active()) {
      std::fprintf(stderr, "FAIL: NSTextInputClient was not reported as the text-services bridge\n");
      return 1;
    }
    taskbar->setProgress(coral::ui::Window::TaskbarProgressState::Normal, 0.5f);
    taskbar->setProgress(coral::ui::Window::TaskbarProgressState::Indeterminate, 0.0f);
    if ([NSApp dockTile].contentView == nil ||
        ![[NSApp dockTile].contentView respondsToSelector:NSSelectorFromString(@"progress")]) {
      std::fprintf(stderr, "FAIL: the Dock tile progress view was not installed\n");
      return 1;
    }
    taskbar->setOverlayIcon("", "Syncing");
    id dockView = [NSApp dockTile].contentView;
    if (![dockView isAccessibilityElement] ||
        ![[dockView accessibilityLabel] isEqualToString:@"Syncing"]) {
      std::fprintf(stderr, "FAIL: Dock tile overlay description is not accessible\n");
      return 1;
    }
    taskbar->clearOverlayIcon();
    taskbar->clearProgress();
    backdrop->setBackdrop(coral::ui::Window::Backdrop::None);
    power->setHandler([](coral::ui::Window::PowerEvent) {});
    announcement->announce("Coral platform extension smoke");
    if (!exclusion->setExclusion(true) || !exclusion->exclusion()) {
      std::fprintf(stderr, "FAIL: NSWindowSharingNone was not applied\n");
      return 1;
    }
    if (!exclusion->setExclusion(false) || exclusion->exclusion()) {
      std::fprintf(stderr, "FAIL: NSWindowSharingNone was not cleared\n");
      return 1;
    }
    coral::ui::Window::NativeMenuItem testMenu;
    testMenu.id = "com.coral.test.menu";
    testMenu.title = "CoralTest";
    coral::ui::Window::NativeMenuItem testEntry;
    testEntry.id = "com.coral.test.entry";
    testEntry.title = "Entry";
    testEntry.shortcut = "Cmd+Shift+T";
    NSString* iconPath = [NSTemporaryDirectory()
      stringByAppendingPathComponent:@"coral-native-menu-icon.png"];
    NSImage* iconImage = [NSImage imageWithSize:NSMakeSize(16.0, 16.0) flipped:NO
      drawingHandler:^BOOL(NSRect rect) {
        [[NSColor systemOrangeColor] setFill];
        NSRectFill(rect);
        return YES;
      }];
    NSBitmapImageRep* iconRep = iconImage != nil
      ? [[NSBitmapImageRep alloc] initWithData:iconImage.TIFFRepresentation] : nil;
    NSData* iconData = iconRep != nil
      ? [iconRep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] : nil;
    if (iconData == nil || ![iconData writeToFile:iconPath atomically:YES]) {
      std::fprintf(stderr, "FAIL: could not create the native menu icon fixture\n");
      return 1;
    }
    testEntry.iconPath = iconPath.UTF8String;
    testMenu.children.push_back(testEntry);
    coral::ui::Window::NativeMenuItem functionEntry;
    functionEntry.id = "com.coral.test.function";
    functionEntry.title = "Function";
    functionEntry.shortcut = "F5";
    testMenu.children.push_back(functionEntry);
    coral::ui::Window::NativeMenuItem escapeEntry;
    escapeEntry.id = "com.coral.test.escape";
    escapeEntry.title = "Escape";
    escapeEntry.shortcut = "Esc";
    testMenu.children.push_back(escapeEntry);
    coral::ui::Window::NativeMenuItem openEntry;
    openEntry.id = "com.coral.test.open";
    openEntry.title = "Open";
    openEntry.shortcut = "CmdOrCtrl+O";
    testMenu.children.push_back(openEntry);
    coral::ui::Window::NativeMenuItem disabledEntry;
    disabledEntry.id = "com.coral.test.disabled";
    disabledEntry.title = "Disabled";
    disabledEntry.enabled = false;
    testMenu.children.push_back(disabledEntry);
    bool menuTriggered = false;
    menuBar->setMenuBar({ testMenu }, [&menuTriggered](std::string_view identifier) {
      menuTriggered = identifier == "com.coral.test.entry";
    });
    NSMenuItem* installed = findMenuItem([NSApp mainMenu], @"CoralTest");
    NSMenuItem* installedEntry = installed != nil ? findMenuItem(installed.submenu, @"Entry") : nil;
    if (installedEntry == nil || installedEntry.keyEquivalent.length == 0 ||
        (installedEntry.keyEquivalentModifierMask & NSEventModifierFlagCommand) == 0) {
      std::fprintf(stderr, "FAIL: NativeMenuBar did not install its menu/shortcut\n");
      return 1;
    }
    if (installedEntry.image == nil) {
      std::fprintf(stderr, "FAIL: NativeMenuBar did not apply its item icon\n");
      return 1;
    }
    NSMenuItem* installedFunction = findMenuItem(installed.submenu, @"Function");
    unichar f5 = NSF5FunctionKey;
    NSString* f5Key = [NSString stringWithCharacters:&f5 length:1];
    if (installedFunction == nil || ![installedFunction.keyEquivalent isEqualToString:f5Key]) {
      std::fprintf(stderr, "FAIL: NativeMenuBar did not map the F5 shortcut\n");
      return 1;
    }
    NSMenuItem* installedEscape = findMenuItem(installed.submenu, @"Escape");
    if (installedEscape == nil || ![installedEscape.keyEquivalent isEqualToString:@"\e"]) {
      std::fprintf(stderr, "FAIL: NativeMenuBar did not map the Esc shortcut\n");
      return 1;
    }
    NSMenuItem* installedOpen = findMenuItem(installed.submenu, @"Open");
    if (installedOpen == nil || ![installedOpen.keyEquivalent isEqualToString:@"o"] ||
        (installedOpen.keyEquivalentModifierMask & NSEventModifierFlagCommand) == 0) {
      std::fprintf(stderr, "FAIL: NativeMenuBar did not map CmdOrCtrl\n");
      return 1;
    }
    NSMenuItem* installedDisabled = findMenuItem(installed.submenu, @"Disabled");
    if (installedDisabled == nil || installedDisabled.enabled) {
      std::fprintf(stderr, "FAIL: NativeMenuBar did not preserve the disabled item\n");
      return 1;
    }
    [(id)installedEntry.target performSelector:installedEntry.action withObject:installedEntry];
    if (!menuTriggered) {
      std::fprintf(stderr, "FAIL: NativeMenuBar item action did not reach its handler\n");
      return 1;
    }
    menuBar->clearMenuBar();
    [[NSFileManager defaultManager] removeItemAtPath:iconPath error:nil];
    if (findMenuItem([NSApp mainMenu], @"CoralTest") != nil) {
      std::fprintf(stderr, "FAIL: NativeMenuBar did not remove its top-level menu\n");
      return 1;
    }

    NSWindow* native = [NSApp windows].firstObject;
    window->setRepresentedFile("/tmp/CoralSmoke.txt");
    if (native == nil || ![native.representedURL.path isEqualToString:@"/tmp/CoralSmoke.txt"]) {
      std::fprintf(stderr, "FAIL: represented file was not applied\n");
      return 1;
    }
    window->setRepresentedFile("");
    window->setDocumentEdited(true);
    if (!native.documentEdited) {
      std::fprintf(stderr, "FAIL: document-edited state was not applied\n");
      return 1;
    }
    window->setDocumentEdited(false);
    if (native.documentEdited) {
      std::fprintf(stderr, "FAIL: document-edited state was not cleared\n");
      return 1;
    }
    bool becameActive = false;
    bool resignedActive = false;
    window->setActiveChangedHandler([&](bool active) {
      if (active) becameActive = true;
      else resignedActive = true;
    });
    [native.delegate windowDidResignKey:nil];
    [native.delegate windowDidBecomeKey:nil];
    if (!becameActive || !resignedActive) {
      std::fprintf(stderr, "FAIL: active-changed handler did not receive key transitions\n");
      return 1;
    }
    bool closeAsked = false;
    std::function<void(bool)> closeDecision;
    window->setCloseRequestHandler([&](std::function<void(bool)> decision) {
      closeAsked = true;
      closeDecision = std::move(decision);
    });
    [native.delegate windowShouldClose:nil];
    if (!closeAsked || !closeDecision) {
      std::fprintf(stderr, "FAIL: async close handler was not consulted\n");
      return 1;
    }
    closeDecision(false);
    if (!window->running() || !window->pump()) {
      std::fprintf(stderr, "FAIL: vetoed async close terminated the window\n");
      return 1;
    }
    window->setCloseRequestHandler({});

    NSView* view = findCoralContentView(native.contentView);
    if (view == nil) {
      std::fprintf(stderr, "FAIL: could not find the CoralUI content view\n");
      return 1;
    }

    // Native NSToolbar: items resolve through the delegate and an item action reaches the window.
    std::string activated;
    window->setToolbarActionHandler([&activated](std::string_view identifier) {
      activated = std::string(identifier);
    });
    window->setToolbarItems({ coral::ui::Window::ToolbarItem{
      "com.coral.test", "Test", "gearshape", "Test item" } });
    NSToolbar* toolbar = native.toolbar;
    NSToolbarItem* toolbarItem = toolbar.items.firstObject;
    if (toolbar == nil || toolbar.items.count != 1 || toolbarItem == nil ||
        ![toolbarItem.label isEqualToString:@"Test"]) {
      std::fprintf(stderr, "FAIL: native toolbar did not expose its item\n");
      return 1;
    }
    [(id)toolbarItem.target performSelector:toolbarItem.action withObject:toolbarItem];
    if (activated != "com.coral.test") {
      std::fprintf(stderr, "FAIL: toolbar action produced '%s'\n", activated.c_str());
      return 1;
    }
    NSButton* customToolbarView = [NSButton buttonWithTitle:@"Custom" target:nil action:nil];
    window->setToolbarItems({ coral::ui::Window::ToolbarItem{
      "com.coral.custom", "Custom", "", "", (__bridge void*)customToolbarView } });
    toolbar = native.toolbar;
    toolbarItem = toolbar.items.firstObject;
    if (toolbarItem == nil || toolbarItem.view != customToolbarView) {
      std::fprintf(stderr, "FAIL: native toolbar custom view was not installed\n");
      return 1;
    }
    if (!window->supportsNativePopover()) {
      std::fprintf(stderr, "FAIL: native popover is not advertised\n");
      return 1;
    }
    NSButton* popoverContent = [NSButton buttonWithTitle:@"Popover" target:nil action:nil];
    window->showNativePopover((__bridge void*)popoverContent,
      coral::ui::Rect::MakeLTRB(20.0f, 40.0f, 120.0f, 60.0f));
    if (!window->isNativePopoverVisible()) {
      std::fprintf(stderr, "FAIL: native popover did not open\n");
      return 1;
    }
    window->hideNativePopover();
    if (window->isNativePopoverVisible()) {
      std::fprintf(stderr, "FAIL: native popover did not close\n");
      return 1;
    }

    int safeAreaCalls = 0;
    window->setSafeAreaChangedHandler([&safeAreaCalls](const coral::ui::Insets) {
      ++safeAreaCalls;
    });
    window->setTitlebarVisible(false);
    if (safeAreaCalls == 0) {
      std::fprintf(stderr, "FAIL: safe-area change handler was not called\n");
      return 1;
    }
    window->setToolbarStyle(coral::ui::Window::ToolbarStyle::UnifiedCompact);
    if (native.toolbarStyle != NSWindowToolbarStyleUnifiedCompact) {
      std::fprintf(stderr, "FAIL: toolbar style was not applied\n");
      return 1;
    }
    window->setTitlebarVisible(false);
    if (native.titleVisibility != NSWindowTitleHidden) {
      std::fprintf(stderr, "FAIL: titlebar visibility was not applied\n");
      return 1;
    }
    window->setTitlebarVisible(true);
    window->setWindowButtonsVisible(false);
    if (![native standardWindowButton:NSWindowCloseButton].hidden) {
      std::fprintf(stderr, "FAIL: window buttons were not hidden\n");
      return 1;
    }
    window->setWindowButtonsVisible(true);
    if (!window->toolbarAutoHideInFullScreen()) {
      std::fprintf(stderr, "FAIL: toolbar fullscreen auto-hide default is off\n");
      return 1;
    }
    window->setToolbarAutoHideInFullScreen(false);
    if (window->toolbarAutoHideInFullScreen()) {
      std::fprintf(stderr, "FAIL: toolbar fullscreen auto-hide did not disable\n");
      return 1;
    }
    window->setToolbarAutoHideInFullScreen(true);
    window->setToolbarItems({});
    window->setToolbarItems({
      coral::ui::Window::ToolbarItem{ "com.coral.a", "A", "gearshape", "" },
      coral::ui::Window::ToolbarItem{ "space", "", "", "", nullptr, true, false },
      coral::ui::Window::ToolbarItem{ "separator", "", "", "", nullptr, false, true },
    });
    toolbar = native.toolbar;
    if (toolbar.items.count != 3 ||
        ![toolbar.items[1].itemIdentifier isEqualToString:NSToolbarFlexibleSpaceItemIdentifier] ||
        toolbar.items[2].view == nil) {
      std::fprintf(stderr, "FAIL: toolbar flexible space/custom separator was not installed\n");
      return 1;
    }
    window->setToolbarItems({});

    bool commandRan = false;
    window->commands().bind("test.action", [&commandRan] { commandRan = true; });
    window->commands().setInfo("test.action", { "Do Thing", "Test", 0, -1, false, "gearshape" });
    NSMenuItem* commandItem = findMenuItem(NSApp.mainMenu, @"Do Thing");
    if (commandItem == nil || commandItem.target == nil || commandItem.image == nil) {
      std::fprintf(stderr, "FAIL: CommandRegistry did not publish a native menu item/icon\n");
      return 1;
    }
    [(id)commandItem.target performSelector:commandItem.action withObject:commandItem];
    if (!commandRan) {
      std::fprintf(stderr, "FAIL: native command menu did not invoke the registry\n");
      return 1;
    }
    NSMenu* dockMenu = [(id)NSApp.delegate applicationDockMenu:NSApp];
    NSMenuItem* dockCommand = findMenuItem(dockMenu, @"Do Thing");
    if (dockCommand == nil || dockCommand.target == nil) {
      std::fprintf(stderr, "FAIL: CommandRegistry did not publish a Dock menu item\n");
      return 1;
    }
    window->commands().unbind("test.action");

    bool fileCommandRan = false;
    window->commands().bind("test.file", [&fileCommandRan] { fileCommandRan = true; });
    window->commands().setInfo("test.file", { "File Action", "File", 0 });
    NSMenuItem* fileCommand = findMenuItem(NSApp.mainMenu, @"File Action");
    if (fileCommand == nil || ![fileCommand.menu.title isEqualToString:@"File"]) {
      std::fprintf(stderr, "FAIL: File-group command was not placed in the File menu\n");
      return 1;
    }
    [(id)fileCommand.target performSelector:fileCommand.action withObject:fileCommand];
    if (!fileCommandRan) {
      std::fprintf(stderr, "FAIL: File-group native command did not invoke\n");
      return 1;
    }
    window->commands().unbind("test.file");

    window->commands().bind("test.first", [] {});
    window->commands().setInfo("test.first", { "First Action", "File", 0, 0 });
    NSMenu* fileMenu = nil;
    for (NSMenuItem* item in NSApp.mainMenu.itemArray) {
      if ([item.title isEqualToString:@"File"]) fileMenu = item.submenu;
    }
    if (fileMenu == nil || fileMenu.itemArray.count == 0 ||
        ![fileMenu.itemArray.firstObject.title isEqualToString:@"First Action"]) {
      std::fprintf(stderr, "FAIL: command menuIndex was not honoured\n");
      return 1;
    }
    window->commands().unbind("test.first");

    int titlebarSelection = -1;
    window->setTitlebarAccessorySelectionHandler([&titlebarSelection](int index) {
      titlebarSelection = index;
    });
    window->setTitlebarAccessoryItems({ { "One", "" }, { "Two", "" } });
    NSSegmentedControl* accessory = nil;
    for (NSTitlebarAccessoryViewController* controller in native.titlebarAccessoryViewControllers) {
      accessory = findSegmentedControl(controller.view);
      if (accessory != nil) break;
    }
    if (native.titlebarAccessoryViewControllers.count != 1 || accessory == nil ||
        accessory.segmentCount != 2) {
      std::fprintf(stderr, "FAIL: native titlebar accessory did not expose its segments\n");
      return 1;
    }
    accessory.selectedSegment = 1;
    [(id)accessory.target performSelector:accessory.action withObject:accessory];
    if (titlebarSelection != 1) {
      std::fprintf(stderr, "FAIL: titlebar accessory selection produced %d\n", titlebarSelection);
      return 1;
    }

    NSSegmentedControl* customAccessory = [[NSSegmentedControl alloc] init];
    customAccessory.segmentCount = 1;
    [customAccessory setLabel:@"Custom" forSegment:0];
    window->setTitlebarAccessoryView((__bridge void*)customAccessory);
    if (native.titlebarAccessoryViewControllers.count != 1 ||
        native.titlebarAccessoryViewControllers.firstObject.view != customAccessory) {
      std::fprintf(stderr, "FAIL: arbitrary titlebar accessory view was not installed\n");
      return 1;
    }
    window->setTitlebarAccessoryView(nullptr);
    window->setTitlebarAccessoryItems({});

    std::string sidebarSelection;
    std::string editedId;
    std::string editedLabel;
    window->setSidebarSelectionHandler([&sidebarSelection](std::string_view identifier) {
      sidebarSelection = std::string(identifier);
    });
    window->setSidebarEditHandler(
      [&editedId, &editedLabel](std::string_view identifier, std::string_view label) {
        editedId = std::string(identifier);
        editedLabel = std::string(label);
      });
    std::string movedId;
    std::string movedParent;
    int movedIndex = -1;
    window->setSidebarMoveHandler(
      [&movedId, &movedParent, &movedIndex](std::string_view identifier,
        std::string_view parent, int index) {
        movedId = std::string(identifier);
        movedParent = std::string(parent);
        movedIndex = index;
      });
    std::string contextItem;
    std::string contextAction;
    window->setSidebarContextActionHandler(
      [&contextItem, &contextAction](std::string_view item, std::string_view action) {
        contextItem = std::string(item);
        contextAction = std::string(action);
      });
    window->setSidebarItems({
      { "section", "Section", "", true },
      { "one", "One", "folder", false, { { "child", "Child", "doc" } }, true },
      { "two", "Two", "gearshape" },
    });
    NSSplitViewController* split = (NSSplitViewController*)native.contentViewController;
    NSTableView* sidebar = findTableView(split.view);
    window->setSidebarContextActions({ { "rename", "Rename" } });
    if (sidebar.menu == nil || sidebar.menu.itemArray.count != 1 ||
        ![sidebar.menu.itemArray.firstObject.title isEqualToString:@"Rename"]) {
      std::fprintf(stderr, "FAIL: sidebar context menu was not published\n");
      return 1;
    }
    [sidebar selectRowIndexes:[NSIndexSet indexSetWithIndex:1] byExtendingSelection:NO];
    NSMenuItem* contextMenuItem = sidebar.menu.itemArray.firstObject;
    [(id)contextMenuItem.target performSelector:contextMenuItem.action
      withObject:contextMenuItem];
    if (contextItem != "one" || contextAction != "rename") {
      std::fprintf(stderr, "FAIL: sidebar context action produced '%s'/'%s'\n",
        contextItem.c_str(), contextAction.c_str());
      return 1;
    }
    window->setSidebarContextActions({});
    if (![split isKindOfClass:[NSSplitViewController class]] || split.splitViewItems.count != 2 ||
        sidebar == nil || sidebar.numberOfRows != 4 ||
        ![sidebar.delegate tableView:sidebar isGroupRow:0]) {
      std::fprintf(stderr, "FAIL: native sidebar did not expose its split item/rows\n");
      return 1;
    }
    id editableRow = [sidebar itemAtRow:1];
    id<NSOutlineViewDelegate> outlineDelegate = (id<NSOutlineViewDelegate>)sidebar.delegate;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wobjc-method-access"
    [outlineDelegate outlineView:sidebar setObjectValue:@"Renamed"
                  forTableColumn:sidebar.tableColumns.firstObject item:editableRow];
#pragma clang diagnostic pop
    if (editedId != "one" || editedLabel != "Renamed") {
      std::fprintf(stderr, "FAIL: sidebar edit produced '%s'/'%s'\n",
        editedId.c_str(), editedLabel.c_str());
      return 1;
    }
    [sidebar selectRowIndexes:[NSIndexSet indexSetWithIndex:3] byExtendingSelection:NO];
    if (sidebarSelection != "two") {
      std::fprintf(stderr, "FAIL: sidebar selection produced '%s'\n", sidebarSelection.c_str());
      return 1;
    }

    if (!window->moveSidebarItem("two", "", 0) || movedId != "two" ||
        !movedParent.empty() || movedIndex != 0 ||
        ![[[sidebar itemAtRow:0] valueForKey:@"label"] isEqualToString:@"Two"]) {
      std::fprintf(stderr, "FAIL: sidebar move did not reorder the outline\n");
      return 1;
    }
    window->setSidebarItems({});

    window->setSecureInputEnabled(true);
    if (!window->isSecureInputEnabled()) {
      std::fprintf(stderr, "FAIL: secure event input did not enable\n");
      return 1;
    }
    window->setSecureInputEnabled(false);

    std::string bookmarkError;
    const std::optional<std::string> bookmark =
      coral::ui::createSecurityScopedBookmark("/tmp", &bookmarkError);
    if (!bookmark.has_value()) {
      std::fprintf(stderr, "bookmark create failed: %s\n", bookmarkError.c_str());
    } else {
      auto access = coral::ui::SecurityScopedAccess::fromBookmark(*bookmark, &bookmarkError);
      if (!access.has_value() || access->path() != "/tmp" || !access->startAccessing()) {
        std::fprintf(stderr, "FAIL: security-scoped bookmark did not resolve/access: %s\n",
          bookmarkError.c_str());
        return 1;
      }
      access->stopAccessing();
    }

    const coral::ui::KeyboardInputSource inputSource = coral::ui::currentKeyboardInputSource();
    if (!coral::ui::supportsInputSourceMonitoring() || !inputSource.valid()) {
      std::fprintf(stderr, "FAIL: keyboard input source was not readable\n");
      return 1;
    }

    const coral::ui::SystemLocale locale = coral::ui::currentSystemLocale();
    if (!coral::ui::supportsSystemLocaleMonitoring() || locale.identifier.empty() ||
        locale.firstWeekday < 1 || locale.firstWeekday > 7) {
      std::fprintf(stderr, "FAIL: system locale was not readable\n");
      return 1;
    }

    window->setDockBadge("3");
    if (![NSApp.dockTile.badgeLabel isEqualToString:@"3"]) {
      std::fprintf(stderr, "FAIL: Dock badge was not applied\n");
      return 1;
    }
    window->setDockBadge("");

    const std::vector<coral::ui::SpellIssue> issues = coral::ui::spellCheck("helo wrold");
    const std::vector<std::string> suggestions = coral::ui::spellSuggestions("helo");
    if (!coral::ui::supportsSpellChecking() || issues.empty() || suggestions.empty()) {
      std::fprintf(stderr, "FAIL: spell checker/suggestions failed for 'helo wrold'\n");
      return 1;
    }

    input->setText("hello world");
    id axButton = findElementByLabel(view, "Press me");
    id axInput = findElementByLabel(view, "Search");
    id axGrid = findElementByLabel(view, "Grid");
    if (axButton == nil || axInput == nil || axGrid == nil) {
      std::fprintf(stderr, "FAIL: accessibility tree did not expose the button/input\n");
      return 1;
    }
    if (findElementByLabel(view, "Press me") != axButton) {
      std::fprintf(stderr, "FAIL: accessibility element identity was not stable\n");
      return 1;
    }
    if ([axGrid accessibilityRowCount] != 2 || [axGrid accessibilityColumnCount] != 2 ||
        [axGrid accessibilityRowIndexRange].length != 0) {
      std::fprintf(stderr, "FAIL: AX grid dimensions were not exposed\n");
      return 1;
    }
    if (![[axButton accessibilityRole] isEqualToString:NSAccessibilityButtonRole] ||
        ![[axInput accessibilityRole] isEqualToString:NSAccessibilityTextFieldRole]) {
      std::fprintf(stderr, "FAIL: accessibility roles are %s / %s\n",
        [[axButton accessibilityRole] UTF8String], [[axInput accessibilityRole] UTF8String]);
      return 1;
    }
    const NSRect axButtonFrame = [axButton accessibilityFrame];
    id hit = [view accessibilityHitTest:NSMakePoint(NSMidX(axButtonFrame),
      NSMidY(axButtonFrame))];
    if (hit == nil || ![[hit accessibilityLabel] isEqualToString:@"Press me"]) {
      std::fprintf(stderr, "FAIL: AX hit test did not find the button\n");
      return 1;
    }

    if (![axInput accessibilityEditable] ||
        ![[axInput accessibilityValue] isEqualToString:@"hello world"]) {
      std::fprintf(stderr, "FAIL: AX text value/editability not exposed\n");
      return 1;
    }
    [view unmarkText];
    input->setText("");
    [axInput setAccessibilityValue:@"ax edited"];
    window->pump();
    window->pump();
    if (input->text() != "ax edited") {
      std::fprintf(stderr, "FAIL: AX setValue produced '%s'\n", input->text().c_str());
      return 1;
    }
    input->setText("");

    // The macOS Native* control wrappers were removed with the cross-platform control migration;
    // NativeViewLayer below is the remaining application-owned native-view path.
    NSButton* nativeContentButton = [NSButton buttonWithTitle:@"Native" target:nil action:nil];
    auto nativeContent = std::make_shared<coral::ui::NativeViewLayer>(
      (__bridge void*)nativeContentButton);
    nativeContent->setBounds(coral::ui::Rect::MakeLTRB(140.0f, 140.0f, 260.0f, 180.0f));
    root->addChild(nativeContent);
    if (!window->renderFrame()) {
      std::fprintf(stderr, "FAIL: native view layer frame did not render\n");
      return 1;
    }
    if (nativeContentButton.superview == nil) {
      std::fprintf(stderr, "FAIL: native view layer was not attached\n");
      return 1;
    }
    nativeContent->setVisible(false);
    if (!nativeContentButton.hidden) {
      std::fprintf(stderr, "FAIL: native view layer visibility was not synced\n");
      return 1;
    }
    nativeContent->setVisible(true);
    if (nativeContentButton.hidden) {
      std::fprintf(stderr, "FAIL: native view layer did not become visible again\n");
      return 1;
    }
    root->removeChild(nativeContent);
    nativeContent.reset();
    if (!window->renderFrame()) {
      std::fprintf(stderr, "FAIL: native view layer removal frame did not render\n");
      return 1;
    }
    if (nativeContentButton.superview != nil) {
      std::fprintf(stderr, "FAIL: native view layer was not removed\n");
      return 1;
    }

    [axButton accessibilityPerformAction:NSAccessibilityPressAction];
    window->pump();
    if (!clicked) {
      std::fprintf(stderr, "FAIL: AXPress did not invoke the button\n");
      return 1;
    }
    NSArray<NSString*>* actions = [axButton accessibilityActionNames];
    if (![actions containsObject:NSAccessibilityConfirmAction] ||
        ![actions containsObject:NSAccessibilityCancelAction]) {
      std::fprintf(stderr, "FAIL: AX confirm/cancel actions are missing\n");
      return 1;
    }
    clicked = false;
    [axButton accessibilityPerformAction:NSAccessibilityConfirmAction];
    window->pump();
    if (!clicked) {
      std::fprintf(stderr, "FAIL: AXConfirm did not invoke the button\n");
      return 1;
    }

    // The AppKit input context path: marked composition then a commit.
    [view unmarkText];
    input->setText("");
    [view setMarkedText:@"に" selectedRange:NSMakeRange(1, 0)
        replacementRange:NSMakeRange(NSNotFound, 0)];
    if (![view hasMarkedText]) {
      std::fprintf(stderr, "FAIL: marked text was not registered\n");
      return 1;
    }
    [view insertText:@"日本" replacementRange:NSMakeRange(NSNotFound, 0)];
    if (input->text() != "日本" || [view hasMarkedText]) {
      std::fprintf(stderr, "FAIL: IME commit produced '%s' (marked=%d)\n",
        input->text().c_str(), [view hasMarkedText] ? 1 : 0);
      return 1;
    }
    const std::string correction = coral::ui::spellCorrection("helo");
    if (!correction.empty()) {
      input->setAutocorrectEnabled(true);
      input->setText("");
      for (const char32_t character: std::u32string(U"helo ")) input->onTextInput(character);
      if (input->text() != correction + " ") {
        std::fprintf(stderr, "FAIL: autocorrect produced '%s' instead of '%s '\n",
          input->text().c_str(), correction.c_str());
        return 1;
      }
      input->setAutocorrectEnabled(false);
      input->setText("");
    }

    input->setSpellCheckEnabled(true);
    input->setText("helo wrold");
    if (input->spellIssues().empty()) {
      std::fprintf(stderr, "FAIL: TextInput did not expose its spell issues\n");
      return 1;
    }
    input->setText("hello world");
    if (!input->spellIssues().empty()) {
      std::fprintf(stderr, "FAIL: corrected TextInput still reports spell issues\n");
      return 1;
    }
    input->setSpellCheckEnabled(false);

    const std::shared_ptr<const graphics::Font> systemFont = coral::ui::systemUIFont(14.0f);
    if (systemFont == nullptr || systemFont->measureWidth("Coral") <= 0.0f) {
      std::fprintf(stderr, "FAIL: system UI font did not resolve\n");
      return 1;
    }
    if (systemFont->hasVariations()) {
      const auto axes = systemFont->variationAxes();
      const auto axis = std::find_if(axes.begin(), axes.end(),
        [](const graphics::FontVariationAxis& a) { return a.tag == "wght"; });
      if (axis != axes.end()) {
        const float value = axis->defaultValue == axis->maxValue
          ? axis->minValue : axis->defaultValue;
        std::string variationError;
        const auto varied = systemFont->withVariations({ { "wght", value } }, &variationError);
        if (varied == nullptr || !varied->hasVariations()) {
          std::fprintf(stderr, "FAIL: variable font axis was not applied: %s\n",
            variationError.c_str());
          return 1;
        }
      }
    }
    const coral::ui::NumberFormatOptions systemNumber = coral::ui::systemNumberFormat();
    const std::string formattedNumber = coral::ui::formatNumber(1234.5, systemNumber);
    const coral::ui::DateFormatOptions systemDate = coral::ui::systemDateFormat();
    const std::string formattedDate = coral::ui::formatDate(
      std::chrono::year_month_day{ std::chrono::year{2026}, std::chrono::November,
        std::chrono::day{24} }, systemDate);
    if (formattedNumber.empty() || formattedDate.empty()) {
      std::fprintf(stderr, "FAIL: system locale formatting produced an empty string\n");
      return 1;
    }

    const std::array<graphics::FontFeature, 1> features = {
      graphics::FontFeature{ .tag = "liga", .value = 0 },
    };
    if (systemFont->shape("fi", graphics::Font::Direction::Auto, features).glyphs().empty()) {
      std::fprintf(stderr, "FAIL: font feature shaping returned no glyphs\n");
      return 1;
    }

    const graphics::Image tintedSymbol = coral::ui::systemSymbolImage("gearshape", {
      .pointSize = 16.0f,
      .tint = graphics::Color::MakeRGBA8(255, 0, 0, 255),
    });
    if (tintedSymbol.isEmpty()) {
      std::fprintf(stderr, "FAIL: tinted SF Symbol did not resolve\n");
      return 1;
    }

    const graphics::Image symbol = coral::ui::systemSymbolImage("gearshape", { .pointSize = 16.0f });
    if (!coral::ui::supportsSystemSymbols() || symbol.isEmpty()) {
      std::fprintf(stderr, "FAIL: SF Symbol did not resolve to an image\n");
      return 1;
    }

    if (!coral::ui::supportsUserNotifications()) {
      std::fprintf(stderr, "FAIL: the Cocoa backend does not advertise notifications\n");
      return 1;
    }
    if (coral::ui::screenCaptureAccess() == coral::ui::ScreenCaptureAccess::Unavailable) {
      std::fprintf(stderr, "FAIL: screen capture permission API is unavailable\n");
      return 1;
    }
    const coral::ui::SystemAppearance appearance = window->systemAppearance();
    if (!appearance.valid || appearance.accentColor == 0) {
      std::fprintf(stderr, "FAIL: system accent colour was not reported\n");
      return 1;
    }
    coral::ui::SystemAppearance synthetic = appearance;
    synthetic.accentColor = 0xFFFF0000u;
    window->applySystemAppearance(synthetic);
    if (window->theme().accent.red < 0.99f || window->theme().accent.green > 0.01f ||
        window->theme().accent.blue > 0.01f) {
      std::fprintf(stderr, "FAIL: system accent was not applied to the theme\n");
      return 1;
    }
    window->applySystemAppearance(appearance);

    window->setContentFocusRingEnabled(true);
    NSView* focusView = findCoralContentView(native.contentView);
    if (!window->contentFocusRingEnabled() || focusView == nil ||
        focusView.focusRingType != NSFocusRingTypeExterior) {
      std::fprintf(stderr, "FAIL: content focus ring was not enabled\n");
      return 1;
    }
    window->setContentFocusRingEnabled(false);

    if (capture == nullptr) {
      std::fprintf(stderr, "FAIL: the Cocoa backend does not advertise ScreenCaptureKit capture\n");
      return 1;
    }
    const std::string printPath = "/tmp/coral-ui-print.pdf";
    std::error_code printError;
    std::filesystem::remove(printPath, printError);
    if (!window->printToFile(printPath) || !std::filesystem::exists(printPath) ||
        std::filesystem::file_size(printPath, printError) == 0) {
      std::fprintf(stderr, "FAIL: printToFile did not produce a PDF\n");
      return 1;
    }
    if (!window->supportsPrinting()) {
      std::fprintf(stderr, "FAIL: the Cocoa backend does not advertise printing\n");
      return 1;
    }
    const coral::ui::FrameStatistics frameStats = window->frameStatistics();
    if (window->outputColorSpace() != frameStats.outputColorSpace) {
      std::fprintf(stderr, "FAIL: output color space query diverged from frame stats\n");
      return 1;
    }
    if (!window->supportsShareSheet()) {
      std::fprintf(stderr, "FAIL: the Cocoa backend does not advertise share sheets\n");
      return 1;
    }
    window->showShareSheet("Coral UI smoke");
    if (!coral::ui::supportsNativeDatePicker()) {
      std::fprintf(stderr, "FAIL: native date picker is not advertised\n");
      return 1;
    }
    if (!coral::ui::showNativeDatePicker(std::chrono::year_month_day{
          std::chrono::year{2026}, std::chrono::November, std::chrono::day{24} })) {
      std::fprintf(stderr, "FAIL: native date picker did not open\n");
      return 1;
    }
    if (!coral::ui::isNativeDatePickerVisible()) {
      std::fprintf(stderr, "FAIL: native date picker did not become visible\n");
      return 1;
    }
    coral::ui::hideNativeDatePicker();

    if (!coral::ui::supportsColorPanel()) {
      std::fprintf(stderr, "FAIL: the Cocoa backend does not advertise a color panel\n");
      return 1;
    }
    graphics::Color chosenColor;
    if (!coral::ui::showColorPanel(graphics::Color::MakeRGBA8(10, 20, 30, 255),
          [&chosenColor](const graphics::Color color) { chosenColor = color; })) {
      std::fprintf(stderr, "FAIL: the Cocoa color panel did not open\n");
      return 1;
    }
    NSColorPanel* colorPanel = [NSColorPanel sharedColorPanel];
    colorPanel.color = [NSColor colorWithSRGBRed:0.25 green:0.5 blue:0.75 alpha:1.0];
    [(id)[colorPanel valueForKey:@"target"] performSelector:@selector(changeColor:)
      withObject:colorPanel];
    if (chosenColor.red < 0.24f || chosenColor.green < 0.49f || chosenColor.blue < 0.74f) {
      std::fprintf(stderr, "FAIL: color panel selection did not reach the handler\n");
      return 1;
    }
    coral::ui::hideColorPanel();

    if (!coral::ui::supportsFontPanel()) {
      std::fprintf(stderr, "FAIL: the Cocoa backend does not advertise a font panel\n");
      return 1;
    }
    std::shared_ptr<const graphics::Font> chosenFont;
    if (!coral::ui::showFontPanel([&chosenFont](std::shared_ptr<const graphics::Font> font) {
          chosenFont = std::move(font);
        })) {
      std::fprintf(stderr, "FAIL: the Cocoa font panel did not open\n");
      return 1;
    }
    NSFontManager* fontManager = [NSFontManager sharedFontManager];
    [fontManager setSelectedFont:[NSFont systemFontOfSize:18.0] isMultiple:NO];
    [(id)fontManager.target performSelector:@selector(changeFont:) withObject:fontManager];
    if (chosenFont == nullptr) {
      std::fprintf(stderr, "FAIL: font panel selection did not reach the handler\n");
      return 1;
    }
    coral::ui::hideFontPanel();
    if (!coral::ui::supportsNativeAlerts()) {
      std::fprintf(stderr, "FAIL: the Cocoa backend does not advertise native alerts\n");
      return 1;
    }

    // AppKit lifecycle callbacks: open URLs, Dock reopen, and a vetoed termination must reach the
    // process-wide handlers rather than being swallowed by the delegate.
    std::vector<std::string> opened;
    bool reopened = false;
    coral::ui::setOpenFilesHandler([&opened](std::vector<std::string> paths) {
      opened = std::move(paths);
    });
    coral::ui::setReopenHandler([&reopened] { reopened = true; });
    coral::ui::setShouldTerminateHandler([] { return false; });
    id delegate = NSApp.delegate;
    [delegate application:NSApp openURLs:@[ [NSURL fileURLWithPath:@"/tmp/coral-open-test"] ]];
    [delegate applicationShouldHandleReopen:NSApp hasVisibleWindows:NO];
    const NSApplicationTerminateReply reply = [delegate applicationShouldTerminate:NSApp];
    // With no app-level veto, a window close interceptor must still be able to veto quitting.
    coral::ui::setShouldTerminateHandler({});
    window->setCloseRequestedCallback([] { return false; });
    const NSApplicationTerminateReply windowVeto = [delegate applicationShouldTerminate:NSApp];
    window->setCloseRequestedCallback({});
    const bool lifecycleOk = opened.size() == 1 && opened[0] == "/tmp/coral-open-test" &&
      reopened && reply == NSTerminateCancel && windowVeto == NSTerminateCancel;
    coral::ui::setOpenFilesHandler({});
    coral::ui::setReopenHandler({});
    coral::ui::setShouldTerminateHandler({});
    if (!lifecycleOk) {
      std::fprintf(stderr, "FAIL: lifecycle callbacks opened=%zu reopened=%d terminate=%ld\n",
        opened.size(), reopened ? 1 : 0, static_cast<long>(windowVeto));
      return 1;
    }

    // Native platform services: process counters, the NSLocale-backed system locale, the status-bar
    // tray icon, and the single-instance activation protocol.
    const coral::ui::ProcessStatistics processStats = coral::ui::processStatistics();
    if (processStats.workingSetBytes == 0 || processStats.handles == 0) {
      std::fprintf(stderr, "FAIL: process statistics are empty\n");
      return 1;
    }
    const coral::ui::Locale systemLocale = coral::ui::Locale::system();
    if (systemLocale.language.empty()) {
      std::fprintf(stderr, "FAIL: Locale::system() did not resolve an NSLocale language\n");
      return 1;
    }
    auto tray = coral::ui::TrayIcon::create("", "Coral tray test");
    if (tray == nullptr || !tray->setTooltip("Coral tray tooltip")) {
      std::fprintf(stderr, "FAIL: the NSStatusItem tray icon could not be created\n");
      return 1;
    }
    std::vector<coral::ui::TrayMenuItem> trayItems;
    trayItems.push_back(coral::ui::TrayMenuItem{ 1, "Open", false, true, false });
    trayItems.push_back(coral::ui::TrayMenuItem{ 0, "", true, true, false });
    trayItems.push_back(coral::ui::TrayMenuItem{ 2, "Quit", false, true, false });
    if (!tray->setMenu(std::move(trayItems), [](uint32_t) {})) {
      std::fprintf(stderr, "FAIL: the NSStatusItem menu was not installed\n");
      return 1;
    }
    tray->setClickHandler([] {});
    tray->setVisible(false);
    tray->setVisible(true);

    std::vector<std::string> instanceOpened;
    int instanceReopened = 0;
    coral::ui::setOpenFilesHandler([&instanceOpened](std::vector<std::string> paths) {
      instanceOpened = std::move(paths);
    });
    coral::ui::setReopenHandler([&instanceReopened] { ++instanceReopened; });
    auto primary = coral::ui::SingleInstance::acquire("coral-native-smoke");
    auto secondary = coral::ui::SingleInstance::acquire("coral-native-smoke");
    if (primary == nullptr || secondary == nullptr || !primary->isPrimary() ||
        secondary->isPrimary()) {
      coral::ui::setOpenFilesHandler({});
      coral::ui::setReopenHandler({});
      std::fprintf(stderr, "FAIL: single-instance lock did not split primary/secondary\n");
      return 1;
    }
    if (!secondary->activate({ "/tmp/coral-single-instance.txt" })) {
      std::fprintf(stderr, "FAIL: secondary activation could not be posted\n");
      return 1;
    }
    for (int attempt = 0; attempt < 200 && instanceOpened.empty(); ++attempt) {
      [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    }
    if (instanceOpened.size() != 1 || instanceOpened.front() !=
        "/tmp/coral-single-instance.txt") {
      coral::ui::setOpenFilesHandler({});
      coral::ui::setReopenHandler({});
      std::fprintf(stderr, "FAIL: single-instance open-file forwarding was not delivered\n");
      return 1;
    }
    if (!secondary->activate({})) {
      std::fprintf(stderr, "FAIL: secondary reopen activation could not be posted\n");
      return 1;
    }
    for (int attempt = 0; attempt < 200 && instanceReopened == 0; ++attempt) {
      [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    }
    const bool instanceOk = instanceReopened > 0;
    secondary.reset();
    primary.reset();
    coral::ui::setOpenFilesHandler({});
    coral::ui::setReopenHandler({});
    tray.reset();
    if (!instanceOk) {
      std::fprintf(stderr, "FAIL: single-instance reopen/tray callback state is wrong\n");
      return 1;
    }

    // Native AppKit sheet: parent owns the sheet and the completion runs once.
    coral::ui::Window::Options parentOptions;
    parentOptions.width = 360;
    parentOptions.height = 240;
    parentOptions.title = "Sheet parent";
    coral::ui::Window::Options sheetOptions;
    sheetOptions.width = 280;
    sheetOptions.height = 180;
    sheetOptions.title = "Sheet child";
    std::shared_ptr<coral::ui::Window> sheetParent(
      coral::ui::Window::create(parentOptions).release());
    std::shared_ptr<coral::ui::Window> sheet(
      coral::ui::Window::create(sheetOptions).release());
    if (sheetParent == nullptr || sheet == nullptr) {
      std::fprintf(stderr, "FAIL: sheet windows could not be created\n");
      return 1;
    }
    int sheetResult = -1;
    int sheetCompletions = 0;
    if (!sheetParent->presentAsSheet(sheet, [&](int result) {
          sheetResult = result;
          ++sheetCompletions;
        })) {
      std::fprintf(stderr, "FAIL: presentAsSheet was rejected\n");
      return 1;
    }
    if (!sheet->isSheet() || sheet->sheetParent() != sheetParent.get() ||
        sheetParent->presentedSheet() != sheet.get()) {
      std::fprintf(stderr, "FAIL: sheet ownership state is wrong\n");
      return 1;
    }
    NSWindow* parentNative = (__bridge NSWindow*)sheetParent->nativeWindowHandle();
    NSWindow* sheetNative = (__bridge NSWindow*)sheet->nativeWindowHandle();
    if (parentNative == nil || sheetNative == nil || sheetNative.sheetParent != parentNative) {
      std::fprintf(stderr, "FAIL: AppKit did not attach the sheet to its parent\n");
      return 1;
    }
    for (int attempt = 0; attempt < 50 && sheetNative.sheetParent == nil; ++attempt) {
      [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    }
    coral::ui::Window::Options nestedOptions;
    nestedOptions.width = 220;
    nestedOptions.height = 140;
    nestedOptions.title = "Nested sheet";
    std::shared_ptr<coral::ui::Window> nested(
      coral::ui::Window::create(nestedOptions).release());
    if (nested == nullptr) {
      std::fprintf(stderr, "FAIL: nested sheet window could not be created\n");
      return 1;
    }
    int nestedResult = -1;
    int nestedCompletions = 0;
    if (!sheet->presentAsSheet(nested, [&](int result) {
          nestedResult = result;
          ++nestedCompletions;
        })) {
      std::fprintf(stderr, "FAIL: nested presentAsSheet was rejected\n");
      return 1;
    }
    NSWindow* nestedNative = (__bridge NSWindow*)nested->nativeWindowHandle();
    if (nestedNative == nil || nestedNative.sheetParent != sheetNative) {
      std::fprintf(stderr, "FAIL: AppKit did not attach the nested sheet\n");
      return 1;
    }
    sheetParent->dismissSheet(static_cast<int>(coral::ui::SheetResult::Accepted));
    for (int attempt = 0; attempt < 200 && (sheetCompletions == 0 || nestedCompletions == 0);
         ++attempt) {
      [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    }
    if (sheetCompletions != 1 || nestedCompletions != 1 ||
        sheetResult != static_cast<int>(coral::ui::SheetResult::Accepted) ||
        nestedResult != static_cast<int>(coral::ui::SheetResult::Cancelled) ||
        sheet->isSheet() || nested->isSheet() || sheetParent->presentedSheet() != nullptr ||
        sheet->presentedSheet() != nullptr) {
      std::fprintf(stderr, "FAIL: native sheet completion did not run exactly once\n");
      return 1;
    }
    sheetParent->requestClose();
    sheet->requestClose();

    // Titlebar-band routing: an application control drawn under the native titlebar (the
    // CapCut-style layout) must receive its click instead of the titlebar starting a window drag.
    {
      coral::ui::Window::Options captionOptions;
      captionOptions.headless = false;
      captionOptions.width = 420;
      captionOptions.height = 280;
      captionOptions.decorations = coral::ui::Window::Decorations::Client;
      auto captionWindow = coral::ui::Window::create(captionOptions);
      if (captionWindow == nullptr) {
        std::fprintf(stderr, "FAIL: titlebar-caption window could not be created\n");
        return 1;
      }
      auto captionRoot = std::make_shared<coral::ui::ColorLayer>(
        coral::ui::Color::MakeRGBA8(20, 20, 24, 255));
      captionRoot->setBounds(coral::ui::Rect::MakeWH(420.0f, 280.0f));
      auto exportButton = std::make_shared<coral::ui::Button>("Export", nullptr);
      exportButton->setBounds(coral::ui::Rect::MakeLTRB(300.0f, 6.0f, 400.0f, 30.0f));
      captionRoot->addChild(exportButton);
      bool exportClicked = false;
      exportButton->setOnClick([&exportClicked] { exportClicked = true; });
      captionWindow->setRoot(captionRoot);
      if (!captionWindow->renderFrame()) {
        std::fprintf(stderr, "FAIL: titlebar-caption window did not render\n");
        return 1;
      }
      captionWindow->pump();
      NSWindow* nativeCaption = (__bridge NSWindow*)captionWindow->nativeWindowHandle();
      NSView* coralView = findCoralContentView(nativeCaption.contentView);
      const coral::ui::Insets insets = captionWindow->safeAreaInsets();
      if (nativeCaption == nil || coralView == nil) {
        std::fprintf(stderr, "FAIL: titlebar-caption window has no CoralUI content view\n");
        return 1;
      }
      if (!(insets.top > 18.0f)) {
        std::fprintf(stderr, "FAIL: titlebar band is too small for the routing fixture (%.1f)\n",
          static_cast<double>(insets.top));
        return 1;
      }
      // The event is expressed in the content view's own space, so it lands on the control whatever
      // the window frame/titlebar offsets are.
      const NSPoint viewPoint = NSMakePoint(350.0, coralView.bounds.size.height - 18.0);
      const NSPoint location = [coralView convertPoint:viewPoint toView:nil];
      const NSTimeInterval now = [[NSDate date] timeIntervalSince1970];
      NSEvent* down = [NSEvent mouseEventWithType:NSEventTypeLeftMouseDown location:location
        modifierFlags:0 timestamp:now windowNumber:nativeCaption.windowNumber context:nil
        eventNumber:1 clickCount:1 pressure:1.0];
      NSEvent* up = [NSEvent mouseEventWithType:NSEventTypeLeftMouseUp location:location
        modifierFlags:0 timestamp:now windowNumber:nativeCaption.windowNumber context:nil
        eventNumber:2 clickCount:1 pressure:0.0];
      [nativeCaption sendEvent:down];
      [nativeCaption sendEvent:up];
      if (!exportClicked) {
        std::fprintf(stderr,
          "FAIL: a control in the titlebar band did not receive its click "
          "(insets top=%.1f left=%.1f)\n",
          static_cast<double>(insets.top), static_cast<double>(insets.left));
        return 1;
      }
      captionWindow->requestClose();
    }

    std::printf("native AX/IME/symbol/alert/lifecycle/spell smoke: roles, AXPress, IME commit, "
                "%dx%d SF Symbol, native alerts, lifecycle, %zu spell issues, %zu suggestions, "
                "input=%s locale=%s h24=%d weekStart=%d\n", symbol.width(), symbol.height(),
                issues.size(), suggestions.size(), inputSource.id.c_str(), locale.identifier.c_str(),
                locale.uses24HourClock ? 1 : 0, locale.firstWeekday);
    return 0;
  }
}
