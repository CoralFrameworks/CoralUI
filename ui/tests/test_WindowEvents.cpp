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

#include <coral/ui/ColorLayer.h>
#include <coral/ui/Window.h>

#include <gtest/gtest.h>

#include <chrono>
#include <memory>
#include <thread>
#include <vector>

namespace {

using coral::observer::Observation;
using coral::ui::Rect;
using coral::ui::Window;

/** A raster window, so the suite needs no display and no GPU device. */
std::unique_ptr<Window> makeWindow(const int width = 200, const int height = 150) {
  Window::Options options;
  options.headless = true;
  options.rendererBackend = coral::ui::RendererBackend::Raster;
  options.width = width;
  options.height = height;
  return Window::create(options);
}

/** Records every event, so a case can assert on kinds, order and payload. */
struct EventLog {
  std::vector<Window::Event> events;

  Observation observe(Window& window) {
    return window.observeEvents([this](const Window::Event& event) { events.push_back(event); });
  }

  [[nodiscard]] std::vector<Window::Event::Kind> kinds() const {
    std::vector<Window::Event::Kind> result;
    result.reserve(events.size());
    for (const Window::Event& event: events) result.push_back(event.kind);
    return result;
  }

  [[nodiscard]] size_t count(const Window::Event::Kind kind) const {
    size_t result = 0;
    for (const Window::Event& event: events) {
      if (event.kind == kind) ++result;
    }
    return result;
  }

