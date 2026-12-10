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

#ifndef CORAL_UI_TEXTRENDERCACHE_H
#define CORAL_UI_TEXTRENDERCACHE_H

#include "TextPainter.h"

#include <coral/graphics/Font.h>
#include <coral/graphics/Paint.h>

#include <cstddef>
#include <list>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>

namespace coral::ui {

/**
 * Per-window cache for text drawn through `RenderContext::drawText`.
 *
 * Custom layers do not have a natural member to hold a `TextPainter`, and allocating a new shaper per
 * frame would defeat the point. The window owns one cache; a painter is keyed by the logical font and
 * the line text, so repeated frames reuse the shaped blob while different strings/fonts get their own
 * entry.
 *
 * The cache is **bounded and least-recently-used**. An earlier unbounded map was a real leak in
 * controls that draw a value: a slider, a progress percentage, a timecode or an IME candidate list
 * produces a new string per interaction, and every distinct string kept a painter (and its shaped blob)
 * for the life of the window. A player that repaints "01:23.456" at 60 fps grew without bound. The cap
 * is per window; the visible labels of one screen are far below it.
 */
class TextRenderCache {
 public:
  static constexpr std::size_t kMaxEntries = 512;

  void draw(RenderContext& context, const std::string& text, float x, float baseline,
      const graphics::Font& font, const graphics::Paint& paint) {
    auto& byText = mEntries[&font];
    const auto found = byText.find(text);
    if (found != byText.end()) {
      mOrder.splice(mOrder.end(), mOrder, found->second.order);
      found->second.painter->draw(context, text, x, baseline, font, paint);
      return;
    }

    while (mCount >= kMaxEntries) evictOldest();

    mOrder.push_back(Key{ &font, text });
    Entry entry;
    entry.painter = std::make_unique<TextPainter>();
    entry.order = std::prev(mOrder.end());
    auto inserted = byText.emplace(text, std::move(entry));
    ++mCount;
    inserted.first->second.painter->draw(context, text, x, baseline, font, paint);
  }

  /** @return the number of cached painters, for a diagnostics overlay or a test. */
  [[nodiscard]] std::size_t size() const noexcept { return mCount; }

 private:
  struct Key {
    const graphics::Font* font = nullptr;
    std::string text;
  };

  struct Entry {
    std::unique_ptr<TextPainter> painter;
    std::list<Key>::iterator order;
  };

  void evictOldest() {
    if (mOrder.empty()) return;
    const Key victim = std::move(mOrder.front());
    mOrder.pop_front();
    const auto font = mEntries.find(victim.font);
    if (font != mEntries.end()) {
      font->second.erase(victim.text);
      if (font->second.empty()) mEntries.erase(font);
    }
    if (mCount > 0) --mCount;
  }

  std::unordered_map<const graphics::Font*,
    std::unordered_map<std::string, Entry>> mEntries;
  std::list<Key> mOrder;
  std::size_t mCount = 0;
};

} // namespace coral::ui

#endif // CORAL_UI_TEXTRENDERCACHE_H
