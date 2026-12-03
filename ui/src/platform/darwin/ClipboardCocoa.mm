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
 * @file ClipboardCocoa.mm
 *
 * The macOS clipboard: `NSPasteboard` with the MIME types the framework's clipboard speaks.
 *
 * `NSPasteboard` is a single-owner pasteboard, so a write replaces the previous content, matching the
 * Win32 backend. The framework's clipboard API is MIME-first, which keeps the caller unaware that
 * AppKit names its types (`public.utf8-plain-text`, `public.html`, `public.png`, `public.file-url`).
 */

#include "../../ClipboardPlatform.h"

#include <coral/ui/Clipboard.h>

#import <Cocoa/Cocoa.h>

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace coral::ui::detail {

namespace {

/** Resolves an AppKit UTF-8 pasteboard string into the framework's byte-oriented string. */
std::string fromNSString(NSString* text) {
  if (text == nil) return {};
  const char* utf8 = text.UTF8String;
  return utf8 != nullptr ? std::string(utf8) : std::string();
}

NSString* toNSString(const std::string_view text) {
  return [[NSString alloc] initWithBytes:text.data() length:text.size()
                                encoding:NSUTF8StringEncoding];
}

/** Splits a `text/uri-list` payload into one path/URL per line, ignoring comments. */
std::vector<std::string> uriListLines(const std::string& list) {
  std::vector<std::string> lines;
  size_t offset = 0;
  while (offset < list.size()) {
    size_t end = list.find('\n', offset);
    if (end == std::string::npos) end = list.size();
    std::string line = list.substr(offset, end - offset);
    offset = end + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line.front() == '#') continue;
    lines.push_back(std::move(line));
  }
  return lines;
}

class CocoaClipboard final : public Clipboard {
 public:
  ~CocoaClipboard() override {
    for (const std::string& directory: mVirtualDirectories) {
      NSString* path = [NSString stringWithUTF8String:directory.c_str()];
      if (path != nil) {
        [[NSFileManager defaultManager] removeItemAtPath:path error:nil];
      }
    }
  }

  [[nodiscard]] std::string get(const std::string& mime) const override {
    NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
    if (mime == "text/plain") {
      return fromNSString([pasteboard stringForType:NSPasteboardTypeString]);
    }
    if (mime == "text/html") {
      return fromNSString([pasteboard stringForType:NSPasteboardTypeHTML]);
    }
    if (mime == "text/uri-list") {
      return readFiles(pasteboard);
    }
    if (mime == "image/png") {
      return dataString([pasteboard dataForType:NSPasteboardTypePNG]);
    }
    if (mime == "text/rtf") {
      return dataString([pasteboard dataForType:NSPasteboardTypeRTF]);
    }
    // Unknown MIME types are stored under their own pasteboard type name, mirroring the Win32
    // backend's registered clipboard format. This keeps application-private MIME transfers intact.
    if (!mime.empty()) return dataString([pasteboard dataForType:toNSString(mime)]);
    return {};
  }

  bool set(const std::string& mime, std::string data) override {
    NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
    return writeFormat(pasteboard, mime, data, true);
  }

  bool setVirtualFiles(std::vector<VirtualFile> files) override {
    if (files.empty()) return false;
    @autoreleasepool {
      NSString* directory = [NSTemporaryDirectory()
        stringByAppendingPathComponent:[NSString stringWithFormat:@"CoralUI-clipboard-%@",
          [NSUUID UUID].UUIDString]];
      NSError* directoryError = nil;
      if (![[NSFileManager defaultManager] createDirectoryAtPath:directory
                                    withIntermediateDirectories:YES
                                                     attributes:nil
                                                          error:&directoryError]) {
        return false;
      }
      NSMutableArray<NSURL*>* urls = [NSMutableArray arrayWithCapacity:files.size()];
      for (const VirtualFile& file: files) {
        NSString* rawName = [NSString stringWithUTF8String:file.name.c_str()];
        NSString* name = rawName.lastPathComponent;
        if (name.length == 0 || [name isEqualToString:@"."] || [name isEqualToString:@".."]) {
          name = @"file";
        }
        NSString* path = [directory stringByAppendingPathComponent:name];
        NSData* contents = [NSData dataWithBytes:file.contents.data()
                                          length:file.contents.size()];
        NSError* writeError = nil;
        if (![contents writeToURL:[NSURL fileURLWithPath:path]
                         options:NSDataWritingAtomic
                           error:&writeError]) {
          [[NSFileManager defaultManager] removeItemAtPath:directory error:nil];
          return false;
        }
        [urls addObject:[NSURL fileURLWithPath:path]];
      }
      NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
      [pasteboard clearContents];
      if (![pasteboard writeObjects:urls] || urls.count == 0) {
        [[NSFileManager defaultManager] removeItemAtPath:directory error:nil];
        return false;
      }
      const char* utf8 = directory.UTF8String;
      if (utf8 != nullptr) mVirtualDirectories.emplace_back(utf8);
      return true;
    }
  }

  bool setFormats(const std::vector<Format>& formats) override {
    if (formats.empty()) return false;
    NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
    [pasteboard clearContents];
    bool written = true;
    for (const Format& format: formats) {
      if (!writeFormat(pasteboard, format.mime, format.data, false)) written = false;
    }
    return written;
  }

  [[nodiscard]] std::vector<std::string> formats() const override {
    NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
    std::vector<std::string> result;
    for (NSString* type in pasteboard.types) {
      if ([type isEqualToString:NSPasteboardTypeString]) {
        result.emplace_back("text/plain");
      } else if ([type isEqualToString:NSPasteboardTypeHTML]) {
        result.emplace_back("text/html");
      } else if ([type isEqualToString:NSPasteboardTypeFileURL] ||
                 [type isEqualToString:NSPasteboardTypeURL]) {
        result.emplace_back("text/uri-list");
      } else if ([type isEqualToString:NSPasteboardTypePNG]) {
        result.emplace_back("image/png");
      } else if ([type isEqualToString:NSPasteboardTypeRTF]) {
        result.emplace_back("text/rtf");
      } else if ([type containsString:@"/"]) {
        result.emplace_back(fromNSString(type));
      }
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    return result;
  }

 private:
  static std::string dataString(NSData* data) {
    if (data == nil || data.length == 0) return {};
    return std::string(static_cast<const char*>(data.bytes), data.length);
  }

  static bool writeFormat(NSPasteboard* pasteboard, const std::string& mime,
      const std::string& data, const bool clear) {
    if (mime == "text/uri-list") return writeFiles(pasteboard, data, clear);
    if (clear) [pasteboard clearContents];
    if (mime == "text/plain") {
      return [pasteboard setString:toNSString(data) forType:NSPasteboardTypeString];
    }
    if (mime == "text/html") {
      return [pasteboard setString:toNSString(data) forType:NSPasteboardTypeHTML];
    }
    NSData* bytes = [NSData dataWithBytes:data.data() length:data.size()];
    if (mime == "image/png") return [pasteboard setData:bytes forType:NSPasteboardTypePNG];
    if (mime == "text/rtf") return [pasteboard setData:bytes forType:NSPasteboardTypeRTF];
    if (mime.empty()) return false;
    return [pasteboard setData:bytes forType:toNSString(mime)];
  }

  static std::string readFiles(NSPasteboard* pasteboard) {
    NSArray<NSURL*>* urls = [pasteboard readObjectsForClasses:@[ [NSURL class] ]
                                                       options:@{ NSPasteboardURLReadingFileURLsOnlyKey: @YES }];
    if (urls == nil || urls.count == 0) return {};
    std::string list;
    for (NSURL* url in urls) {
      if (!list.empty()) list += "\r\n";
      const char* path = url.path.UTF8String;
      if (path != nullptr) list += path;
    }
    return list;
  }

  std::vector<std::string> mVirtualDirectories;

  static bool writeFiles(NSPasteboard* pasteboard, const std::string& list, const bool clear) {
    NSMutableArray<NSURL*>* urls = [NSMutableArray array];
    for (const std::string& line: uriListLines(list)) {
      NSString* text = toNSString(line);
      if (text == nil) continue;
      NSURL* url = [text hasPrefix:@"file://"] ? [NSURL URLWithString:text]
                                               : [NSURL fileURLWithPath:text];
      if (url != nil) [urls addObject:url];
    }
    if (urls.count == 0) return false;
    if (clear) [pasteboard clearContents];
    return [pasteboard writeObjects:urls];
  }
};

} // namespace

std::shared_ptr<Clipboard> createPlatformClipboard() {
  return std::make_shared<CocoaClipboard>();
}

uint64_t platformClipboardChangeCount() {
  return static_cast<uint64_t>([NSPasteboard generalPasteboard].changeCount);
}

} // namespace coral::ui::detail