  [[nodiscard]] const Window::Event* first(const Window::Event::Kind kind) const {
    for (const Window::Event& event: events) {
      if (event.kind == kind) return &event;
    }
    return nullptr;
  }
};

TEST(UiWindowEvents, AResizeIsReportedOncePerSize) {
  const auto window = makeWindow();
  ASSERT_NE(window, nullptr);
  EventLog log;
  const Observation observation = log.observe(*window);

  ASSERT_TRUE(window->resize(320, 240));
  ASSERT_EQ(log.count(Window::Event::Kind::Resized), 1U);
  const Window::Event* resized = log.first(Window::Event::Kind::Resized);
  ASSERT_NE(resized, nullptr);
  EXPECT_EQ(resized->width, 320);
  EXPECT_EQ(resized->height, 240);
  EXPECT_FLOAT_EQ(resized->uiScale, window->uiScale());
  EXPECT_FLOAT_EQ(resized->dpiScale, window->dpiScale());

  // The same request is not a transition.
  ASSERT_TRUE(window->resize(320, 240));
  EXPECT_EQ(log.count(Window::Event::Kind::Resized), 1U);
}

TEST(UiWindowEvents, StateChangesReachEveryObserver) {
  const auto window = makeWindow();
  ASSERT_NE(window, nullptr);
  EventLog first;
  EventLog second;
  const Observation firstObservation = first.observe(*window);
  const Observation secondObservation = second.observe(*window);
  std::vector<Window::State> legacy;
  window->setStateChangedHandler([&legacy](const Window::State state) { legacy.push_back(state); });

  window->maximize();
  window->restore();
  window->setFullscreen(true);
  window->setFullscreen(false);

  ASSERT_EQ(first.count(Window::Event::Kind::StateChanged), 4U);
  EXPECT_EQ(second.kinds(), first.kinds());
  const std::vector<Window::Event::Kind> kinds = first.kinds();
  const std::vector<Window::State> expected{ Window::State::Maximized, Window::State::Normal,
    Window::State::Fullscreen, Window::State::Normal };
  ASSERT_EQ(kinds.size(), expected.size());
  for (size_t index = 0; index < expected.size(); ++index) {
    EXPECT_EQ(kinds[index], Window::Event::Kind::StateChanged);
    EXPECT_EQ(first.events[index].state, expected[index]);
  }
  EXPECT_EQ(legacy, expected) << "the single-slot handler still sees the same transitions";
}

TEST(UiWindowEvents, AResetObservationStopsDelivery) {
  const auto window = makeWindow();
  ASSERT_NE(window, nullptr);
  EventLog log;
  Observation observation = log.observe(*window);
  ASSERT_TRUE(window->resize(220, 160));
  EXPECT_EQ(log.count(Window::Event::Kind::Resized), 1U);

  observation.reset();
  ASSERT_TRUE(window->resize(240, 180));
  EXPECT_EQ(log.count(Window::Event::Kind::Resized), 1U) << "a dropped observation must not fire";
}

TEST(UiWindowEvents, AnObserverMayUnsubscribeFromItsOwnCallback) {
  const auto window = makeWindow();
  ASSERT_NE(window, nullptr);
  int calls = 0;
  std::shared_ptr<Observation> subscription;
  subscription = std::make_shared<Observation>(window->observeEvents(
    [&calls, &subscription](const Window::Event& event) {
      if (event.kind != Window::Event::Kind::Resized) return;
      ++calls;
      subscription->reset();
    }));

  ASSERT_TRUE(window->resize(210, 160));
  ASSERT_TRUE(window->resize(220, 170));
  EXPECT_EQ(calls, 1);
}

TEST(UiWindowEvents, AnEventCarriesTheGeometryAndItsValidity) {
  const auto window = makeWindow();
  ASSERT_NE(window, nullptr);
  EventLog log;
  const Observation observation = log.observe(*window);
  ASSERT_TRUE(window->resize(300, 200));
  const Window::Event* resized = log.first(Window::Event::Kind::Resized);
  ASSERT_NE(resized, nullptr);
  EXPECT_EQ(resized->width, window->width());
  EXPECT_EQ(resized->height, window->height());

  // A headless window has no screen: its origin is a synthetic one, and the event says so.
  EXPECT_EQ(window->screenPosition(), Window::ScreenPosition::Unknown);
  EXPECT_EQ(resized->screenPosition, Window::ScreenPosition::Unknown);
  EXPECT_EQ(window->bounds().getWidth(), static_cast<float>(window->width()));
  EXPECT_EQ(window->bounds().getHeight(), static_cast<float>(window->height()));
}

TEST(UiWindowEvents, RestoreGeometryReportsOneResize) {
  const auto window = makeWindow(1280, 720);
  ASSERT_NE(window, nullptr);
  EventLog log;
  const Observation observation = log.observe(*window);
  window->restoreGeometry(Rect::MakeLTRB(10.0f, 20.0f, 330.0f, 260.0f));

  ASSERT_EQ(log.count(Window::Event::Kind::Resized), 1U);
  EXPECT_EQ(window->width(), 320);
  EXPECT_EQ(window->height(), 240);
  // Moving is the platform's job; the headless surface has no position to report.
  EXPECT_EQ(log.count(Window::Event::Kind::Moved), 0U);
}

TEST(UiWindowEvents, TheEventStreamIsDirectlyObservable) {
  const auto window = makeWindow();
  ASSERT_NE(window, nullptr);
  int resized = 0;
  const Observation observation = window->events().observe([&resized](const Window::Event& event) {
    if (event.kind == Window::Event::Kind::Resized) ++resized;
  });
  ASSERT_TRUE(window->resize(260, 190));
  EXPECT_EQ(resized, 1);
}

TEST(UiWindowEvents, AHeadlessWindowReportsNoNativeKinds) {
  const auto window = makeWindow();
  ASSERT_NE(window, nullptr);
  EventLog log;
  const Observation observation = log.observe(*window);
  window->maximize();
  window->restore();
  ASSERT_TRUE(window->resize(280, 170));

  const std::vector<Window::Event::Kind> kinds = log.kinds();
  for (const Window::Event::Kind kind: kinds) {
    EXPECT_TRUE(kind == Window::Event::Kind::Resized || kind == Window::Event::Kind::StateChanged)
      << "a headless window has no native chrome, focus, move or drag to report";
  }
}

TEST(UiWindowEvents, ANativeWindowReportsItsScreenPosition) {
  Window::Options options;
  options.width = 240;
  options.height = 180;
  const auto window = Window::create(options);
  if (window == nullptr) GTEST_SKIP() << "no native window in this session";
  if (window->screenPosition() == Window::ScreenPosition::Unknown) {
    GTEST_SKIP() << "the platform has no global window position";
  }

  const Rect before = window->bounds();
  EventLog log;
  const Observation observation = log.observe(*window);
  window->setPosition(80, 60);
  // The backend reports the move from its own event loop (WM_MOVE, ConfigureNotify, AppKit
  // windowDidMove), so pump until it arrives instead of assuming it is synchronous.
  for (int attempt = 0; attempt < 200 && log.count(Window::Event::Kind::Moved) == 0; ++attempt) {
    window->pump();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }

  const Rect after = window->bounds();
  if (after.getLeft() == before.getLeft() && after.getTop() == before.getTop()) {
    GTEST_SKIP() << "the window manager ignored the requested position";
  }
  const Window::Event* moved = log.first(Window::Event::Kind::Moved);
  ASSERT_NE(moved, nullptr) << "a native window moved without reporting a Moved event";
  EXPECT_EQ(moved->screenPosition, Window::ScreenPosition::Known);
  EXPECT_EQ(moved->bounds, after);
}

TEST(UiWindowEvents, ADerivedMoveResizeBracketOnX11) {
  Window::Options options;
  options.width = 240;
  options.height = 180;
  const auto window = Window::create(options);
  if (window == nullptr) GTEST_SKIP() << "no native window in this session";
  if (window->nativePlatform() != Window::NativePlatform::X11) {
    GTEST_SKIP() << "the derived bracket is X11-specific; Wayland has its own configure heuristic";
  }

  EventLog log;
  const Observation observation = log.observe(*window);
  ASSERT_TRUE(window->resize(260, 190));
  std::this_thread::sleep_for(std::chrono::milliseconds(5));
  ASSERT_TRUE(window->resize(280, 200));

  // Render while pumping: an X11 platform clears its resize-pending flag from the frame path, and
  // the bracket only settles after that flag and the quiet period are both gone.
  for (int attempt = 0; attempt < 600 && log.count(Window::Event::Kind::MoveResizeEnded) == 0;
       ++attempt) {
    (void) window->tick(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }

  // Whether a burst arrives at all is the window manager's decision (a compositor may coalesce or
  // delay the configure). When one does, the bracket must be balanced and reported exactly once.
  if (log.count(Window::Event::Kind::MoveResizeBegan) == 0) {
    GTEST_SKIP() << "the window manager did not deliver a configure burst";
  }
  EXPECT_EQ(log.count(Window::Event::Kind::MoveResizeBegan), 1U);
  EXPECT_EQ(log.count(Window::Event::Kind::MoveResizeEnded), 1U);
}

} // namespace
