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

#include <coral/ui/DragSource.h>

#include <coral/ui/Window.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace coral::ui {

namespace {
constexpr float kDragThreshold = 6.0f;
} // namespace

DragSource::DragSource(std::shared_ptr<Layer> content) {
  setContent(std::move(content));
}

DragSource::~DragSource() = default;

void DragSource::setContent(std::shared_ptr<Layer> content) {
  if (mContent != nullptr) removeChild(mContent);
  mContent = std::move(content);
  if (mContent != nullptr) addChild(mContent);
  setNeedsLayout();
}

void DragSource::setPayloadProvider(std::function<DragPayload()> provider) {
  mPayloadProvider = std::move(provider);
}

Size DragSource::measure(const Size& available) {
  if (mContent == nullptr) {
    setMeasuredSize({});
    return measuredSize();
  }
  const Size measured = mContent->measure(available);
  setMeasuredSize(measured);
  return measured;
}

void DragSource::layout() {
  if (mContent != nullptr) {
    mContent->setBounds(bounds());
    mContent->layout();
  }
  clearNeedsLayout();
}

void DragSource::cancelTracking() {
  if (mTracking && window() != nullptr) window()->releasePointerCapture();
  mTracking = false;
  mStarted = false;
}

bool DragSource::onPointerDown(const PointerEvent& event) {
  if (event.button != PointerButton::Primary || mContent == nullptr) return false;
  mPress = event.position;
  mTracking = true;
  mStarted = false;
  if (window() != nullptr) {
    window()->setPointerCapture(std::static_pointer_cast<Layer>(shared_from_this()), event.pointerId);
  }
  return true;
}

bool DragSource::onPointerMove(const PointerEvent& event) {
  if (!mTracking || mStarted || !mPayloadProvider) return false;
  const float dx = event.position.x - mPress.x;
  const float dy = event.position.y - mPress.y;
  if (dx * dx + dy * dy < kDragThreshold * kDragThreshold) return false;

  if (window() == nullptr) {
    cancelTracking();
    return false;
  }
  DragPayload payload = mPayloadProvider ? mPayloadProvider() : DragPayload{};
  if (payload.empty()) {
    cancelTracking();
    return false;
  }
  mStarted = true;
  window()->releasePointerCapture();
  mTracking = false;
  const DragEffect effect = window()->beginPlatformDrag(payload, mAllowed);
  if (mOnFinished) mOnFinished(effect);
  return true;
}

bool DragSource::onPointerUp(const PointerEvent& event) {
  (void)event;
  if (!mTracking) return false;
  cancelTracking();
  return true;
}

} // namespace coral::ui