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

#ifndef CORAL_UI_DRAGSOURCE_H
#define CORAL_UI_DRAGSOURCE_H

#include <coral/ui/DragDrop.h>
#include <coral/ui/Layer.h>

#include <functional>
#include <memory>
#include <utility>

namespace coral::ui {

/**
 * A pointer-triggered drag source around a child layer.
 *
 * The layer waits for a small movement threshold, obtains a payload from its provider and starts the
 * platform drag-out loop. It advertises the accessibility Drag pattern automatically. The child is
 * laid out to the source bounds and keeps its own painting/input semantics.
 */
class DragSource final : public Layer, public std::enable_shared_from_this<DragSource> {
 public:
  explicit DragSource(std::shared_ptr<Layer> content = {});
  ~DragSource() override;

  void setContent(std::shared_ptr<Layer> content);
  void setPayloadProvider(std::function<DragPayload()> provider);
  void setAllowedEffects(DragEffect allowed) noexcept { mAllowed = allowed; }
  void setOnFinished(std::function<void(DragEffect)> callback) {
    mOnFinished = std::move(callback);
  }

  [[nodiscard]] bool accessibleDragSource() const noexcept override { return true; }
  [[nodiscard]] bool accessibleDragging() const noexcept override { return mStarted; }
  Size measure(const Size& available) override;
  void layout() override;
  bool onPointerDown(const PointerEvent& event) override;
  bool onPointerMove(const PointerEvent& event) override;
  bool onPointerUp(const PointerEvent& event) override;

 private:
  void cancelTracking();

  std::shared_ptr<Layer> mContent;
  std::function<DragPayload()> mPayloadProvider;
  std::function<void(DragEffect)> mOnFinished;
  DragEffect mAllowed = DragEffect::Copy;
  Point mPress{};
  bool mTracking = false;
  bool mStarted = false;
};

} // namespace coral::ui

#endif // CORAL_UI_DRAGSOURCE_H
