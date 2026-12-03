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

#ifndef CORAL_UI_PLATFORM_LINUX_LINUXHANDLES_H
#define CORAL_UI_PLATFORM_LINUX_LINUXHANDLES_H

#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstddef>

#include <utility>

namespace coral::ui::linuxdetail {

/**
 * Owns one POSIX file descriptor and closes it exactly once.
 *
 * The Linux backends acquire descriptors for wake pipes, clipboard transfer pipes, lock files and
 * event loops. A raw `int` next to a hand-written `::close()` leaks on every early return, and a
 * double close hits an unrelated descriptor that reused the number -- the failure looks like an
 * unrelated read/write bug far from the close. This wrapper is the single place that closes.
 *
 * Negative values mean "nothing held" (the `open`/`pipe`/`accept` failure convention). Move-only:
 * `release()` hands the descriptor to a caller that transfers it (`dup2`, `exec` inheritance), and
 * the destructor closes whatever is still held.
 */
class UniqueFileDescriptor {
 public:
  UniqueFileDescriptor() = default;
  explicit UniqueFileDescriptor(const int value) noexcept : mValue(value) {}
  ~UniqueFileDescriptor() {
    reset();
  }
  UniqueFileDescriptor(const UniqueFileDescriptor&) = delete;
  UniqueFileDescriptor& operator=(const UniqueFileDescriptor&) = delete;
  UniqueFileDescriptor(UniqueFileDescriptor&& other) noexcept : mValue(other.release()) {}
  UniqueFileDescriptor& operator=(UniqueFileDescriptor&& other) noexcept {
    if (this != &other) reset(other.release());
    return *this;
  }

  [[nodiscard]] int get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue >= 0;
  }

  void reset(const int value = -1) noexcept {
    if (mValue >= 0 && mValue != value) ::close(mValue);
    mValue = value;
  }

  [[nodiscard]] int release() noexcept {
    const int value = mValue;
    mValue = -1;
    return value;
  }

 private:
  int mValue = -1;
};

/**
 * Owns an `mmap` region; the destructor unmaps it.
 *
 * The Wayland keymap arrives as a file descriptor that has to be mapped to be read as a string, and
 * the mapping has to survive the parsing that follows. A guard is what keeps a second early return
 * from leaking it.
 */
class MappedRegion {
 public:
  MappedRegion() = default;
  MappedRegion(void* address, const std::size_t length) noexcept
      : mAddress(address), mLength(length) {}
  ~MappedRegion() {
    reset();
  }
  MappedRegion(const MappedRegion&) = delete;
  MappedRegion& operator=(const MappedRegion&) = delete;

  [[nodiscard]] void* get() const noexcept {
    return valid() ? mAddress : nullptr;
  }
  explicit operator bool() const noexcept {
    return valid();
  }

  void reset(void* address = nullptr, const std::size_t length = 0) noexcept {
    if (valid() && mAddress != address) ::munmap(mAddress, mLength);
    mAddress = address;
    mLength = length;
  }

 private:
  [[nodiscard]] bool valid() const noexcept {
    return mAddress != nullptr && mAddress != MAP_FAILED;
  }

  void* mAddress = nullptr;
  std::size_t mLength = 0;
};
/**
 * Owns a `dlopen` handle; the destructor calls `dlclose`.
 *
 * The X11 backend keeps a vendor GLX library open for the life of the process on purpose (see the
 * NVIDIA note in `WindowX11.cpp`); a scoped wrapper is for probes that do not pin the library.
 */
class UniqueDlHandle {
 public:
  UniqueDlHandle() = default;
  explicit UniqueDlHandle(void* handle) noexcept : mValue(handle) {}
  ~UniqueDlHandle() {
    reset();
  }
  UniqueDlHandle(const UniqueDlHandle&) = delete;
  UniqueDlHandle& operator=(const UniqueDlHandle&) = delete;

  [[nodiscard]] void* get() const noexcept {
    return mValue;
  }
  explicit operator bool() const noexcept {
    return mValue != nullptr;
  }

  void reset(void* handle = nullptr) noexcept {
    if (mValue != nullptr && mValue != handle) ::dlclose(mValue);
    mValue = handle;
  }

 private:
  void* mValue = nullptr;
};

} // namespace coral::ui::linuxdetail

#endif // CORAL_UI_PLATFORM_LINUX_LINUXHANDLES_H
