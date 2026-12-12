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

#include <coral/ui/TextRenderCache.h>

#include "TextPainter.h"

#include <list>
#include <unordered_map>
#include <utility>

namespace coral::ui {

struct TextRenderCache::Impl {
  struct Key {
    const graphics::Font* font = nullptr;
    std::string text;
  };

  struct Entry {
    std::unique_ptr<TextPainter> painter;
    std::list<Key>::iterator order;
  };

  void draw(RenderContext& context, const std::string& text, float x, float baseline,
      const graphics::Font& font, const graphics::Paint& paint) {
    auto& byText = mEntries[&font];
    const auto found = byText.find(text);
    if (found != byText.end()) {
      mOrder.splice(mOrder.end(), mOrder, found->second.order);
      found->second.painter->draw(context, text, x, baseline, font, paint);
      return;
    }

    while (mCount >= TextRenderCache::kMaxEntries) evictOldest();

    mOrder.push_back(Key{ &font, text });
    Entry entry;
    entry.painter = std::make_unique<TextPainter>();
    entry.order = std::prev(mOrder.end());
    auto inserted = byText.emplace(text, std::move(entry));
    ++mCount;
    inserted.first->second.painter->draw(context, text, x, baseline, font, paint);
  }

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

  std::unordered_map<const graphics::Font*, std::unordered_map<std::string, Entry>> mEntries;
  std::list<Key> mOrder;
  std::size_t mCount = 0;
};

TextRenderCache::TextRenderCache() : mImpl(std::make_unique<Impl>()) {}

TextRenderCache::~TextRenderCache() = default;

void TextRenderCache::draw(RenderContext& context, const std::string& text, const float x,
    const float baseline, const graphics::Font& font, const graphics::Paint& paint) {
  mImpl->draw(context, text, x, baseline, font, paint);
}

std::size_t TextRenderCache::size() const noexcept {
  return mImpl != nullptr ? mImpl->mCount : 0;
}

} // namespace coral::ui