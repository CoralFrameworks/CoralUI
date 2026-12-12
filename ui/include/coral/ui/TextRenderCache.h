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

#include <coral/graphics/Font.h>
#include <coral/graphics/Paint.h>

#include <cstddef>
#include <memory>
#include <string>

namespace coral::ui {

class RenderContext;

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
 *
 * ## Why this is public
 *
 * `RenderContext` accepts a cache and degrades to re-shaping every call without one, which is correct
 * but costs a full text layout per label per frame -- on a control-dense page that is tens of
 * milliseconds. A host that builds its own `RenderContext` (CoralCut's window is one) therefore needs
 * to construct this object; it is the difference between a live resize that keeps up and one that does
 * not. The shaping itself stays private: this header is the cache, not the painter.
 */
class TextRenderCache final {
 public:
  static constexpr std::size_t kMaxEntries = 512;

  TextRenderCache();
  ~TextRenderCache();

  TextRenderCache(const TextRenderCache&) = delete;
  TextRenderCache& operator=(const TextRenderCache&) = delete;

  /**
   * Draws @p text through the cache.
   *
   * The same call `RenderContext::drawText` makes: shapes once per (font, text) and replays the
   * wrapped painter afterwards.
   */
  void draw(RenderContext& context, const std::string& text, float x, float baseline,
      const graphics::Font& font, const graphics::Paint& paint);

  /** @return the number of cached painters, for a diagnostics overlay or a test. */
  [[nodiscard]] std::size_t size() const noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> mImpl;
};

} // namespace coral::ui

#endif // CORAL_UI_TEXTRENDERCACHE_H