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

#include <coral/ui/Translation.h>

#import <Foundation/Foundation.h>

#include <algorithm>
#include <string>

namespace coral::ui {

Locale Locale::system() {
  @autoreleasepool {
    NSArray<NSString*>* preferred = [NSLocale preferredLanguages];
    NSString* tag = preferred.count > 0 ? preferred.firstObject
                                        : [NSLocale currentLocale].localeIdentifier;
    if (tag.length == 0) return Locale{};
    std::string value = tag.UTF8String != nullptr ? std::string(tag.UTF8String) : std::string();
    std::replace(value.begin(), value.end(), '_', '-');
    if (value == "C" || value == "POSIX") return Locale{};
    return Locale::parse(value);
  }
}

} // namespace coral::ui
