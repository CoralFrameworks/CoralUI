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

/**
 * @file FileDialogCocoa.mm
 *
 * The native macOS open/save panels. `showPlatformFileDialog` is synchronous by contract, so this
 * runs `NSSavePanel`/`NSOpenPanel` modally and returns the accepted URLs as paths. The panel's own
 * modal loop pumps AppKit events while it is open; the framework's frame loop resumes afterwards.
 */

#include "../../FileDialogPlatform.h"

#include <coral/ui/Window.h>

#import <Cocoa/Cocoa.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <string>
#include <vector>

namespace coral::ui::detail {

namespace {

std::string pathFromURL(NSURL* url) {
  if (url == nil) return {};
  const char* path = url.path.UTF8String;
  return path != nullptr ? std::string(path) : std::string();
}

/**
 * Applies the framework's extension filters to a panel.
 *
 * `*` is the framework's "all files" marker, not a filename extension. Passing it to
 * `UTType typeWithFilenameExtension:` produces a dynamic type whose extension is literally `*`, and
 * putting that type in `allowedContentTypes` makes AppKit treat every selected file as invalid (the
 * Open button stays disabled). A wildcard filter therefore contributes nothing here; when it is the
 * only filter the panel is left without a content-type restriction, which is AppKit's "all files".
 */
void applyFilters(NSSavePanel* panel, const FileDialogOptions& options) {
  if (options.filters.empty()) return;
  NSMutableArray<NSString*>* extensions = [NSMutableArray array];
  for (const FileDialogFilter& filter: options.filters) {
    for (const std::string& extension: filter.extensions) {
      if (extension.empty() || extension == "*") continue;
      NSString* value = [NSString stringWithUTF8String:extension.c_str()];
      if (value != nil) [extensions addObject:value];
    }
  }
  // No concrete extension to filter on: a caller that named only `*` gets the panel's default,
  // which is every file.
  if (extensions.count == 0) return;
  if (@available(macOS 11.0, *)) {
    NSMutableArray<UTType*>* types = [NSMutableArray arrayWithCapacity:extensions.count];
    for (NSString* extension in extensions) {
      UTType* type = [UTType typeWithFilenameExtension:extension];
      if (type != nil) [types addObject:type];
    }
    if (types.count > 0) {
      panel.allowedContentTypes = types;
      return;
    }
  }
  // Older systems: `allowedFileTypes` is the only extension-based API. Kept as the fallback rather
  // than dropping the filter on a deployment target below macOS 11.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  panel.allowedFileTypes = extensions;
#pragma clang diagnostic pop
}

/** Splits a default path into its parent directory and the file name, which the panels expect. */
void applyDefaultPath(NSSavePanel* panel, const std::string& path) {
  if (path.empty()) return;
  NSString* full = [NSString stringWithUTF8String:path.c_str()];
  if (full == nil) return;
  BOOL isDirectory = NO;
  if ([[NSFileManager defaultManager] fileExistsAtPath:full isDirectory:&isDirectory] && isDirectory) {
    panel.directoryURL = [NSURL fileURLWithPath:full isDirectory:YES];
    return;
  }
  panel.directoryURL = [NSURL fileURLWithPath:[full stringByDeletingLastPathComponent]
                                  isDirectory:YES];
  panel.nameFieldStringValue = [full lastPathComponent];
}

} // namespace

FileDialogResult showPlatformFileDialog(const FileDialogKind kind,
    const FileDialogOptions& options) {
  FileDialogResult result;
  @autoreleasepool {
    if (![NSThread isMainThread]) {
      // AppKit panels are main-thread objects; refusing is better than a crash from a worker.
      return result;
    }
    // A launch-time panel has no key window yet; without activation it can run modally behind the
    // previously active app, which looks like a hang to the user.
    [NSApp activateIgnoringOtherApps:YES];

    NSSavePanel* panel = nil;
    NSOpenPanel* openPanel = nil;
    if (kind == FileDialogKind::OpenFile) {
      openPanel = [NSOpenPanel openPanel];
      openPanel.canChooseFiles = options.canChooseFiles;
      openPanel.canChooseDirectories = options.canChooseDirectories;
      openPanel.allowsMultipleSelection = options.allowMultiple;
      panel = openPanel;
    } else {
      panel = [NSSavePanel savePanel];
      panel.canCreateDirectories = YES;
    }
    if (panel == nil) return result;

    if (!options.title.empty()) {
      panel.title = [NSString stringWithUTF8String:options.title.c_str()];
    }
    if (options.accessoryView != nullptr) {
      NSView* accessory = (__bridge NSView*)options.accessoryView;
      if ([accessory isKindOfClass:[NSView class]]) panel.accessoryView = accessory;
    }
    if (!options.defaultPath.empty()) applyDefaultPath(panel, options.defaultPath);
    applyFilters(panel, options);

    // Create the panel before activating: an app without any window cannot become active, and the
    // panel would then run modally behind the previously active application.
    [NSApp activateIgnoringOtherApps:YES];
    [panel makeKeyAndOrderFront:nil];

    // If the caller named a parent and that window is the active one, run the panel as a sheet:
    // the dialog stays attached to its window like every other macOS document panel. The public
    // API is synchronous, so this waits for the completion handler on the main run loop; a detached
    // app-modal panel remains the fallback for a hidden/inactive parent.
    NSWindow* parent = nil;
    if (options.parent != nullptr && NSApp.isActive) {
      parent = (__bridge NSWindow*)options.parent->nativeWindowHandle();
      if (parent == nil || !parent.isVisible) {
        parent = [NSApp keyWindow] != nil ? [NSApp keyWindow] : [NSApp mainWindow];
      }
      if (parent != nil && !parent.isVisible) parent = nil;
    }
    NSModalResponse response = NSModalResponseCancel;
    if (parent != nil) {
      __block BOOL finished = NO;
      __block NSModalResponse sheetResponse = NSModalResponseCancel;
      [panel beginSheetModalForWindow:parent completionHandler:^(NSModalResponse value) {
        sheetResponse = value;
        finished = YES;
      }];
      while (!finished) {
        @autoreleasepool {
          // NSOpenPanel's directory browser runs its own modal/tracking loop. Servicing only
          // NSDefaultRunLoopMode while the sheet is up leaves mouse tracking and the asynchronous
          // directory load without a run-loop mode to land in, which shows up as a spinning
          // cursor when the user clicks into a folder. Common modes include the modal-panel and
          // event-tracking modes, and still service ordinary UI callbacks.
          [[NSRunLoop currentRunLoop] runMode:NSModalPanelRunLoopMode
                                   beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
          [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode
                                   beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
        }
      }
      response = sheetResponse;
    } else {
      response = [panel runModal];
    }
    if (response != NSModalResponseOK) return result;

    result.accepted = true;
    if (openPanel != nil) {
      for (NSURL* url in openPanel.URLs) {
        const std::string path = pathFromURL(url);
        if (!path.empty()) result.paths.push_back(path);
      }
    } else {
      const std::string path = pathFromURL(panel.URL);
      if (!path.empty()) result.paths.push_back(path);
    }
  }
  return result;
}

} // namespace coral::ui::detail
