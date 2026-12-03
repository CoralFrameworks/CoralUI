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

#include "../../RecentDocuments.h"

#import <Cocoa/Cocoa.h>

#include <string>

namespace coral::ui::detail {

void addRecentDocument(const std::string_view path) {
  if (path.empty()) return;
  NSString* nativePath = [NSString stringWithUTF8String:std::string(path).c_str()];
  if (nativePath == nil) return;
  NSURL* url = [NSURL fileURLWithPath:nativePath];
  if (url == nil) return;
  const auto note = ^{
    [[NSDocumentController sharedDocumentController] noteNewRecentDocumentURL:url];
  };
  if ([NSThread isMainThread]) {
    note();
  } else {
    dispatch_async(dispatch_get_main_queue(), note);
  }
}

void clearRecentDocuments() {
  const auto clear = ^{
    [[NSDocumentController sharedDocumentController] clearRecentDocuments:nil];
  };
  if ([NSThread isMainThread]) {
    clear();
  } else {
    dispatch_async(dispatch_get_main_queue(), clear);
  }
}

} // namespace coral::ui::detail
