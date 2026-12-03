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

#include <coral/ui/ColorDialog.h>

#import <Cocoa/Cocoa.h>

#include <string>

@interface CoralColorDialogTarget : NSObject <NSWindowDelegate>
@property(nonatomic) BOOL accepted;
- (void)accept:(id)sender;
- (void)cancel:(id)sender;
@end

@implementation CoralColorDialogTarget

@synthesize accepted = _accepted;

- (void)accept:(id)sender {
  (void)sender;
  _accepted = YES;
  [NSApp stopModalWithCode:NSModalResponseOK];
}

- (void)cancel:(id)sender {
  (void)sender;
  _accepted = NO;
  [NSApp stopModalWithCode:NSModalResponseCancel];
}

- (void)windowWillClose:(NSNotification*)notification {
  (void)notification;
  [NSApp stopModalWithCode:NSModalResponseCancel];
}

@end

namespace coral::ui {

namespace {

NSColor* nativeColor(const Color color) {
  return [NSColor colorWithSRGBRed:color.red green:color.green blue:color.blue
                             alpha:color.alpha];
}

Color fromNativeColor(NSColor* color) {
  NSColor* srgb = [color colorUsingColorSpace:[NSColorSpace sRGBColorSpace]];
  if (srgb == nil) srgb = color;
  return Color(static_cast<float>(srgb.redComponent), static_cast<float>(srgb.greenComponent),
    static_cast<float>(srgb.blueComponent), static_cast<float>(srgb.alphaComponent));
}

} // namespace anonymous

ColorDialogResult showColorDialog(const Color initial, const ColorDialogOptions& options) {
  ColorDialogResult result;
  result.color = initial;
  if (![NSThread isMainThread]) return result;

  @autoreleasepool {
    NSColorPanel* panel = [NSColorPanel sharedColorPanel];
    panel.showsAlpha = options.preserveAlpha ? YES : NO;
    panel.color = nativeColor(initial);
    CoralColorDialogTarget* target = [[CoralColorDialogTarget alloc] init];
    panel.delegate = target;

    NSView* accessory = [[NSView alloc] initWithFrame:NSMakeRect(0.0, 0.0, 220.0, 34.0)];
    NSButton* cancel = [NSButton buttonWithTitle:@"Cancel" target:target
                                          action:@selector(cancel:)];
    cancel.frame = NSMakeRect(100.0, 3.0, 56.0, 28.0);
    cancel.bezelStyle = NSBezelStyleRounded;
    NSButton* confirm = [NSButton buttonWithTitle:@"OK" target:target
                                           action:@selector(accept:)];
    confirm.frame = NSMakeRect(160.0, 3.0, 56.0, 28.0);
    confirm.bezelStyle = NSBezelStyleRounded;
    [accessory addSubview:cancel];
    [accessory addSubview:confirm];
    panel.accessoryView = accessory;

    [panel makeKeyAndOrderFront:nil];
    const NSModalResponse response = [NSApp runModalForWindow:panel];
    const Color selected = fromNativeColor(panel.color);
    panel.accessoryView = nil;
    panel.delegate = nil;
    [panel orderOut:nil];
    target = nil;
    if (response == NSModalResponseOK) {
      result.color = selected;
      if (!options.preserveAlpha) result.color.alpha = 1.0f;
      result.accepted = true;
    }
  }
  return result;
}

bool pickScreenColor(Color& color, std::string* error) {
  if (![NSThread isMainThread]) {
    if (error != nullptr) *error = "pickScreenColor must run on the UI thread";
    return false;
  }
  if (@available(macOS 10.15, *)) {
    @autoreleasepool {
      __block NSColor* picked = nil;
      __block bool finished = false;
      NSColorSampler* sampler = [[NSColorSampler alloc] init];
      [sampler showSamplerWithSelectionHandler:^(NSColor* selected) {
        picked = selected;
        finished = true;
      }];
      while (!finished) {
        @autoreleasepool {
          [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode
                                   beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
        }
      }
      if (picked == nil) {
        if (error != nullptr) *error = "the screen colour sampler was cancelled";
        return false;
      }
      color = fromNativeColor(picked);
      return true;
    }
  }
  if (error != nullptr) *error = "the screen colour sampler requires macOS 10.15";
  return false;
}

} // namespace coral::ui
