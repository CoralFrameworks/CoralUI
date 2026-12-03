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

#include <ui/ColorDialog.h>

#include "LinuxHandles.h"

#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coral::ui {

namespace {

std::string colorText(const Color color) {
  char buffer[16]{};
  std::snprintf(buffer, sizeof(buffer), "#%02X%02X%02X",
    static_cast<int>(std::lround(std::clamp(color.red, 0.0f, 1.0f) * 255.0f)),
    static_cast<int>(std::lround(std::clamp(color.green, 0.0f, 1.0f) * 255.0f)),
    static_cast<int>(std::lround(std::clamp(color.blue, 0.0f, 1.0f) * 255.0f)));
  return buffer;
}

std::string trim(std::string value) {
  while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
  std::size_t start = 0;
  while (start < value.size() && std::isspace(static_cast<unsigned char>(value[start]))) ++start;
  if (start > 0) value.erase(0, start);
  return value;
}

bool runProcess(const std::vector<std::string>& arguments, std::string* output, int* status) {
  if (arguments.empty()) return false;
  int pipeDescriptor[2];
  if (::pipe(pipeDescriptor) != 0) return false;

  // Both ends are owned here; the child hands the write end to stdout and drops its copies, so
  // neither the error paths nor a failed exec can leak a descriptor.
  linuxdetail::UniqueFileDescriptor readEnd(pipeDescriptor[0]);
  linuxdetail::UniqueFileDescriptor writeEnd(pipeDescriptor[1]);

  const pid_t child = ::fork();
  if (child < 0) return false;
  if (child == 0) {
    ::dup2(writeEnd.get(), STDOUT_FILENO);
    const int nullDescriptor = ::open("/dev/null", O_WRONLY);
    if (nullDescriptor >= 0) {
      ::dup2(nullDescriptor, STDERR_FILENO);
      ::close(nullDescriptor);
    }
    writeEnd.reset();
    readEnd.reset();
    std::vector<char*> argv;
    argv.reserve(arguments.size() + 1);
    for (const std::string& argument: arguments) {
      argv.push_back(const_cast<char*>(argument.c_str()));
    }
    argv.push_back(nullptr);
    ::execvp(argv.front(), argv.data());
    ::_exit(127);
  }

  writeEnd.reset();
  std::string collected;
  char buffer[256];
  ssize_t count = 0;
  while ((count = ::read(readEnd.get(), buffer, sizeof(buffer))) > 0) {
    collected.append(buffer, static_cast<std::size_t>(count));
  }
  readEnd.reset();

  int waitStatus = 0;
  while (::waitpid(child, &waitStatus, 0) < 0 && errno == EINTR) {}
  if (status != nullptr) {
    *status = WIFEXITED(waitStatus) ? WEXITSTATUS(waitStatus) : -1;
  }
  if (output != nullptr) *output = collected;
  return WIFEXITED(waitStatus) && WEXITSTATUS(waitStatus) == 0;
}

bool parseHexColor(const std::string& text, Color* color) {
  std::string value = text;
  if (!value.empty() && value.front() == '#') value.erase(0, 1);
  if (value.size() != 6 && value.size() != 8) return false;
  for (const char character: value) {
    if (!std::isxdigit(static_cast<unsigned char>(character))) return false;
  }
  const auto component = [&value](const std::size_t offset) {
    return static_cast<float>(std::stoi(value.substr(offset, 2), nullptr, 16)) / 255.0f;
  };
  color->red = component(0);
  color->green = component(2);
  color->blue = component(4);
  if (value.size() == 8) color->alpha = component(6);
  return true;
}

bool parseRgbColor(const std::string& text, Color* color) {
  const std::size_t open = text.find('(');
  const std::size_t close = text.rfind(')');
  if (open == std::string::npos || close == std::string::npos || close <= open) return false;
  const std::string body = text.substr(open + 1, close - open - 1);
  std::vector<int> components;
  std::size_t start = 0;
  while (start <= body.size()) {
    const std::size_t end = body.find(',', start);
    const std::string part = trim(body.substr(start,
      end == std::string::npos ? std::string::npos : end - start));
    if (!part.empty()) components.push_back(std::atoi(part.c_str()));
    if (end == std::string::npos) break;
    start = end + 1;
  }
  if (components.size() != 3 && components.size() != 4) return false;
  const auto clamp = [](const int value) {
    return static_cast<float>(std::clamp(value, 0, 255)) / 255.0f;
  };
  color->red = clamp(components[0]);
  color->green = clamp(components[1]);
  color->blue = clamp(components[2]);
  if (components.size() == 4) color->alpha = clamp(components[3]);
  return true;
}

std::string unavailableError() {
  return "no color dialog is available (install zenity or kdialog)";
}

} // namespace

ColorDialogResult showColorDialog(const Color initial, const ColorDialogOptions& options) {
  ColorDialogResult result;
  result.color = initial;

  const std::string initialText = colorText(initial);
  std::string output;
  int status = -1;

  const bool zenity = runProcess({ "zenity", "--color-selection", "--show-palette",
      "--title", options.title.empty() ? "Choose color" : options.title,
      "--color=" + initialText }, &output, &status);
  if (!zenity) {
    output.clear();
    runProcess({ "kdialog", "--getcolor", "--title",
        options.title.empty() ? "Choose color" : options.title,
        "--default", initialText }, &output, &status);
  }

  Color parsed = initial;
  const std::string value = trim(output);
  if (!value.empty() && (parseHexColor(value, &parsed) || parseRgbColor(value, &parsed))) {
    if (options.preserveAlpha) parsed.alpha = initial.alpha;
    result.accepted = true;
    result.color = parsed;
  }
  return result;
}

bool pickScreenColor(Color& out, std::string* error) {
  (void)out;
  if (error != nullptr) *error = unavailableError();
  return false;
}

} // namespace coral::ui
