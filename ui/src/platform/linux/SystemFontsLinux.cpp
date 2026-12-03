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

#include <coral/ui/SystemFonts.h>

#include <coral/graphics/Font.h>
#include <coral/graphics/Typeface.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace coral::ui {

namespace {

std::string lowerAscii(std::string value) {
  for (char& character: value) {
    if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
  }
  return value;
}

/**
 * Ranks a discovered file for use as the shell UI face.
 *
 * The generic discovery order deliberately puts the emoji and CJK faces first because those are the
 * ones a fallback chain needs to reach. Starting a window's primary font with a colour-emoji face
 * would be wrong, so the UI face has its own preference list and falls back to the first usable
 * text face.
 */
int uiFontScore(const std::string& path) {
  const std::string name = lowerAscii(path);
  int score = 100;
  if (name.find("dejavusans") != std::string::npos ||
      name.find("liberationsans") != std::string::npos ||
      name.find("cantarell") != std::string::npos ||
      name.find("ubuntu") != std::string::npos ||
      name.find("inter") != std::string::npos ||
      name.find("notosans-regular") != std::string::npos) {
    score = 0;
  } else if (name.find("notosans") != std::string::npos) {
    score = 10;
  } else if (name.find("arial") != std::string::npos ||
      name.find("helvetica") != std::string::npos ||
      name.find("freesans") != std::string::npos) {
    score = 20;
  }
  if (name.find("emoji") != std::string::npos) score += 1000;
  if (name.find("mono") != std::string::npos) score += 100;
  if (name.find("cjk") != std::string::npos || name.find("notosanssc") != std::string::npos ||
      name.find("notosanstc") != std::string::npos) {
    score += 50;
  }
  return score;
}

std::string preferredUIFontPath(const std::vector<std::string>& files) {
  std::string best;
  int bestScore = 0;
  for (const std::string& file: files) {
    const int score = uiFontScore(file);
    if (best.empty() || score < bestScore) {
      best = file;
      bestScore = score;
    }
  }
  return best;
}

struct FontCache {
  std::mutex mutex;
  std::map<uint32_t, std::weak_ptr<const graphics::Font>> entries;
};

FontCache& fontCache() {
  static FontCache cache;
  return cache;
}

uint32_t sizeKey(const float size) {
  uint32_t bits = 0;
  std::memcpy(&bits, &size, sizeof(bits));
  return bits;
}

} // namespace

std::shared_ptr<const graphics::Font> systemUIFont(const float pointSize) {
  if (!(pointSize > 0.0f)) return {};

  FontCache& cache = fontCache();
  const uint32_t key = sizeKey(pointSize);
  {
    std::lock_guard lock(cache.mutex);
    const auto found = cache.entries.find(key);
    if (found != cache.entries.end()) {
      if (const auto existing = found->second.lock()) return existing;
      cache.entries.erase(found);
    }
  }

  const std::string path = preferredUIFontPath(systemFontFiles());
  if (path.empty()) return {};

  const auto typeface = graphics::Typeface::fromFile(path);
  if (typeface == nullptr) return {};
  const std::shared_ptr<const graphics::Font> font = graphics::Font::create(typeface, pointSize);
  if (font == nullptr) return {};

  std::lock_guard lock(cache.mutex);
  cache.entries[key] = font;
  return font;
}

} // namespace coral::ui
