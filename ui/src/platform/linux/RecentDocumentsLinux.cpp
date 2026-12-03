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

#include <cstdio>
#include <cstdlib>
#include <ctime>

#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>

namespace coral::ui::detail {

namespace {

constexpr const char* kRecentFile = "recently-used.xbel";
constexpr const char* kBookmarkNamespace =
  "http://www.freedesktop.org/standards/desktop-bookmarks";
constexpr const char* kMimeNamespace = "http://www.freedesktop.org/standards/shared-mime-info";

std::string dataHome() {
  if (const char* value = std::getenv("XDG_DATA_HOME"); value != nullptr && *value != '\0') {
    return value;
  }
  if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
    return std::string(home) + "/.local/share";
  }
  return {};
}

std::filesystem::path recentFilePath() {
  const std::string base = dataHome();
  if (base.empty()) return {};
  return std::filesystem::path(base) / kRecentFile;
}

std::string xmlEscape(const std::string& value) {
  std::string escaped;
  escaped.reserve(value.size());
  for (const char character: value) {
    switch (character) {
      case '&': escaped += "&amp;"; break;
      case '<': escaped += "&lt;"; break;
      case '>': escaped += "&gt;"; break;
      case '"': escaped += "&quot;"; break;
      case '\'': escaped += "&apos;"; break;
      default: escaped += character; break;
    }
  }
  return escaped;
}

std::string uriEncode(const std::string& path) {
  std::string encoded;
  encoded.reserve(path.size() + 8);
  static constexpr char kHex[] = "0123456789ABCDEF";
  for (const unsigned char character: path) {
    if ((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
        (character >= '0' && character <= '9') || character == '/' || character == '-' ||
        character == '_' || character == '.' || character == '~') {
      encoded += static_cast<char>(character);
    } else {
      encoded += '%';
      encoded += kHex[character >> 4];
      encoded += kHex[character & 0x0F];
    }
  }
  return encoded;
}

std::string fileUri(const std::filesystem::path& path) {
  return "file://" + uriEncode(path.generic_string());
}

std::string iso8601Now() {
  const auto now = std::chrono::system_clock::now();
  const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
  std::tm utc{};
  gmtime_r(&seconds, &utc);
  char buffer[32]{};
  std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return buffer;
}

std::string applicationName() {
  std::error_code error;
  const std::filesystem::path executable = std::filesystem::read_symlink("/proc/self/exe", error);
  if (error || executable.empty()) return "CoralUI";
  const std::string name = executable.filename().string();
  return name.empty() ? "CoralUI" : name;
}

std::string applicationExec() {
  std::error_code error;
  const std::filesystem::path executable = std::filesystem::read_symlink("/proc/self/exe", error);
  if (error || executable.empty()) return {};
  return executable.string();
}

std::string emptyDocument() {
  return std::string("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<xbel version=\"1.0\" xmlns:bookmark=\"") + kBookmarkNamespace +
    "\" xmlns:mime=\"" + kMimeNamespace + "\">\n</xbel>\n";
}

std::string removeBookmark(std::string document, const std::string& href) {
  const std::string needle = "href=\"" + href + "\"";
  size_t position = document.find(needle);
  while (position != std::string::npos) {
    const size_t start = document.rfind("<bookmark", position);
    const size_t end = document.find("</bookmark>", position);
    if (start == std::string::npos || end == std::string::npos) break;
    size_t eraseStart = start;
    while (eraseStart > 0 && (document[eraseStart - 1] == ' ' || document[eraseStart - 1] == '\t')) {
      --eraseStart;
    }
    size_t eraseEnd = end + std::strlen("</bookmark>");
    while (eraseEnd < document.size() && (document[eraseEnd] == '\n' || document[eraseEnd] == '\r')) {
      ++eraseEnd;
    }
    document.erase(eraseStart, eraseEnd - eraseStart);
    position = document.find(needle);
  }
  return document;
}

std::string bookmarkXml(const std::string& href, const std::string& timestamp) {
  const std::string name = applicationName();
  const std::string exec = applicationExec();
  std::ostringstream bookmark;
  bookmark << "  <bookmark href=\"" << xmlEscape(href) << "\" added=\"" << timestamp
           << "\" modified=\"" << timestamp << "\" visited=\"" << timestamp << "\">\n"
           << "    <info>\n"
           << "      <metadata owner=\"http://freedesktop.org\">\n"
           << "        <mime:mime-type type=\"application/octet-stream\"/>\n"
           << "        <bookmark:applications>\n"
           << "          <bookmark:application name=\"" << xmlEscape(name) << "\""
           << " exec=\"" << xmlEscape(exec) << " %u\"/>\n"
           << "        </bookmark:applications>\n"
           << "      </metadata>\n"
           << "    </info>\n"
           << "  </bookmark>\n";
  return bookmark.str();
}

std::string readDocument(const std::filesystem::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) return {};
  std::ostringstream contents;
  contents << input.rdbuf();
  return contents.str();
}

bool writeDocument(const std::filesystem::path& path, const std::string& document) {
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  if (error) return false;

  const std::filesystem::path temporary = path.string() + ".coral-" + std::to_string(getpid());
  {
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!output) return false;
    output << document;
    output.flush();
    if (!output) {
      std::filesystem::remove(temporary, error);
      return false;
    }
  }
  std::filesystem::rename(temporary, path, error);
  if (error) {
    std::filesystem::remove(temporary, error);
    return false;
  }
  return true;
}

class FileLock {
 public:
  explicit FileLock(const std::filesystem::path& path) {
    if (path.empty()) return;
    const std::string lockPath = path.string() + ".lock";
    mDescriptor = ::open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (mDescriptor >= 0) {
      while (::flock(mDescriptor, LOCK_EX) != 0) {
        if (errno != EINTR) {
          ::close(mDescriptor);
          mDescriptor = -1;
          break;
        }
      }
    }
  }

  ~FileLock() {
    if (mDescriptor >= 0) {
      ::flock(mDescriptor, LOCK_UN);
      ::close(mDescriptor);
    }
  }

  FileLock(const FileLock&) = delete;
  FileLock& operator=(const FileLock&) = delete;

 private:
  int mDescriptor = -1;
};

} // namespace

void addRecentDocument(const std::string_view path) {
  if (path.empty()) return;
  const std::filesystem::path recent = recentFilePath();
  if (recent.empty()) return;

  std::error_code error;
  std::filesystem::path absolute = std::filesystem::path(std::string(path));
  if (absolute.is_relative()) absolute = std::filesystem::absolute(absolute, error);
  if (error) return;
  absolute = absolute.lexically_normal();

  const std::string href = fileUri(absolute);
  const std::string timestamp = iso8601Now();

  FileLock lock(recent);
  std::string document = readDocument(recent);
  if (document.empty() || document.find("<xbel") == std::string::npos) {
    document = emptyDocument();
  }
  document = removeBookmark(std::move(document), href);

  const std::string bookmark = bookmarkXml(href, timestamp);
  const size_t close = document.rfind("</xbel>");
  if (close == std::string::npos) {
    document = emptyDocument();
    const size_t newClose = document.rfind("</xbel>");
    document.insert(newClose, bookmark);
  } else {
    document.insert(close, bookmark);
  }
  (void)writeDocument(recent, document);
}

void clearRecentDocuments() {
  const std::filesystem::path recent = recentFilePath();
  if (recent.empty()) return;
  FileLock lock(recent);
  std::error_code error;
  std::filesystem::remove(recent, error);
  std::filesystem::remove(recent.string() + ".lock", error);
}

} // namespace coral::ui::detail
