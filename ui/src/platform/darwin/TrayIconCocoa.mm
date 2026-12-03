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

#include <coral/ui/TrayIcon.h>

#import <Cocoa/Cocoa.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace coral::ui {

namespace {

NSImage* trayImage(const std::string& path) {
  NSImage* image = nil;
  if (!path.empty()) {
    NSString* file = [NSString stringWithUTF8String:path.c_str()];
    if (file != nil) image = [[NSImage alloc] initWithContentsOfFile:file];
  }
  if (image == nil) {
    if (@available(macOS 11.0, *)) {
      // A full app icon is a rounded square; as a template it becomes an anonymous white block.
      // Prefer a template-friendly symbol unless the caller supplied an explicit tray image.
      image = [NSImage imageWithSystemSymbolName:@"c.circle"
                        accessibilityDescription:@"CoralUI"];
    }
  }
  if (image == nil) {
    // A command-line process without a bundle icon still needs a visible status item.
    image = [[NSImage alloc] initWithSize:NSMakeSize(18.0, 18.0)];
    [image lockFocus];
    [[NSColor blackColor] setFill];
    NSRectFill(NSMakeRect(3.0, 3.0, 12.0, 12.0));
    [image unlockFocus];
  }
  if (image != nil) {
    image = [image copy];
    image.size = NSMakeSize(18.0, 18.0);
    [image setTemplate:YES];
  }
  return image;
}

} // namespace anonymous

} // namespace coral::ui

@interface CoralTrayTarget : NSObject <NSMenuDelegate>
@property(nonatomic, assign) NSStatusItem* item;
@property(nonatomic, strong) NSMenu* menu;
@property(nonatomic, copy) void (^clickHandler)(void);
@property(nonatomic, copy) void (^selectHandler)(uint32_t);
- (void)clicked:(id)sender;
- (void)menuSelected:(NSMenuItem*)item;
@end

@implementation CoralTrayTarget

@synthesize item = _item;
@synthesize menu = _menu;
@synthesize clickHandler = _clickHandler;
@synthesize selectHandler = _selectHandler;

- (void)clicked:(id)sender {
  (void)sender;
  if (_clickHandler) _clickHandler();
}

- (void)menuWillOpen:(NSMenu*)menu {
  (void)menu;
  if (_clickHandler) _clickHandler();
}

- (void)menuSelected:(NSMenuItem*)item {
  if (_selectHandler) _selectHandler(static_cast<uint32_t>(item.tag));
}

@end

namespace coral::ui {

struct TrayIcon::Impl {
  NSStatusItem* item = nil;
  CoralTrayTarget* target = nil;
  NSMenu* menu = nil;
  std::function<void()> click;
  std::function<void(uint32_t)> menuAction;

