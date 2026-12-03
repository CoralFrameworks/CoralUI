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
 * Compares a rendered frame against a committed baseline image.
 *
 * A demo page is text-heavy, and glyph rasterisation legitimately differs by a pixel or two between
 * drivers, so a byte-for-byte hash would fail on every machine that is not the one that produced the
 * baseline. The comparison therefore allows a per-channel tolerance and a small mismatch budget: a
 * structural regression (layout shift, missing control, wrong colour) is far larger than either,
 * while anti-aliasing noise stays inside them.
 *
 *   ui_snapshot_check --actual PAGE.png --expected golden/PAGE.png \
 *       [--tolerance 16] [--max-mismatch-ratio 0.02] [--update]
 *
 * `--update` writes the actual frame over the baseline; use it after an intentional visual change
 * and review the new image before committing it.
 */

#include <coral/graphics/Bitmap.h>
#include <coral/graphics/Image.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

void printUsage() {
  std::printf(
    "usage: ui_snapshot_check --actual FILE --expected FILE [--tolerance N] "
    "[--max-mismatch-ratio R] [--update]\n"
    "\n"
    "  --actual              frame rendered by the current build\n"
    "  --expected            committed baseline to compare against\n"
    "  --tolerance           per-channel difference that still counts as equal (default 12)\n"
    "  --max-mismatch-ratio  fraction of pixels allowed to differ (default 0.005)\n"
    "  --update              overwrite the baseline with the actual frame\n");
}

std::vector<uint8_t> readFile(const std::string& path) {
  std::ifstream file(path, std::ios::binary);
  if (!file.good()) return {};
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(file),
    std::istreambuf_iterator<char>());
}

bool writeFile(const std::string& path, const std::vector<uint8_t>& bytes) {
  const std::filesystem::path target(path);
  if (target.has_parent_path()) {
    std::error_code error;
    std::filesystem::create_directories(target.parent_path(), error);
  }
  std::ofstream file(path, std::ios::binary);
  if (!file.good()) return false;
  file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  return file.good();
}

graphics::Image decode(const std::vector<uint8_t>& bytes, std::string* error) {
  graphics::Data data = graphics::Data::makeCopy(bytes.data(), bytes.size());
  return graphics::Image::decode(std::move(data), error);
}

int fail(const std::string& message) {
  std::fprintf(stderr, "snapshot_check: %s\n", message.c_str());
  return 1;
}

} // namespace

int main(int argc, char** argv) {
  std::string actualPath;
  std::string expectedPath;
  int tolerance = 12;
  double maxMismatchRatio = 0.005;
  bool update = false;

  for (int index = 1; index < argc; ++index) {
    const std::string argument = argv[index];
    const auto next = [&]() -> std::string {
      return index + 1 < argc ? std::string(argv[++index]) : std::string();
    };
    if (argument == "--actual") {
      actualPath = next();
    } else if (argument == "--expected") {
      expectedPath = next();
    } else if (argument == "--tolerance") {
      tolerance = std::max(0, std::atoi(next().c_str()));
    } else if (argument == "--max-mismatch-ratio") {
      maxMismatchRatio = std::max(0.0, std::atof(next().c_str()));
    } else if (argument == "--update") {
      update = true;
    } else if (argument == "--help") {
      printUsage();
      return 0;
    } else {
      return fail("unknown argument: " + argument);
    }
  }
  if (actualPath.empty() || expectedPath.empty()) {
    printUsage();
    return 2;
  }

  const std::vector<uint8_t> actualBytes = readFile(actualPath);
  if (actualBytes.empty()) return fail("cannot read " + actualPath);

  if (update) {
    if (!writeFile(expectedPath, actualBytes)) return fail("cannot write " + expectedPath);
    std::printf("snapshot_check: wrote %s\n", expectedPath.c_str());
    return 0;
  }

  std::string error;
  const graphics::Image actual = decode(actualBytes, &error);
  if (actual.isEmpty()) return fail("cannot decode " + actualPath + ": " + error);

  const std::vector<uint8_t> expectedBytes = readFile(expectedPath);
  if (expectedBytes.empty()) {
    return fail("baseline is missing: " + expectedPath +
                " (run with --update after reviewing a render)");
  }
  const graphics::Image expected = decode(expectedBytes, &error);
  if (expected.isEmpty()) return fail("cannot decode " + expectedPath + ": " + error);
  if (expected.width() != actual.width() || expected.height() != actual.height()) {
    return fail("frame is " + std::to_string(actual.width()) + "x" +
                std::to_string(actual.height()) + " but " + expectedPath + " is " +
                std::to_string(expected.width()) + "x" + std::to_string(expected.height()));
  }

  const graphics::Pixmap actualPixels = actual.makePixmap();
  const graphics::Pixmap expectedPixels = expected.makePixmap();
  const int width = actual.width();
  const int height = actual.height();

  int mismatches = 0;
  int firstX = -1;
  int firstY = -1;
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const uint32_t a = actualPixels.getPixelARGB32(x, y);
      const uint32_t e = expectedPixels.getPixelARGB32(x, y);
      bool differs = false;
      for (int shift = 0; shift < 32 && !differs; shift += 8) {
        const int channel = std::abs(static_cast<int>((a >> shift) & 0xFFu) -
                                     static_cast<int>((e >> shift) & 0xFFu));
        differs = channel > tolerance;
      }
      if (!differs) continue;
      ++mismatches;
      if (firstX < 0) {
        firstX = x;
        firstY = y;
      }
    }
  }

  const double total = static_cast<double>(width) * static_cast<double>(height);
  const double ratio = total > 0.0 ? static_cast<double>(mismatches) / total : 0.0;
  if (ratio <= maxMismatchRatio) {
    std::printf("snapshot_check: %s matches %s (%d/%d pixels differ, %.3f%%)\n", actualPath.c_str(),
      expectedPath.c_str(), mismatches, width * height, ratio * 100.0);
    return 0;
  }

  std::fprintf(stderr,
    "snapshot_check: %s differs from %s\n"
    "  %d of %d pixels (%.3f%%) exceed the per-channel tolerance of %d; first at (%d, %d)\n"
    "  If the change is intentional, regenerate the baseline with:\n"
    "    ui_snapshot_check --actual %s --expected %s --update\n",
    actualPath.c_str(), expectedPath.c_str(), mismatches, width * height, ratio * 100.0, tolerance,
    firstX, firstY, actualPath.c_str(), expectedPath.c_str());
  return 1;
}
