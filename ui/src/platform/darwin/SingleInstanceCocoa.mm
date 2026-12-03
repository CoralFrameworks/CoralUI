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

#include <coral/ui/SingleInstance.h>

#include "../../ApplicationLifecycleInternal.h"

#import <Foundation/Foundation.h>

#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cctype>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace coral::ui {

namespace {

std::string sanitizedIdentifier(const std::string_view id) {
  std::string value;
  value.reserve(id.size());
  for (const char character: id) {
    if (std::isalnum(static_cast<unsigned char>(character)) || character == '_' ||
        character == '-') {
      value.push_back(character);
    } else {
      value.push_back('_');
    }
  }
  return value.empty() ? std::string("default") : value;
}

NSString* lockDirectory() {
  NSArray<NSString*>* paths = NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory,
    NSUserDomainMask, YES);
  NSString* base = paths.count > 0 ? paths.firstObject : NSTemporaryDirectory();
  if (base.length == 0) base = NSTemporaryDirectory();
  NSString* directory = [base stringByAppendingPathComponent:@"CoralUI/SingleInstance"];
  [[NSFileManager defaultManager] createDirectoryAtPath:directory
                            withIntermediateDirectories:YES
                                             attributes:nil
                                                  error:nil];
  return directory;
}

} // namespace anonymous

struct SingleInstance::Impl {
  std::string notificationName;
  int lockDescriptor = -1;
  bool primary = false;
  id observer = nil;

  ~Impl() {
    if (observer != nil) {
      [[NSDistributedNotificationCenter defaultCenter] removeObserver:observer];
      observer = nil;
    }
    if (lockDescriptor >= 0) {
      (void)::flock(lockDescriptor, LOCK_UN);
      (void)::close(lockDescriptor);
      lockDescriptor = -1;
    }
  }

  void startObserving() {
    observer = [[NSDistributedNotificationCenter defaultCenter]
      addObserverForName:[NSString stringWithUTF8String:notificationName.c_str()]
                  object:nil
                   queue:[NSOperationQueue mainQueue]
              usingBlock:^(NSNotification* note) {
        NSArray<NSString*>* nativeFiles = note.userInfo[@"files"];
        std::vector<std::string> files;
        if ([nativeFiles isKindOfClass:[NSArray class]]) {
          for (NSString* file in nativeFiles) {
            if (![file isKindOfClass:[NSString class]]) continue;
            const char* utf8 = file.UTF8String;
            if (utf8 != nullptr) files.emplace_back(utf8);
          }
        }
        const bool reopen = [note.userInfo[@"reopen"] boolValue];
        if (reopen || files.empty()) {
          detail::dispatchReopen();
        } else {
          detail::dispatchOpenFiles(std::move(files));
        }
      }];
  }

  bool postActivation(const std::vector<std::string>& files) const {
    NSMutableArray<NSString*>* paths = [NSMutableArray arrayWithCapacity:files.size()];
    for (const std::string& file: files) {
      NSString* path = [NSString stringWithUTF8String:file.c_str()];
      if (path != nil) [paths addObject:path];
    }
    NSDictionary* info = @{
      @"files": paths,
      @"reopen": @(files.empty()),
    };
    @try {
      [[NSDistributedNotificationCenter defaultCenter]
        postNotificationName:[NSString stringWithUTF8String:notificationName.c_str()]
                      object:nil
                    userInfo:info
          deliverImmediately:YES];
      return true;
    } @catch (NSException*) {
      return false;
    }
  }
};

std::unique_ptr<SingleInstance> SingleInstance::acquire(const std::string_view id) {
  @autoreleasepool {
    const std::string name = sanitizedIdentifier(id);
    NSString* directory = lockDirectory();
    if (directory == nil) return nullptr;
    NSString* file = [directory stringByAppendingPathComponent:
      [NSString stringWithFormat:@"%s.lock", name.c_str()]];
    const int descriptor = ::open(file.fileSystemRepresentation, O_CREAT | O_RDWR, 0600);
    if (descriptor < 0) return nullptr;

    auto impl = std::make_unique<Impl>();
    impl->notificationName = "com.coralui.single-instance." + name;
    if (::flock(descriptor, LOCK_EX | LOCK_NB) == 0) {
      impl->primary = true;
      impl->lockDescriptor = descriptor;
      impl->startObserving();
    } else {
      (void)::close(descriptor);
      if (errno != EWOULDBLOCK && errno != EAGAIN) return nullptr;
    }
    return std::unique_ptr<SingleInstance>(new SingleInstance(std::move(impl)));
  }
}

SingleInstance::SingleInstance(std::unique_ptr<Impl> impl) : mImpl(std::move(impl)) {}

SingleInstance::~SingleInstance() = default;

bool SingleInstance::isPrimary() const noexcept {
  return mImpl != nullptr && mImpl->primary;
}

bool SingleInstance::activate(const std::vector<std::string>& files) {
  if (mImpl == nullptr) return false;
  if (mImpl->primary) {
    if (files.empty()) {
      detail::dispatchReopen();
    } else {
      detail::dispatchOpenFiles(files);
    }
    return true;
  }
  return mImpl->postActivation(files);
}

} // namespace coral::ui