  ~Impl() {
    if (target != nil) {
      target.item = nil;
      target.menu = nil;
      target.clickHandler = nil;
      target.selectHandler = nil;
    }
    if (item != nil) {
      item.menu = nil;
      [[NSStatusBar systemStatusBar] removeStatusItem:item];
      item = nil;
    }
    menu = nil;
    target = nil;
  }
};

std::unique_ptr<TrayIcon> TrayIcon::create(const std::string_view iconPath,
    const std::string_view tooltip) {
  if (![NSThread isMainThread]) return nullptr;
  @autoreleasepool {
    auto impl = std::make_unique<Impl>();
    impl->item = [[NSStatusBar systemStatusBar]
      statusItemWithLength:NSVariableStatusItemLength];
    if (impl->item == nil) return nullptr;
    impl->target = [[CoralTrayTarget alloc] init];
    TrayIcon::Impl* raw = impl.get();
    impl->target.clickHandler = ^{
      if (raw->click) raw->click();
    };
    impl->target.selectHandler = ^(uint32_t identifier) {
      if (raw->menuAction) raw->menuAction(identifier);
    };
    impl->target.item = impl->item;
    impl->item.button.target = impl->target;
    impl->item.button.action = @selector(clicked:);
    impl->item.button.image = trayImage(std::string(iconPath));
    impl->item.button.imagePosition = NSImageOnly;
    if (!tooltip.empty()) {
      NSString* text = [NSString stringWithUTF8String:std::string(tooltip).c_str()];
      if (text != nil) {
        impl->item.button.toolTip = text;
        impl->item.button.accessibilityLabel = text;
      }
    } else {
      impl->item.button.accessibilityLabel = @"CoralUI";
    }
    impl->item.visible = YES;
    return std::unique_ptr<TrayIcon>(new TrayIcon(std::move(impl)));
  }
}

TrayIcon::TrayIcon(std::unique_ptr<Impl> impl) : mImpl(std::move(impl)) {}

TrayIcon::~TrayIcon() = default;

bool TrayIcon::setIcon(const std::string_view iconPath) {
  if (mImpl == nullptr || mImpl->item == nil) return false;
  @autoreleasepool {
    mImpl->item.button.image = trayImage(std::string(iconPath));
  }
  return mImpl->item.button.image != nil;
}

bool TrayIcon::setTooltip(const std::string_view tooltip) {
  if (mImpl == nullptr || mImpl->item == nil) return false;
  if (tooltip.empty()) {
    mImpl->item.button.toolTip = nil;
    mImpl->item.button.accessibilityLabel = @"CoralUI";
  } else {
    NSString* text = [NSString stringWithUTF8String:std::string(tooltip).c_str()];
    mImpl->item.button.toolTip = text;
    mImpl->item.button.accessibilityLabel = text;
  }
  return true;
}

bool TrayIcon::setMenu(std::vector<TrayMenuItem> items,
    std::function<void(uint32_t)> handler) {
  if (mImpl == nullptr || mImpl->item == nil) return false;
  mImpl->menuAction = std::move(handler);
  if (items.empty()) {
    mImpl->menu = nil;
    mImpl->target.menu = nil;
    mImpl->item.menu = nil;
    mImpl->item.button.action = @selector(clicked:);
    mImpl->item.button.target = mImpl->target;
    return true;
  }
  NSMenu* menu = [[NSMenu alloc] initWithTitle:@"Coral"];
  menu.autoenablesItems = NO;
  for (const TrayMenuItem& entry: items) {
    if (entry.separator) {
      [menu addItem:[NSMenuItem separatorItem]];
      continue;
    }
    NSString* title = entry.label.empty() ? [NSString stringWithFormat:@"%u", entry.id]
      : [NSString stringWithUTF8String:entry.label.c_str()];
    NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:title ?: @""
      action:@selector(menuSelected:) keyEquivalent:@""];
    item.target = mImpl->target;
    item.tag = static_cast<NSInteger>(entry.id);
    item.enabled = entry.enabled ? YES : NO;
    item.state = entry.checked ? NSControlStateValueOn : NSControlStateValueOff;
    if (!entry.iconPath.empty()) {
      NSString* iconFile = [NSString stringWithUTF8String:entry.iconPath.c_str()];
      NSImage* icon = iconFile != nil ? [[NSImage alloc] initWithContentsOfFile:iconFile] : nil;
      if (icon != nil) {
        icon.size = NSMakeSize(16.0, 16.0);
        item.image = icon;
      }
    }
    [menu addItem:item];
  }
  mImpl->menu = menu;
  // Let AppKit own the status-item menu; the menu delegate still reports the click.
  menu.delegate = mImpl->target;
  mImpl->target.menu = menu;
  mImpl->item.menu = menu;
  mImpl->item.button.target = mImpl->target;
  mImpl->item.button.action = @selector(clicked:);
  return true;
}

void TrayIcon::setClickHandler(std::function<void()> handler) {
  if (mImpl == nullptr || mImpl->item == nil) return;
  mImpl->click = std::move(handler);
  mImpl->item.button.target = mImpl->target;
  mImpl->item.button.action = @selector(clicked:);
}

void TrayIcon::setVisible(const bool visible) {
  if (mImpl != nullptr && mImpl->item != nil) mImpl->item.visible = visible ? YES : NO;
}

} // namespace coral::ui
