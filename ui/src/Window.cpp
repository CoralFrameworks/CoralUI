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

#include <coral/ui/Window.h>
#include <coral/ui/WindowBackend.h>

#include <coral/gpu/JobSystem.h>
#include <coral/ui/CandidateListView.h>
#include <coral/ui/Popup.h>
#include <coral/backend/Device.h>

#include <coral/ui/Accessibility.h>
#include <coral/ui/FramePlan.h>
#include <coral/ui/Motion.h>

#include "WindowPlatform.h"
#include "platform/PlatformFactory.h"
#include <coral/ui/TextRenderCache.h>

#include <coral/ui/Command.h>
#include <coral/ui/TextInput.h>
#include <coral/ui/RenderContext.h>
#include <coral/ui/RendererDevice.h>
#include <coral/ui/CanvasBackend.h>
#include <coral/ui/host/FramePacket.h>
#include <coral/ui/host/ThreadedRenderHost.h>
#include <coral/ui/host/ThreadAffinity.h>

#include <coral/graphics/Canvas.h>
#include <coral/gpu/FrameClock.h>
#include <coral/gpu/Recorder.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <atomic>
#include <chrono>
#include <cmath>
#include <thread>
#include <iterator>
#include <mutex>
#include <utility>
#include <vector>

namespace coral::ui {

#if defined(__APPLE__)
// The application loop calls renderFrame() on the main thread without an autorelease pool of its
// own. AppKit only drains the outer pool when the run loop spins, so the autoreleased
// CAMetalDrawable from nextDrawable stayed reachable while playback rendered continuously; the layer
// then allocated a fresh drawable instead of recycling one (2 h soak: 1.9 GiB of IOAccelerator).
extern "C" void* objc_autoreleasePoolPush(void);
extern "C" void objc_autoreleasePoolPop(void* pool);
#endif

namespace {

Color colorFromArgb(const uint32_t argb) {
  return Color::MakeRGBA8(static_cast<uint8_t>((argb >> 16) & 0xFF),
    static_cast<uint8_t>((argb >> 8) & 0xFF), static_cast<uint8_t>(argb & 0xFF),
    static_cast<uint8_t>((argb >> 24) & 0xFF));
}

Theme themeWithAccent(const Theme& base, const Color accent) {
  Theme next = base;
  next.accent = accent;
  next.controls.accent = accent;
  next.controls.borderFocused = accent;
  return next;
}

/** Logical pixels the pointer must travel before a press becomes a platform drag-out. */
constexpr float kDragOutThreshold = 4.0f;

Layer* topmostPopup(Layer* layer) {
  if (layer == nullptr || !layer->visible()) return nullptr;
  const auto& children = layer->children();
  for (auto child = children.rbegin(); child != children.rend(); ++child) {
    if (Layer* popup = topmostPopup(child->get()); popup != nullptr) return popup;
  }
  return layer->isPopup() ? layer : nullptr;
}

} // namespace anonymous

struct WindowImpl;

namespace {

/**
 * The chrome hit test shared by `Window::hitTest()` and the platform boundary.
 *
 * The layer tree answers first: a press on anything that handles input belongs to the application,
 * even inside the caption band (an editor's header with a menu, a search field and an export button is
 * the normal case). Only a press on a passive layer -- the bar's background, its title text, an icon
 * -- falls through to the geometric caption/border test, which is what keeps dragging, snapping and
 * edge resizing behaving like a native frame.
 *
 * `logical` is already divided by `uiScale`. A fullscreen window has no chrome, so everything inside
 * it belongs to the application.
 */
WindowHit resolveChromeHit(const WindowImpl& impl, Point logical);

} // namespace

struct WindowImpl final : detail::WindowHost {
  ~WindowImpl() override {
    if (sheet != nullptr && sheet->mImpl != nullptr) {
      sheet->mImpl->sheetParent = nullptr;
      sheet->mImpl->modal = false;
      sheet->mImpl->transientParent = nullptr;
    }
    sheetCompletion = {};
    sheet.reset();
  }

  explicit WindowImpl(Window::Options options) : options(std::move(options)) {
    uiAffinity.bindToCurrentThread();
    windowTitle = this->options.title;
    // Undo/redo is a window-level service: a focused editor consumes Ctrl+Z itself, otherwise the
    // command table reaches the shared history.
    undoStack.setChangedCallback([this] { markFrameNeeded(); });
    commands.bind(Shortcut{ Key::Z, true, false, false, false }, "edit.undo",
      [this] { undoStack.undo(); }, [this] { return undoStack.canUndo(); });
    commands.bind(Shortcut{ Key::Z, true, true, false, false }, "edit.redo",
      [this] { undoStack.redo(); }, [this] { return undoStack.canRedo(); });
    commands.bindAlias(Shortcut{ Key::Y, true, false, false, false }, "edit.redo");
  }

  Window::Options options;
  /**
   * The pool this window created for `options.jobSystem` being null.
   *
   * Declared here, right after the options, so it is destroyed **after** everything below it -- the
   * platform and the render host both hand the pointer to a surface whose renderer keeps using it, and
   * a pool destroyed before them is a use-after-free on the render thread rather than a slow frame.
   */
  std::unique_ptr<graphics::gpu::JobSystem> ownedJobSystem;
  /** Debug guard: the layer tree, layout, input and recording all belong to this thread. */
  host::ThreadAffinity uiAffinity{ "window-ui" };
  std::string windowTitle;
  std::string representedFile;
  bool documentEdited = false;
  int minWidth = 0;
  int minHeight = 0;
  bool fullscreen = false;
  bool maximized = false;
  bool minimized = false;
  Window::Cursor cursor = Window::Cursor::Arrow;
  /** What the application asked for; a backend may not be able to honour `Client`. */
  Window::Decorations requestedDecorations = Window::Decorations::System;
  /** What the window actually has, which is what `Window::decorations()` and the hit test use. */
  Window::Decorations decorations = Window::Decorations::System;
  WindowChromeMetrics chromeMetrics;
  float opacity = 1.0f;
  bool alwaysOnTop = false;
  Window* transientParent = nullptr;
  bool modal = false;
  /** The sheet currently attached to this window; the parent owns its lifetime. */
  std::shared_ptr<Window> sheet;
  Window* sheetParent = nullptr;
  std::function<void(int)> sheetCompletion;
  bool sheetNative = false;
  std::function<bool()> closeRequested;
  Window::CloseRequestHandler closeRequestHandler;
  bool closePending = false;
  std::shared_ptr<const Theme> theme = std::make_shared<const Theme>(Theme::dark());
  Window::ThemeMode themeMode = Window::ThemeMode::Dark;
  /** The window this implementation belongs to, for callbacks that are a `Window` API. */
  Window* self = nullptr;
  /** What the platform reported at creation and at the last settings change. */
  SystemAppearance systemAppearance;
  /** True while the high-contrast palette is the theme in use. */
  bool highContrast = false;
  /** True while the platform reports the window hidden; automatic frames pause. */
  bool occluded = false;
  bool contentFocusRingEnabled = false;
  Window::Backdrop backdrop = Window::Backdrop::None;
  Color preMaterialClearColor{};
  bool hasPreMaterialClearColor = false;
  /** The theme the application installed, kept while high contrast overrides it. */
  std::shared_ptr<const Theme> baseTheme;
  std::shared_ptr<const Theme> accentBaseTheme;
  bool accentApplied = false;
  std::shared_ptr<const StyleSheet> styleSheet;
  /**
   * The window command table.
   *
   * Declared before the layer tree on purpose: members are destroyed in reverse declaration order, and
   * a bound `Menu` removes its change listener in its destructor. The registry therefore has to outlive
   * `root`/`overlays`, or closing a window would call into an already destroyed command table.
   */
  CommandRegistry commands;
  std::shared_ptr<Layer> root;
  std::shared_ptr<CandidateListView> candidates;
  /** The overlay host, created on the first push; owns transient surfaces above the page. */
  std::shared_ptr<OverlayLayer> overlays;
  /**
   * The window's own overlay slot: a layer the application puts above the page and above popups.
   *
   * Layered after `overlays` so a development panel (frame stats, a debug HUD) stays readable while a
   * menu is open, and laid out at the window size so a `Flex` inside it can position children
   * absolutely. It is hit-test transparent: a diagnostic slot must not steal clicks from the product.
   */
  std::shared_ptr<Layer> userOverlay;
  /** Focus to restore when the last modal overlay closes. */
  Layer* overlayPreviousFocus = nullptr;
  /** Internal drag session: payload, preview entry, current target and accepted effect. */
  std::optional<DragPayload> dragPayloadData;
  /** The layer an external (OS) drag is currently hovering. */
  Layer* externalDragTarget = nullptr;
  std::shared_ptr<Layer> dragPreview;
  uint64_t dragPreviewOverlayId = 0;
  Layer* dragTarget = nullptr;
  Layer* hoverDragTarget = nullptr;
  DragEffect hoverDragEffect = DragEffect::None;
  DragEffect dragEffect = DragEffect::None;
  Rect damage{};
  bool hasDamage = false;
  Layer* focused = nullptr;
  Layer* hovered = nullptr;
  Layer* pointerCapture = nullptr;
  /** The layer that accepted GesturePhase::Began; later phases stay captured to it. */
  Layer* gestureTarget = nullptr;
  /** Recognizers that observe the gesture simultaneously with the capturing layer. */
  std::vector<Layer*> gestureObservers;
  /** Began candidates in arbitration order, used if the capturing recognizer later fails. */
  std::vector<Layer*> gestureCandidates;
  /** A capture the application asked for with Window::setPointerCapture; takes priority. */
  std::weak_ptr<Layer> publicPointerCapture;
  std::uint32_t publicPointerCaptureId = 0;
  /** A press on a drag-out provider armed a gesture; the origin is where the press landed. */
  bool dragOutPending = false;
  DragPayload dragOutPayload{};
  Point dragOutOrigin{};
  Point pointerPosition{};

  int width = 0;
  int height = 0;
  float dpiScale = 1.0f;
  float uiScale = 1.0f;
  int recoveryCount = 0;
  /** Guards the asynchronous device-lost path so one failure does not start nested recoveries. */
  bool recoveryInFlight = false;
  bool running = true;
  bool inFrame = false;
  /** Set by a present that failed only because the swapchain was stale; consumed by `renderFrame`. */
  bool staleFrameRetryPending = false;
  int frameCount = 0;
  std::function<void()> frameCallback;
  std::function<void(bool)> activeChanged;
  std::function<void(Window::State)> stateChanged;
  /** The window's public event stream; every notification below emits here. */
  observer::Event<Window::Event> events;
  Window::State reportedState = Window::State::Normal;
  /** Last geometry/presence the window reported, so each change is announced exactly once. */
  Rect reportedBounds{};
  bool hasReportedBounds = false;
  bool reportedActive = false;
  bool hasReportedActive = false;
  Insets reportedSafeArea{};
  bool hasReportedSafeArea = false;
  bool moveResizeActive = false;
  /** True while the pointer is over this window; the pair is emitted only on transitions. */
  bool pointerInside = false;

  [[nodiscard]] Window::State currentState() const {
    if (fullscreen) return Window::State::Fullscreen;
    if (minimized) return Window::State::Minimized;
    if (maximized) return Window::State::Maximized;
    return Window::State::Normal;
  }

  /** Fills the fields every event carries, so a handler never sees a stale size or scale. */
  [[nodiscard]] Window::Event makeEvent(const Window::Event::Kind kind) const {
    Window::Event event;
    event.kind = kind;
    event.width = width;
    event.height = height;
    event.uiScale = uiScale;
    event.dpiScale = dpiScale;
    // Wayland and headless have no global placement; an event must not let a handler treat their
    // (0,0) origin as a real screen position.
    event.screenPosition = (platform != nullptr && platform->supportsScreenPosition())
                             ? Window::ScreenPosition::Known
                             : Window::ScreenPosition::Unknown;
    return event;
  }

  /** Reports a state change to the event stream and the legacy single-slot handler. */
  void notifyStateChanged() {
    const Window::State next = currentState();
    if (next == reportedState) return;
    reportedState = next;
    Window::Event event = makeEvent(Window::Event::Kind::StateChanged);
    event.state = next;
    events.emit(event);
    if (stateChanged != nullptr) stateChanged(next);
  }
  std::map<uint64_t, std::function<void()>> frameCallbacks;
  uint64_t nextFrameCallbackId = 1;

  void notifyFrameCallbacks() {
    if (frameCallback) frameCallback();
    if (frameCallbacks.empty()) return;
    std::vector<std::function<void()>> callbacks;
    callbacks.reserve(frameCallbacks.size());
    for (const auto& entry: frameCallbacks) callbacks.push_back(entry.second);
    for (const auto& callback: callbacks) {
      if (callback) callback();
    }
  }

  double lastFrameMilliseconds = 0.0;
  double totalFrameMilliseconds = 0.0;
  std::string diagnostics;

  /** Retained-mode counters for the last frame; see `FrameStatistics::dirtyNodes`. */
  uint32_t lastDirtyNodes = 0;
  uint32_t lastLayoutDirtyNodes = 0;
  double lastDamageRatio = 0.0;
  uint32_t lastRepaintedBoundaries = 0;
  uint32_t lastCulledLayers = 0;
  uint32_t lastFramePlanItems = 0;
  uint32_t lastFrameCompositeItems = 0;
  uint64_t lastFrameLentBytes = 0;
  uint32_t lastFramePresentItems = 0;
  uint32_t lastFramePlanItemsShown = 0;
  uint32_t lastFrameCompositeItemsShown = 0;
  uint64_t lastFrameLentBytesShown = 0;
  uint32_t lastFramePresentItemsShown = 0;
  uint64_t lastFrameListBytes = 0;
  FramePolicy policy = FramePolicy::OnDemand;
  std::atomic<bool> frameWanted{ false };
  FrameTimings timings;
  std::shared_ptr<const RendererCapabilities> capabilities;
  std::shared_ptr<RendererDevice> deviceHandle;

  void markFrameNeeded() noexcept {
    frameWanted.store(true, std::memory_order_release);
  }

  /**
   * Samples the retained-mode counters at frame start, before layout clears the layout flags.
   *
   * A node counts as paint-dirty when its own `needsPaint` is set; the subtree flag is an aggregate
   * and would count an entire ancestor chain for one changed control.
   */
  void countDirtyNodes() noexcept {
    lastDirtyNodes = 0;
    lastLayoutDirtyNodes = 0;
    if (root != nullptr) root->collectDirtyCounts(lastDirtyNodes, lastLayoutDirtyNodes);
    if (userOverlay != nullptr) userOverlay->collectDirtyCounts(lastDirtyNodes, lastLayoutDirtyNodes);
  }

  void damageAll() noexcept {
    damage = Rect::MakeWH(static_cast<float>(width), static_cast<float>(height));
    hasDamage = true;
  }

  /**
   * Damage for this frame in device pixels, plus whether a partial repaint is worth it.
   *
   * Controls mark their bounds in `setNeedsPaint`; a scale/rotation or a dirty subtree with no usable
   * rectangle falls back to the whole window. The decision reads the platform's damage capability,
   * which is a static backend property, so the threaded path (whose surface lives on the render
   * thread) makes the same call as the immediate one instead of hard-coding full repaints.
   */
  [[nodiscard]] Rect computeFrameDamage(bool* partial) const {
    Rect frameDamage = hasDamage ? damage : Rect{};
    if (root != nullptr) {
      Rect logicalDamage;
      const bool mapped = root->collectDamage(logicalDamage);
      const bool dirtyWithoutRect = root->subtreeNeedsPaint() &&
                                    (logicalDamage.getWidth() <= 0.0f || logicalDamage.getHeight() <= 0.0f);
      if (!mapped || dirtyWithoutRect) {
        frameDamage = Rect::MakeLTRB(0.0f, 0.0f, static_cast<float>(width),
          static_cast<float>(height));
      } else if (logicalDamage.getWidth() > 0.0f && logicalDamage.getHeight() > 0.0f) {
        const Rect scaled = Rect::MakeLTRB(logicalDamage.getLeft() * uiScale,
          logicalDamage.getTop() * uiScale, logicalDamage.getRight() * uiScale,
          logicalDamage.getBottom() * uiScale);
        if (frameDamage.getWidth() <= 0.0f || frameDamage.getHeight() <= 0.0f) {
          frameDamage = scaled;
        } else {
          frameDamage = Rect::MakeLTRB(std::min(frameDamage.getLeft(), scaled.getLeft()),
            std::min(frameDamage.getTop(), scaled.getTop()),
            std::max(frameDamage.getRight(), scaled.getRight()),
            std::max(frameDamage.getBottom(), scaled.getBottom()));
        }
      }
    }
    if (userOverlay != nullptr) {
      // The overlay paints above the page, so its damage has to join the frame damage; otherwise a
      // damaged overlay is never repainted and successive text generations stack on the target.
      Rect overlayDamage;
      const bool mapped = userOverlay->collectDamage(overlayDamage);
      const bool dirtyWithoutRect = userOverlay->subtreeNeedsPaint() &&
                                    (overlayDamage.getWidth() <= 0.0f || overlayDamage.getHeight() <= 0.0f);
      if (!mapped || dirtyWithoutRect) {
        frameDamage = Rect::MakeLTRB(0.0f, 0.0f, static_cast<float>(width),
          static_cast<float>(height));
      } else if (overlayDamage.getWidth() > 0.0f && overlayDamage.getHeight() > 0.0f) {
        const Rect scaled = Rect::MakeLTRB(overlayDamage.getLeft() * uiScale,
          overlayDamage.getTop() * uiScale, overlayDamage.getRight() * uiScale,
          overlayDamage.getBottom() * uiScale);
        if (frameDamage.getWidth() <= 0.0f || frameDamage.getHeight() <= 0.0f) {
          frameDamage = scaled;
        } else {
          frameDamage = Rect::MakeLTRB(std::min(frameDamage.getLeft(), scaled.getLeft()),
            std::min(frameDamage.getTop(), scaled.getTop()),
            std::max(frameDamage.getRight(), scaled.getRight()),
            std::max(frameDamage.getBottom(), scaled.getBottom()));
        }
      }
    }
    const float fullArea = static_cast<float>(width) * static_cast<float>(height);
    const bool damaged = platform != nullptr && platform->supportsDamageRects() &&
                         frameDamage.getWidth() > 0.0f && frameDamage.getHeight() > 0.0f &&
                         frameDamage.getWidth() * frameDamage.getHeight() < fullArea * 0.9f;
    if (partial != nullptr) *partial = damaged;
    return frameDamage;
  }

  /** Clears the accumulated damage after a frame consumed it. */
  void clearFrameDamage() noexcept {
    damage = Rect{};
    hasDamage = false;
    if (root != nullptr) root->clearDamage();
    if (userOverlay != nullptr) userOverlay->clearDamage();
  }

  std::unique_ptr<detail::WindowPlatform> platform;
  std::unique_ptr<platform::WindowExtension> extension;
  /**
   * Non-null when this window records packets for a render thread. It owns the device and the
   * window/offscreen target; the UI thread never calls `platform->beginFrame`/`present` in this mode.
   */
  std::shared_ptr<host::ThreadedRenderHost> threadedHost;
  bool ownsThreadedHost = true;
  uint64_t renderWindowId = 0;
  // A retained frame has no new pixels. Re-presenting it at the display rate creates a command
  // buffer per refresh for no visible change; cap it at ~10 Hz.
  std::chrono::steady_clock::time_point lastRetainedPresent{};
  uint64_t frameSequence = 0;
  std::shared_ptr<TextRenderCache> textCache = std::make_shared<TextRenderCache>();
  /** True when the last presented frame took its HDR background from a layer (TextureView). */
  bool layerBackgroundActive = false;
  std::unique_ptr<graphics::gpu::VBlankSource> vblank;
  std::unique_ptr<graphics::gpu::FrameClock> clock;
  /** The window-level undo history shared by menus, editors and inspectors. */
  UndoStack undoStack;
  std::mutex taskMutex;
  std::vector<std::function<void()>> tasks;

  [[nodiscard]] Size logicalSize() const noexcept {
    return { static_cast<float>(width) / uiScale, static_cast<float>(height) / uiScale };
  }

  [[nodiscard]] static Layer* firstFocusableLayer(Layer* node) {
    if (node == nullptr || !node->visible()) return nullptr;
    if (node->focusable()) return node;
    for (const std::shared_ptr<Layer>& child: node->children()) {
      if (Layer* found = firstFocusableLayer(child.get())) return found;
    }
    return nullptr;
  }

  [[nodiscard]] bool isInTree(const Layer* layer) const {
    if (layer == nullptr || root == nullptr) return false;
    const auto contains = [layer](const Layer* node, const auto& self) -> bool {
      if (node == nullptr) return false;
      if (node == layer) return true;
      for (const std::shared_ptr<Layer>& child: node->children()) {
        if (self(child.get(), self)) return true;
      }
      return false;
    };
    return contains(root.get(), contains);
  }

  /** Keeps focus inside a modal overlay and restores the interrupted focus when it closes. */
  void onOverlayChanged() {
    if (overlays == nullptr) return;
    if (!overlays->empty() && overlays->topIsModal()) {
      if (overlayPreviousFocus == nullptr) overlayPreviousFocus = focused;
      const bool focusInside = focused != nullptr && isWithin(focused, overlays.get());
      if (!focusInside) {
        if (Layer* first = firstFocusableLayer(overlays->topLayer())) setFocus(first);
      }
    } else if (overlays->empty()) {
      Layer* previous = overlayPreviousFocus;
      overlayPreviousFocus = nullptr;
      if (previous != nullptr && isInTree(previous)) setFocus(previous);
    }
    markFrameNeeded();
  }

  /** The page reconciler owns the root's element children; the overlay host is not one of them. */
  void ensureOverlaysAttached() {
    if (root == nullptr || overlays == nullptr || overlays->parent() == root.get()) return;
    if (Layer* oldParent = overlays->parent(); oldParent != nullptr) {
      oldParent->removeChild(overlays);
    }
    root->addChild(overlays);
    overlays->setBounds(root->bounds());
    overlays->setNeedsLayout();
  }

  uint64_t pushOverlay(std::shared_ptr<Layer> layer, OverlayOptions options) {
    if (layer == nullptr || root == nullptr) return 0;
    if (overlays == nullptr) {
      overlays = std::make_shared<OverlayLayer>();
      overlays->setChangeCallback([this] { onOverlayChanged(); });
      root->addChild(overlays);
    }
    overlays->setBounds(root->bounds());
    layoutRoot();
    const uint64_t id = overlays->show(std::move(layer), std::move(options));
    markFrameNeeded();
    return id;
  }

  bool dismissOverlay(const uint64_t id) {
    if (overlays == nullptr) return false;
    const bool dismissed = overlays->dismiss(id);
    if (dismissed) markFrameNeeded();
    return dismissed;
  }

  bool dismissTopOverlay() {
    return overlays != nullptr && !overlays->empty() && dismissOverlay(overlays->topId());
  }

  void dismissAllOverlays() {
    if (overlays == nullptr) return;
    overlays->dismissAll();
    markFrameNeeded();
  }

  [[nodiscard]] bool hasOverlay() const noexcept {
    return overlays != nullptr && !overlays->empty();
  }

  bool beginDrag(DragPayload payload, std::shared_ptr<Layer> preview) {
    if (dragPayloadData.has_value() || payload.empty() || root == nullptr) return false;
    dragPayloadData = std::move(payload);
    dragTarget = nullptr;
    dragEffect = DragEffect::None;
    if (preview != nullptr) {
      const Size size = preview->measure({});
      preview->setBounds(Rect::MakeXYWH(pointerPosition.x + 12.0f, pointerPosition.y + 16.0f,
        size.width, size.height));
      OverlayOptions options;
      options.anchor = Rect::MakeXYWH(pointerPosition.x + 12.0f, pointerPosition.y + 16.0f,
        0.0f, 0.0f);
      options.preferred = Placement::BelowStart;
      options.gap = 0.0f;
      options.margin = Insets{ 0.0f, 0.0f, 0.0f, 0.0f };
      options.dismissOnOutsideClick = false;
      options.dismissOnEscape = false;
      dragPreview = std::move(preview);
      dragPreviewOverlayId = pushOverlay(dragPreview, options);
    }
    updateDrag(pointerPosition);
    return true;
  }

  void cancelDrag() {
    endDrag();
  }

  [[nodiscard]] bool isDragging() const noexcept {
    return dragPayloadData.has_value();
  }

  [[nodiscard]] const DragPayload* currentDragPayload() const noexcept {
    return dragPayloadData.has_value() ? &*dragPayloadData : nullptr;
  }

  void updateDrag(const Point point) {
    if (!dragPayloadData.has_value() || root == nullptr) return;
    Layer* hit = root->hitTest(point);
    DragEvent event;
    event.position = point;
    event.payload = *dragPayloadData;
    Layer* acceptor = nullptr;
    DragEffect effect = DragEffect::None;
    for (Layer* layer = hit; layer != nullptr; layer = layer->parent()) {
      // The overlay and the page behind it are not drop targets during an internal drag.
      if (layer == overlays.get()) break;
      const DragEffect candidate = layer == dragTarget
                                     ? layer->onDragOver(event)
                                     : layer->onDragEnter(event);
      if (candidate != DragEffect::None) {
        acceptor = layer;
        effect = candidate;
        break;
      }
    }
    if (dragTarget != nullptr && dragTarget != acceptor) dragTarget->onDragLeave();
    dragTarget = acceptor;
    dragEffect = effect;
    if (dragPreviewOverlayId != 0 && overlays != nullptr) {
      overlays->setAnchor(dragPreviewOverlayId,
        Rect::MakeXYWH(point.x + 12.0f, point.y + 16.0f, 0.0f, 0.0f));
      if (dragPreview != nullptr) {
        const Size size = dragPreview->measuredSize();
        dragPreview->setBounds(Rect::MakeXYWH(point.x + 12.0f, point.y + 16.0f, size.width,
          size.height));
      }
    }
    markFrameNeeded();
  }

  void finishDrag(const Point point) {
    if (!dragPayloadData.has_value()) return;
    Layer* target = dragTarget;
    if (target != nullptr && root != nullptr) {
      DropEvent drop;
      drop.position = point;
      drop.payload = *dragPayloadData;
      drop.effect = dragEffect;
      Layer* hit = root->hitTest(point);
      for (Layer* layer = hit; layer != nullptr; layer = layer->parent()) {
        if (layer->onDrop(drop)) break;
        // Descendants of the accepting target get the drop first, then the target itself.
        if (layer == target) break;
      }
    }
    endDrag();
  }

  void endDrag() {
    if (dragTarget != nullptr) {
      dragTarget->onDragLeave();
      dragTarget = nullptr;
    }
    if (dragPreviewOverlayId != 0) {
      dismissOverlay(dragPreviewOverlayId);
      dragPreviewOverlayId = 0;
    }
    dragPreview.reset();
    dragPayloadData.reset();
    dragEffect = DragEffect::None;
    markFrameNeeded();
  }

  void layoutRoot() {
    if (root == nullptr) return;
    const Size size = logicalSize();
    root->setBounds(Rect::MakeWH(size.width, size.height));
    root->measure(size);
    root->layout();
    if (overlays != nullptr) overlays->setBounds(root->bounds());
    if (userOverlay != nullptr) {
      userOverlay->setBounds(root->bounds());
      userOverlay->measure(size);
      userOverlay->layout();
    }
  }

  void setUserOverlay(std::shared_ptr<Layer> overlay) {
    // The overlay is a second tree, not a child of the page: the page lays out its own children and
    // would fight the window over the overlay bounds. It is drawn after the root at both draw sites.
    userOverlay = std::move(overlay);
    if (userOverlay != nullptr) {
      // A diagnostic panel must not take pointer input away from the page underneath it.
      userOverlay->setHitTestable(false);
    }
    layoutRoot();
    markFrameNeeded();
  }

  void placeCandidates() {
    if (candidates == nullptr || !candidates->visible()) return;
    const Size pref = candidates->preferredSize();
    const Size canvas = logicalSize();
    const Rect caret = focused != nullptr ? focused->imeCursorRect() : Rect{};
    float left = caret.getLeft();
    float top = caret.getBottom() + 2.0f;
    left = std::clamp(left, 0.0f, std::max(0.0f, canvas.width - pref.width));
    if (top + pref.height > canvas.height) top = std::max(0.0f, caret.getTop() - pref.height - 2.0f);
    candidates->setBounds(Rect::MakeXYWH(left, top, pref.width, pref.height));
  }

  void showCandidates(std::vector<std::string> items, const size_t selected) {
    if (candidates == nullptr) {
      candidates = std::make_shared<CandidateListView>(theme != nullptr ? theme->body : nullptr);
    } else if (theme != nullptr) {
      candidates->setFont(theme->body);
    }
    candidates->setCandidates(std::move(items), selected);
    candidates->setVisible(!candidates->candidates().empty());
    placeCandidates();
    markFrameNeeded();
  }

  void setFocus(Layer* layer) {
    // A disabled subtree takes no input, so it must not take focus either.
    if (layer != nullptr && !layer->inputEnabled()) layer = nullptr;
    if (focused == layer) return;
    if (focused != nullptr) focused->onFocusChanged(false);
    focused = layer;
    if (focused != nullptr) focused->onFocusChanged(true);
    if (platform != nullptr) {
      platform->onFocusChanged(focused);
      // Assistive technology follows focus, not frames, so the bridge is told as soon as it moves.
      platform->raiseAccessibilityFocusEvent();
    }
  }

  /**
   * The active focus scope: highest explicit priority, then deeper, then later paint order.
   *
   * A scope fading out (or already transparent) no longer owns focus; keeping it active until its
   * layer is destroyed would let a closing modal trap focus indefinitely.
   */
  [[nodiscard]] Layer* topmostFocusScope(Layer* layer) const {
    struct Candidate {
      Layer* layer = nullptr;
      int priority = 0;
      int depth = 0;
      int order = 0;
    };
    Candidate best;
    int order = 0;
    const auto visit = [&](auto&& self, Layer* current, const int depth) -> void {
      if (current == nullptr || !current->visible() || current->opacity() <= 0.01f) return;
      if (current->isFocusScope()) {
        const Candidate candidate{ current, current->focusScopePriority(), depth, order++ };
        if (best.layer == nullptr || candidate.priority > best.priority ||
            (candidate.priority == best.priority && candidate.depth > best.depth) ||
            (candidate.priority == best.priority && candidate.depth == best.depth &&
             candidate.order > best.order)) {
          best = candidate;
        }
      }
      for (const auto& child: current->children()) {
        if (child != nullptr) self(self, child.get(), depth + 1);
      }
    };
    visit(visit, layer, 0);
    return best.layer;
  }

  [[nodiscard]] static bool isWithin(const Layer* layer, const Layer* ancestor) {
    for (const Layer* current = layer; current != nullptr; current = current->parent()) {
      if (current == ancestor) {
        return true;
      }
    }
    return false;
  }

  static void collectFocusable(Layer* layer, std::vector<Layer*>* out) {
    if (layer == nullptr || !layer->visible()) {
      return;
    }
    if (layer->focusable() && layer->inputEnabled()) {
      out->push_back(layer);
    }
    for (const auto& child: layer->children()) {
      collectFocusable(child.get(), out);
    }
  }

  /** Moves focus to the next/previous focusable layer, staying inside the topmost focus scope. */
  void focusNext(const bool backwards) {
    Layer* scope = topmostFocusScope(root.get());
    Layer* start = scope != nullptr ? scope : root.get();
    std::vector<Layer*> candidates;
    collectFocusable(start, &candidates);
    if (candidates.empty()) {
      return;
    }
    // Within the active scope, a higher-priority child scope owns Tab order first; depth and paint
    // order break ties. A stable sort preserves the old order when every rank is 0.
    struct Rank {
      int tabOrder = 0;
      int priority = 0;
      int depth = 0;
    };
    const auto rank = [](const Layer* layer) {
      Rank result;
      result.tabOrder = layer->tabOrder();
      int distance = 0;
      for (const Layer* ancestor = layer->parent(); ancestor != nullptr;
           ancestor = ancestor->parent()) {
        ++distance;
        if (ancestor->isFocusScope()) {
          result.priority = std::max(result.priority, ancestor->focusScopePriority());
          result.depth = std::max(result.depth, distance);
        }
      }
      return result;
    };
    std::stable_sort(candidates.begin(), candidates.end(), [&](Layer* left, Layer* right) {
      const Rank leftRank = rank(left);
      const Rank rightRank = rank(right);
      if (leftRank.tabOrder != rightRank.tabOrder) return leftRank.tabOrder < rightRank.tabOrder;
      if (leftRank.priority != rightRank.priority) return leftRank.priority > rightRank.priority;
      return leftRank.depth > rightRank.depth;
    });
    const auto position = std::find(candidates.begin(), candidates.end(), focused);
    if (position == candidates.end()) {
      setFocus(backwards ? candidates.back() : candidates.front());
      return;
    }
    const auto index = static_cast<std::size_t>(std::distance(candidates.begin(), position));
    const std::size_t next = backwards
                               ? (index + candidates.size() - 1) % candidates.size()
                               : (index + 1) % candidates.size();
    setFocus(candidates[next]);
  }

  void dispatchPointer(const PointerEvent& event, const int phase) override {
    markFrameNeeded();
    ensureOverlaysAttached();
    PointerEvent logical = event;
    logical.position = { event.position.x / uiScale, event.position.y / uiScale };
    // An internal drag owns the pointer: moves update the target, release drops, a new press
    // cancels. The page does not see the events a drag intercepts.
    if (dragPayloadData.has_value()) {
      if (phase == 0) {
        pointerPosition = logical.position;
        updateDrag(logical.position);
        return;
      }
      if (phase == 2) {
        finishDrag(logical.position);
        return;
      }
      cancelDrag();
      return;
    }
    // A platform drag-out started by the press: the platform owns the pointer until it finishes, and
    // the widget that offered the payload does not see the move that began it.
    if (phase == 0 && dragOutPending) {
      const float dx = logical.position.x - dragOutOrigin.x;
      const float dy = logical.position.y - dragOutOrigin.y;
      if (dx * dx + dy * dy >= kDragOutThreshold * kDragOutThreshold) {
        dragOutPending = false;
        DragEffect effect = DragEffect::None;
        if (platform != nullptr && !platform->headless()) {
          effect = platform->beginDragOut(dragOutPayload, DragEffect::Copy);
        }
        dragOutPayload = DragPayload{};
        if (effect != DragEffect::None) {
          pointerCapture = nullptr;
          return;
        }
        // No platform drag here (headless, or a backend without a drag-out entry point), so the
        // widget keeps its normal pointer handling and the gesture degrades to a selection.
      }
    }
    // Resolve the capture before the leave check: a slider or splitter that started a drag must keep
    // receiving moves after the pointer leaves the window, which is the whole point of the capture.
    Layer* captured = publicPointerCapture.lock().get();
    const bool capturedEvent = captured != nullptr &&
                               (publicPointerCaptureId == 0 || publicPointerCaptureId == event.pointerId);
    if (!event.inside) {
      // The pointer left the window: drop hover so no control stays highlighted while the pointer is
      // elsewhere. A captured control still receives the event through the platform's implicit grab.
      if (hovered != nullptr) {
        hovered->onPointerLeave();
        hovered = nullptr;
      }
      if (!capturedEvent && pointerCapture == nullptr) return;
    }
    Layer* target = capturedEvent
                      ? captured
                      : (pointerCapture != nullptr
                           ? pointerCapture
                           : (event.inside && root != nullptr ? root->hitTest(logical.position) : nullptr));
    // A floating Popup is dismissible by a press outside its own panel. Menus already own a
    // full-parent hit catcher, so this mainly covers Popup-based pickers such as DateField.
    if (phase == 1 && event.inside && target != nullptr) {
      Layer* popupLayer = topmostPopup(root.get());
      auto* popup = dynamic_cast<Popup*>(popupLayer);
      if (popup != nullptr && !popup->bounds().contains(logical.position)) {
        popup->hide();
        return;
      }
    }
    // A disabled control and everything inside it are inert: not hovered, not clicked, not captured.
    if (target != nullptr && !target->inputEnabled()) {
      if (hovered != nullptr) {
        hovered->onPointerLeave();
        hovered = nullptr;
      }
      return;
    }
    if (phase == 0) {
      if (hovered != target) {
        if (hovered != nullptr) hovered->onPointerLeave();
        hovered = target;
      }
    }
    // The overlay host is the top of the transient stack: the page below it must not see the event.
    Layer* boundary = overlays != nullptr && overlays->visible() ? overlays.get() : nullptr;
    // Resolve focus and drag-out from the press target before dispatching the press. A row builder can
    // recycle/replace the target inside onPointerDown; using the raw target afterwards would be a
    // dangling read. Removing the focused layer clears focus through removeChild.
    if (phase == 1) {
      Layer* scope = topmostFocusScope(root.get());
      Layer* focusTarget = nullptr;
      for (Layer* layer = target; layer != nullptr; layer = layer->parent()) {
        if (!layer->focusable()) {
          continue;
        }
        if (scope != nullptr && !isWithin(layer, scope)) {
          continue;
        }
        focusTarget = layer;
        break;
      }
      if (scope != nullptr) {
        if (focusTarget != nullptr) {
          setFocus(focusTarget);
        } else if (focused == nullptr || !isWithin(focused, scope)) {
          focusNext(false);
        }
      } else {
        setFocus(focusTarget);
      }
      dragOutPending = false;
      dragOutPayload = DragPayload{};
      for (Layer* layer = target; layer != nullptr; layer = layer->parent()) {
        if (!layer->dragOutProvider()) {
          continue;
        }
        if (std::optional<DragPayload> payload = layer->dragOutProvider()();
          payload.has_value() && !payload->empty()) {
          dragOutPayload = std::move(*payload);
          dragOutOrigin = logical.position;
          dragOutPending = true;
        }
        break;
      }
    }
    Layer* handledBy = nullptr;
    for (Layer* layer = target; layer != nullptr; layer = layer->parent()) {
      bool handled = false;
      if (phase == 0) handled = layer->onPointerMove(logical);
      else if (phase == 1) handled = layer->onPointerDown(logical);
      else handled = layer->onPointerUp(logical);
      if (handled) {
        handledBy = layer;
        break;
      }
      if (layer == boundary) break;
    }
    if (phase == 1 && handledBy != nullptr && handledBy->capturesPointerOnPress()) {
      pointerCapture = handledBy;
      if (platform != nullptr) platform->setPointerCapture(true);
    }
    if (phase == 2) {
      dragOutPending = false;
      dragOutPayload = DragPayload{};
      if (pointerCapture != nullptr && platform != nullptr) platform->setPointerCapture(false);
      pointerCapture = nullptr;
      if (capturedEvent) {
        publicPointerCapture.reset();
        publicPointerCaptureId = 0;
      }
    }
  }

  bool dispatchPressure(const PointerEvent& event) override {
    if (root == nullptr) return false;
    PointerEvent logical = event;
    logical.position = { event.position.x / uiScale, event.position.y / uiScale };
    Layer* target = pointerCapture != nullptr
                      ? pointerCapture
                      : (logical.inside ? root->hitTest(logical.position) : nullptr);
    if (target == nullptr || !target->inputEnabled()) return false;
    Layer* boundary = overlays != nullptr && overlays->visible() ? overlays.get() : nullptr;
    for (Layer* layer = target; layer != nullptr; layer = layer->parent()) {
      if (layer->onPointerPressure(logical)) {
        markFrameNeeded();
        return true;
      }
      if (layer == boundary) break;
    }
    return false;
  }

  void platformActiveChanged(const bool active) override {
    applyActive(active);
  }

  void platformMoveResizeBegan() override {
    applyMoveResize(true);
  }

  void platformMoveResizeEnded() override {
    applyMoveResize(false);
  }

  void platformPointerEntered() override {
    applyPointerPresence(true);
  }

  void platformPointerLeft() override {
    applyPointerPresence(false);
  }

  /** Emits the pointer presence pair once per transition, whatever the backend's message shape. */
  void applyPointerPresence(const bool inside) {
    if (pointerInside == inside) return;
    pointerInside = inside;
    events.emit(makeEvent(inside ? Window::Event::Kind::PointerEntered
                                 : Window::Event::Kind::PointerLeft));
  }

  void platformMoved(const Rect& bounds) override {
    applyScreenBounds(bounds);
  }

  /**
   * Reports an activation transition.
   *
   * The event stream is transition-only, but the legacy single-slot handler keeps its original
   * contract: it is called for every native report, including one that repeats the current state.
   * `ui_native_ax_smoke` relies on that when it synthesizes a resign/becomes-key pair on a window
   * that was never key.
   */
  void applyActive(const bool active) {
    const bool changed = !hasReportedActive || active != reportedActive;
    reportedActive = active;
    hasReportedActive = true;
    if (changed) {
      Window::Event event = makeEvent(Window::Event::Kind::ActiveChanged);
      event.active = active;
      events.emit(event);
    }
    if (activeChanged != nullptr) activeChanged(active);
  }

  /** Emits the interactive move/resize bracket once per drag, where the backend reports one. */
  void applyMoveResize(const bool began) {
    if (moveResizeActive == began) return;
    moveResizeActive = began;
    events.emit(makeEvent(began ? Window::Event::Kind::MoveResizeBegan
                                : Window::Event::Kind::MoveResizeEnded));
  }

  /** Emits `Moved` once per new screen rectangle. Wayland never calls this: it has no position. */
  void applyScreenBounds(const Rect& bounds) {
    // A platform without global placement answers a synthetic (0,0) rectangle; never report it.
    if (platform == nullptr || !platform->supportsScreenPosition()) return;
    if (bounds.getWidth() <= 0.0f || bounds.getHeight() <= 0.0f) return;
    if (hasReportedBounds && bounds == reportedBounds) return;
    reportedBounds = bounds;
    hasReportedBounds = true;
    Window::Event event = makeEvent(Window::Event::Kind::Moved);
    event.bounds = bounds;
    events.emit(event);
  }

  /**
   * Refreshes `dpiScale`/`uiScale` from the backend and emits `ScaleChanged` when either moved.
   *
   * A platform reports a scale change through its resize notification (Win32 `WM_DPICHANGED`,
   * Cocoa backing properties, a Wayland output scale), so this runs from `applyClientSize()` and a
   * pure DPI change still produces one event even when the pixel size did not change.
   */
  void refreshScale() {
    if (platform == nullptr) return;
    const float nextDpi = options.headless ? dpiScale : platform->dpiScale();
    if (nextDpi <= 0.0f) return;
    const float nextUi = options.uiScale > 0.0f
                           ? options.uiScale
                           : (options.headless || !options.useDpiScale ? 1.0f : nextDpi);
    if (std::fabs(nextDpi - dpiScale) < 0.0001f && std::fabs(nextUi - uiScale) < 0.0001f) return;
    dpiScale = nextDpi;
    uiScale = nextUi;
    events.emit(makeEvent(Window::Event::Kind::ScaleChanged));
  }

  /** Applies a client size from every path -- platform report, `Window::resize`, headless -- once. */
  void applyClientSize(const int newWidth, const int newHeight) {
    if (newWidth <= 0 || newHeight <= 0) return;
    const bool changed = newWidth != width || newHeight != height;
    markFrameNeeded();
    width = newWidth;
    height = newHeight;
    refreshScale();
    damageAll();
    if (threadedHost != nullptr) {
      threadedHost->resize(renderWindowId, static_cast<uint32_t>(newWidth),
        static_cast<uint32_t>(newHeight));
    }
    layoutRoot();
    if (changed) events.emit(makeEvent(Window::Event::Kind::Resized));
  }

  void dispatchKey(const KeyEvent& event, const bool down) override {
    markFrameNeeded();
    if (dragPayloadData.has_value() && down && event.key == Key::Escape) {
      cancelDrag();
      return;
    }
    if (down && candidates != nullptr && candidates->visible()) {
      const auto& items = candidates->candidates();
      if ((event.key == Key::Down || event.key == Key::Up || event.key == Key::Enter ||
           event.key == Key::Escape) && platform != nullptr &&
          platform->dispatchImeKey(static_cast<uint32_t>(event.key))) {
        // IBus owns selection state; its update/commit signal will refresh or hide the list.
        if (event.key == Key::Escape) candidates->setVisible(false);
        return;
      }
      if (event.key == Key::Down && !items.empty()) {
        candidates->setSelected((candidates->selected() + 1) % items.size());
        return;
      }
      if (event.key == Key::Up && !items.empty()) {
        const size_t count = items.size();
        candidates->setSelected((candidates->selected() + count - 1) % count);
        return;
      }
      if (event.key == Key::Enter && !items.empty()) {
        const std::string chosen = items[candidates->selected()];
        candidates->setCandidates({});
        candidates->setVisible(false);
        dispatchCommit(chosen);
        return;
      }
      if (event.key == Key::Escape) {
        candidates->setCandidates({});
        candidates->setVisible(false);
        return;
      }
    }
    if (down && event.key == Key::Tab) {
      focusNext(event.shift);
      return;
    }
    // A popup menu is a transient overlay: it owns navigation keys even when the control that
    // opened it still holds focus.
    if (down) {
      if (Layer* popup = topmostPopup(root.get()); popup != nullptr && popup != focused) {
        if (popup->onKeyDown(event)) return;
      }
    }
    bool handled = false;
    if (focused != nullptr && focused->inputEnabled()) {
      for (Layer* layer = focused; layer != nullptr; layer = layer->parent()) {
        if (down ? layer->onKeyDown(event) : layer->onKeyUp(event)) {
          handled = true;
          break;
        }
      }
    }
    // A sheet's root can be a Dialog (or another key-handling layer) and initially has no focused
    // child. Give it the key before the generic command table so Esc/Enter work without a click.
    if (!handled && down && sheetParent != nullptr && root != nullptr) {
      handled = root->onKeyDown(event);
    }
    // An overlay nobody else consumed (a dialog whose focused button declined Escape) closes
    // top-down before the command table sees the key.
    if (!handled && down && overlays != nullptr && overlays->onKeyDown(event)) handled = true;
    // The focused control owns its editing shortcuts; the window table is the fallback for keys the
    // control did not consume.
    if (!handled && down) {
      commands.dispatch(event);
    }
  }

  void dispatchText(const char32_t character) override {
    markFrameNeeded();
    if (focused == nullptr) return;
    for (Layer* layer = focused; layer != nullptr; layer = layer->parent()) {
      if (layer->onTextInput(character)) break;
    }
  }

  void dispatchComposition(const std::string& text) override {
    markFrameNeeded();
    if (focused == nullptr) return;
    for (Layer* layer = focused; layer != nullptr; layer = layer->parent()) {
      if (layer->onTextComposition(text)) break;
    }
  }

  void dispatchCommit(const std::string& text) override {
    markFrameNeeded();
    if (focused == nullptr) return;
    for (Layer* layer = focused; layer != nullptr; layer = layer->parent()) {
      if (layer->onTextCommit(text)) break;
    }
  }

  void dispatchCandidates(std::vector<std::string> items, const size_t selected) override {
    showCandidates(std::move(items), selected);
  }

  void dispatchDelete(const int32_t index, const uint32_t length) override {
    markFrameNeeded();
    if (focused == nullptr) return;
    for (Layer* layer = focused; layer != nullptr; layer = layer->parent()) {
      if (layer->onTextDelete(index, length)) break;
    }
  }

  void dispatchScroll(const ScrollEvent& event) override {
    markFrameNeeded();
    ScrollEvent logical = event;
    logical.position = { event.position.x / uiScale, event.position.y / uiScale };
    // Deltas are device pixels too. Dividing only the position made a 200% window scroll twice as far
    // per wheel notch as the same window at 100%.
    logical.deltaX = event.deltaX / uiScale;
    logical.deltaY = event.deltaY / uiScale;
    Layer* const target = root != nullptr ? root->hitTest(logical.position) : nullptr;
    if (target != nullptr && !target->inputEnabled()) return;
    for (Layer* layer = target; layer != nullptr; layer = layer->parent()) {
      if (layer->onScroll(logical)) break;
    }
  }

  bool dispatchGesture(const GestureEvent& event) override {
    markFrameNeeded();
    GestureEvent logical = event;
    logical.position = { event.position.x / uiScale, event.position.y / uiScale };
    const bool began = event.phase == GesturePhase::Began;
    if (began) {
      gestureTarget = nullptr;
      gestureObservers.clear();
      gestureCandidates.clear();
    }
    Layer* target = gestureTarget;
    if (target == nullptr && gestureObservers.empty()) {
      target = root != nullptr ? root->hitTest(logical.position) : nullptr;
    }
    if (target != nullptr && !target->inputEnabled()) {
      if (gestureTarget == target) gestureTarget = nullptr;
      return false;
    }
    if (began) {
      std::vector<Layer*> candidates;
      for (Layer* layer = target; layer != nullptr; layer = layer->parent()) {
        candidates.push_back(layer);
      }
      // Equal priority keeps the child-first order; a parent recognizer can opt into priority.
      std::stable_sort(candidates.begin(), candidates.end(), [](const Layer* left,
          const Layer* right) {
          return left->gesturePriority() > right->gesturePriority();
        });
      std::vector<bool> invoked(candidates.size(), false);
      for (size_t i = 0; i < candidates.size(); ++i) {
        Layer* layer = candidates[i];
        if (!layer->gestureSimultaneous()) continue;
        invoked[i] = true;
        if (layer->onGesture(logical)) gestureObservers.push_back(layer);
      }
      Layer* handledBy = nullptr;
      for (size_t i = 0; i < candidates.size(); ++i) {
        if (invoked[i]) continue;
        if (candidates[i]->onGesture(logical)) {
          handledBy = candidates[i];
          break;
        }
      }
      gestureCandidates = candidates;
      if (handledBy != nullptr) gestureTarget = handledBy;
      return handledBy != nullptr || !gestureObservers.empty();
    }

    if (gestureTarget == nullptr && gestureObservers.empty()) {
      // A recognizer that starts on Changed (not Began) still gets the normal hit/bubble path.
      for (Layer* layer = target; layer != nullptr; layer = layer->parent()) {
        if (layer->onGesture(logical)) return true;
      }
      return false;
    }
    bool handled = false;
    if (gestureTarget != nullptr && gestureTarget->onGesture(logical)) handled = true;
    if (!handled) {
      // The owning recognizer failed this phase; lower-priority candidates get a chance. Skip
      // simultaneous observers here because they receive the event in the observer loop below.
      for (Layer* layer: gestureCandidates) {
        if (layer == gestureTarget) continue;
        if (std::find(gestureObservers.begin(), gestureObservers.end(), layer) !=
            gestureObservers.end()) {
          continue;
        }
        if (layer->onGesture(logical)) {
          gestureTarget = layer;
          handled = true;
          break;
        }
      }
    }
    for (Layer* observer: gestureObservers) {
      if (observer == gestureTarget) continue;
      if (observer->onGesture(logical)) handled = true;
    }
    if (event.phase == GesturePhase::Ended || event.phase == GesturePhase::Cancelled) {
      gestureTarget = nullptr;
      gestureObservers.clear();
      gestureCandidates.clear();
    }
    return handled;
  }

  DragEffect routeExternalDrag(const DragEvent& event, const int phase) {
    markFrameNeeded();
    Layer* hit = root != nullptr ? root->hitTest(event.position) : nullptr;
    Layer* acceptor = nullptr;
    DragEffect effect = DragEffect::None;
    for (Layer* layer = hit; layer != nullptr; layer = layer->parent()) {
      if (layer == overlays.get()) break;
      const DragEffect candidate = (layer == externalDragTarget && phase != 0)
                                     ? layer->onDragOver(event)
                                     : layer->onDragEnter(event);
      if (candidate != DragEffect::None) {
        acceptor = layer;
        effect = candidate;
        break;
      }
    }
    if (phase == 2) {
      if (acceptor != nullptr) {
        DropEvent drop;
        drop.position = event.position;
        drop.payload = event.payload;
        drop.effect = effect;
        drop.external = true;
        for (Layer* layer = hit; layer != nullptr; layer = layer->parent()) {
          if (layer->onDrop(drop)) break;
          if (layer == acceptor) break;
        }
      }
      if (externalDragTarget != nullptr && externalDragTarget != acceptor) {
        externalDragTarget->onDragLeave();
      }
      externalDragTarget = nullptr;
      return effect;
    }
    if (externalDragTarget != nullptr && externalDragTarget != acceptor) {
      externalDragTarget->onDragLeave();
    }
    externalDragTarget = acceptor;
    return effect;
  }

  DragEffect dispatchDragEnter(const DragEvent& event) override {
    DragEvent copy = event;
    copy.external = true;
    return routeExternalDrag(copy, 0);
  }

  DragEffect dispatchDragOver(const DragEvent& event) override {
    DragEvent copy = event;
    copy.external = true;
    return routeExternalDrag(copy, 1);
  }

  void dispatchDragLeave() override {
    if (externalDragTarget != nullptr) {
      externalDragTarget->onDragLeave();
      externalDragTarget = nullptr;
    }
    markFrameNeeded();
  }

  DragEffect dispatchDragDrop(const DragEvent& event) override {
    DragEvent copy = event;
    copy.external = true;
    return routeExternalDrag(copy, 2);
  }

  void dispatchDrop(const DropEvent& event) override {
    markFrameNeeded();
    DropEvent logical = event;
    logical.position = { event.position.x / uiScale, event.position.y / uiScale };
    if (logical.payload.empty() && !logical.paths.empty()) {
      // A platform file drop reaches the framework as paths; expose it through the same payload
      // model an internal drag uses so a target only implements one path.
      logical.payload = DragPayload::files(logical.paths);
      logical.external = true;
    }
    Layer* target = root != nullptr ? root->hitTest(logical.position) : nullptr;
    for (Layer* layer = target != nullptr ? target : root.get(); layer != nullptr;
         layer = layer->parent()) {
      if (layer->onDrop(logical)) break;
    }
  }

  void platformStateChanged(const bool maximizedValue, const bool minimizedValue,
    const bool fullscreenValue) override {
    const bool changed = maximized != maximizedValue || minimized != minimizedValue ||
                         fullscreen != fullscreenValue;
    maximized = maximizedValue;
    minimized = minimizedValue;
    fullscreen = fullscreenValue;
    if (changed) {
      damageAll();
      markFrameNeeded();
      notifyStateChanged();
    }
  }

  void systemAppearanceChanged() override {
    // The platform reports the event; the policy is Window::applySystemAppearance, so a backend
    // cannot diverge on what high contrast or reduced motion means.
    if (self == nullptr) return;
    const SystemAppearance next =
      platform != nullptr ? platform->systemAppearance() : SystemAppearance{};
    const bool changed = next.valid != systemAppearance.valid ||
                         next.highContrast != systemAppearance.highContrast ||
                         next.preferDark != systemAppearance.preferDark ||
                         next.reduceMotion != systemAppearance.reduceMotion ||
                         next.accentColor != systemAppearance.accentColor;
    self->applySystemAppearance(next);
    if (!changed) return;
    Window::Event event = makeEvent(Window::Event::Kind::AppearanceChanged);
    event.highContrast = highContrast;
    event.reduceMotion = next.reduceMotion;
    events.emit(event);
  }

  void platformOcclusionChanged(const bool visible) override {
    const bool nextOccluded = !visible;
    if (occluded == nextOccluded) return;
    occluded = nextOccluded;
    Window::Event event = makeEvent(Window::Event::Kind::OcclusionChanged);
    event.visible = visible;
    events.emit(event);
    if (!occluded) {
      // The last presented frame may be arbitrarily old; a hidden window that comes back redraws.
      damageAll();
      markFrameNeeded();
      if (platform != nullptr) platform->wake();
    }
  }

  void platformSafeAreaChanged(const Insets& insets) override {
    const bool changed = !hasReportedSafeArea || insets != reportedSafeArea;
    reportedSafeArea = insets;
    hasReportedSafeArea = true;
    if (changed) {
      Window::Event event = makeEvent(Window::Event::Kind::SafeAreaChanged);
      event.safeArea = insets;
      events.emit(event);
    }
    if (safeAreaHandler) safeAreaHandler(insets);
    layoutRoot();
  }

  void platformResized(const int newWidth, const int newHeight) override {
    applyClientSize(newWidth, newHeight);
  }

  /**
   * Remembers the geometry the window starts with.
   *
   * Seeding the caches after creation keeps the first platform notification -- a `WM_MOVE` during
   * `CreateWindowExW`, the map-time configure on X11, AppKit's initial placement -- from being
   * reported as a user move, while every later change still emits exactly once.
   */
  void seedReportedState() {
    if (platform == nullptr) return;
    const Rect bounds = platform->screenBounds();
    if (bounds.getWidth() > 0.0f && bounds.getHeight() > 0.0f) {
      reportedBounds = bounds;
      hasReportedBounds = true;
    }
    reportedActive = platform->isActive();
    hasReportedActive = true;
    reportedSafeArea = platform->safeAreaInsets();
    hasReportedSafeArea = true;
  }

  std::function<void(Insets)> safeAreaHandler;

  [[nodiscard]] CommandRegistry* commandRegistry() override {
    return &commands;
  }

  bool presentAsSheet(std::shared_ptr<Window> target, std::function<void(int)> completion) {
    if (target == nullptr || target.get() == self || target->mImpl == nullptr) return false;
    if (sheet != nullptr) return false;
    if (platform == nullptr || target->mImpl->platform == nullptr) return false;
    if (target->mImpl->sheetParent != nullptr || target->mImpl->sheet != nullptr) return false;
    sheet = target;
    sheetCompletion = std::move(completion);
    target->mImpl->sheetParent = self;
    target->mImpl->modal = true;
    // A sheet's content owns its surface; the native window around it must stay transparent so a
    // Dialog/panel can define the sheet's visual shape.
    target->setClearColor(Color::MakeRGBA8(0, 0, 0, 0));
    if (target->mImpl->platform != nullptr) {
      target->mImpl->platform->setWindowHost(*target->mImpl);
    }
    const bool native = platform->presentSheet(*target->mImpl->platform,
      [this](const int result) { finishSheet(result); });
    sheetNative = native;
    focusFirstSheetControl();
    target->requestFrame();
    if (!native) {
      // Headless and backends without native sheets get a modal transient fallback.
      target->mImpl->transientParent = self;
      if (target->mImpl->platform != nullptr) {
        target->mImpl->platform->setTransientFor(platform.get());
      }
      target->raise();
    }
    return true;
  }

  void finishSheet(const int result) {
    if (sheet == nullptr) return;
    std::shared_ptr<Window> finished = std::move(sheet);
    sheet.reset();
    sheetNative = false;
    auto callback = std::move(sheetCompletion);
    sheetCompletion = {};
    if (finished->mImpl != nullptr) {
      if (finished->mImpl->sheet != nullptr) finished->mImpl->dismissOwnSheet(0);
      finished->mImpl->sheetParent = nullptr;
      finished->mImpl->modal = false;
      finished->mImpl->transientParent = nullptr;
      if (finished->mImpl->platform != nullptr) {
        finished->mImpl->platform->setTransientFor(nullptr);
      }
    }
    if (callback) callback(result);
  }

  void dismissOwnSheet(const int result) {
    if (sheet == nullptr) return;
    // Nested sheets end before their parent; otherwise AppKit leaves the child attached.
    if (sheet->mImpl != nullptr && sheet->mImpl->sheet != nullptr) {
      sheet->mImpl->dismissOwnSheet(0);
    }
    if (sheetNative && platform != nullptr) {
      platform->dismissSheet(result);
    } else {
      finishSheet(result);
    }
  }

  void dismissSheet(const int result) {
    if (sheetParent != nullptr) {
      if (sheetParent->mImpl != nullptr) sheetParent->mImpl->dismissSheet(result);
      return;
    }
    dismissOwnSheet(result);
  }

  void focusFirstSheetControl() {
    if (sheet == nullptr || sheet->mImpl == nullptr || sheet->focusedLayer() != nullptr) return;
    const std::shared_ptr<Layer>& root = sheet->root();
    if (root == nullptr) return;
    Layer* candidate = nullptr;
    const auto visit = [&candidate](const auto& self, Layer& layer) -> void {
      if (candidate != nullptr || !layer.visible() || !layer.inputEnabled()) return;
      if (layer.focusable()) {
        candidate = &layer;
        return;
      }
      for (const auto& child: layer.children()) self(self, *child);
    };
    visit(visit, *root);
    if (candidate != nullptr) sheet->focusLayer(candidate);
  }

  void tickSheet() {
    if (sheet == nullptr || sheet->mImpl == nullptr) return;
    WindowImpl& child = *sheet->mImpl;
    if (!child.running || child.platform == nullptr) return;
    const bool animating = child.root != nullptr && child.root->hasRunningAnimation();
    const bool limitPending = child.options.frameLimit > 0 &&
                              child.frameCount < child.options.frameLimit;
    bool wanted = child.policy == FramePolicy::Continuous || animating || limitPending;
    if (!wanted && !child.occluded) {
      wanted = child.frameWanted.exchange(false, std::memory_order_acq_rel);
    }
    if (wanted && !child.occluded) child.renderFrame();
    child.tickSheet();
  }

  [[nodiscard]] bool canClose() const override {
    return !closeRequested || closeRequested();
  }

  void requestClose() override {
    if (sheetParent != nullptr) {
      if (sheetParent->mImpl != nullptr) sheetParent->mImpl->dismissSheet(0);
      return;
    }
    if (sheet != nullptr) {
      dismissSheet(0);
      return;
    }
    if (closePending) return;
    if (closeRequestHandler) {
      closePending = true;
      closeRequestHandler([this](const bool allow) {
        if (!closePending) return;
        closePending = false;
        if (allow) closeWindow();
      });
      return;
    }
    if (!canClose()) return;
    closeWindow();
  }

  void closeWindow() override {
    running = false;
  }

  void renderFrameNow() override {
    if (platform == nullptr || !running) return;
    if (inFrame) {
      markFrameNeeded();
      return;
    }
    markFrameNeeded();
    // The caller is a platform loop the user is interacting with (Win32's resize timer, AppKit's
    // live resize): draw immediately rather than sleeping for the display deadline.
    renderFrame(false);
  }

  void requestFrame() override {
    if (platform == nullptr || !running) return;
    // Platform callbacks must not re-enter renderFrame: mark the request and wake the loop. The
    // OnDemand loop is the single place that decides to produce a frame.
    markFrameNeeded();
    platform->wake();
  }

  [[nodiscard]] Layer* focusedLayer() const override {
    return focused;
  }

  WindowHit dispatchHitTest(const Point point) override {
    // The platform boundary is device pixels, the same unit as `width`/`height`: a backend converts
    // its native coordinates once (Cocoa points * dpiScale, X11/Win32 raw client pixels) and every
    // backend then agrees with the metric-free geometry here. The chrome metrics are scaled with
    // `uiScale`, so the hit test runs in logical space and converts the point back.
    const float ui = uiScale > 0.0f ? uiScale : 1.0f;
    return resolveChromeHit(*this, Point{ point.x / ui, point.y / ui });
  }

  bool dispatchCaptionControlAt(const Point point) override {
    // Same layer-first rule as the chrome hit test, but without the geometric fallback and without
    // looking at the effective decorations: macOS reports `System` while still letting an
    // application draw controls in the titlebar band.
    const float ui = uiScale > 0.0f ? uiScale : 1.0f;
    return layerHandlesPoint(Point{ point.x / ui, point.y / ui });
  }

  /**
   * Layer-first half of the chrome hit test: true when a layer that handles input owns the point.
   *
   * A press on a non-passive layer belongs to the application; only passive decoration falls
   * through to the caption/border geometry. Shared by `dispatchHitTest` and the titlebar-overlay
   * probe.
   */
  [[nodiscard]] bool layerHandlesPoint(const Point logical) const {
    if (root == nullptr) return false;
    for (Layer* layer = root->hitTest(logical); layer != nullptr; layer = layer->parent()) {
      if (layer == root.get()) break;
      if (!layer->passive()) return true;
    }
    return false;
  }

  bool surroundingText(std::string* text, size_t* cursor, size_t* anchor) override {
    if (text == nullptr || cursor == nullptr || anchor == nullptr) return false;
    for (Layer* layer = focused; layer != nullptr; layer = layer->parent()) {
      if (auto* input = dynamic_cast<TextInput*>(layer)) {
        *text = input->text();
        *cursor = input->cursor();
        *anchor = input->selectionAnchor();
        return true;
      }
    }
    return false;
  }

  [[nodiscard]] Rect imeCursorRect() const override {
    return focused != nullptr ? focused->imeCursorRect() : Rect{};
  }

  /**
   * Records one frame on this thread and hands it to the render host.
   *
   * The recorder deliberately has no device context: the `DrawList` it produces is the packet, and
   * the render thread owns the device that will later upload and submit it. `Canvas::isRecording()`
   * was separated from `gpuContext()` so the per-layer cache and `drawExternalImage` still work on
   * this path.
   */
  /** Queues a task for the UI loop; used by the render thread's presentation callback. */
  void queueUiTask(std::function<void()> task) {
    if (!task) return;
    {
      const std::lock_guard<std::mutex> lock(taskMutex);
      tasks.push_back(std::move(task));
    }
    if (platform != nullptr) platform->wake();
  }

  /** The host options for this window's native/offscreen target. */
  host::ThreadedRenderHost::Options threadedOptions() const {
    host::ThreadedRenderHost::Options hostOptions;
    hostOptions.width = static_cast<uint32_t>(width);
    hostOptions.height = static_cast<uint32_t>(height);
    hostOptions.rendererApi = options.rendererApi;
    hostOptions.nativeWindow = platform != nullptr ? platform->nativeWindow() : nullptr;
    switch (options.outputColorSpace) {
      case OutputColorSpace::DisplayP3:
        hostOptions.outputColorSpace = backend::SwapchainColorSpace::DisplayP3;
        break;
      case OutputColorSpace::ExtendedLinearP3:
        hostOptions.outputColorSpace = backend::SwapchainColorSpace::ExtendedLinearP3;
        break;
      case OutputColorSpace::Hdr10Pq:
        hostOptions.outputColorSpace = backend::SwapchainColorSpace::Hdr10Pq;
        break;
      case OutputColorSpace::Srgb:
      default:
        if (options.hdrOutput) hostOptions.outputColorSpace = backend::SwapchainColorSpace::Hdr10Pq;
        break;
    }
    if (platform != nullptr) {
      const graphics::gpu::NativeDisplay native = platform->nativeDisplay();
      hostOptions.nativeDisplay = native.display;
      switch (native.kind) {
        case graphics::gpu::NativeDisplayKind::Windows:
          hostOptions.nativeWindowKind = host::ThreadedRenderHost::NativeWindowKind::Windows;
          break;
        case graphics::gpu::NativeDisplayKind::X11:
          hostOptions.nativeWindowKind = host::ThreadedRenderHost::NativeWindowKind::X11;
          break;
        case graphics::gpu::NativeDisplayKind::Wayland:
          hostOptions.nativeWindowKind = host::ThreadedRenderHost::NativeWindowKind::Wayland;
          break;
        case graphics::gpu::NativeDisplayKind::MacOS:
          // The Cocoa backend hands over a CAMetalLayer; the Metal window surface presents into it.
          hostOptions.nativeWindowKind = host::ThreadedRenderHost::NativeWindowKind::Cocoa;
          break;
        case graphics::gpu::NativeDisplayKind::Unknown:
        default:
          hostOptions.nativeWindowKind = host::ThreadedRenderHost::NativeWindowKind::Unknown;
          break;
      }
    }
    hostOptions.label = options.headless ? "ui-headless-threaded" : "ui-window-threaded";
    hostOptions.jobSystem = options.jobSystem;
    return hostOptions;
  }

  /**
   * Recreates the render target after a device/surface loss.
   *
   * Owned host: full host teardown/rebuild, because the render thread owns the device and surface, so
   * stopping it first guarantees no resource is used after the old device is gone. Shared host: the
   * host rebuild is a session-wide operation (`Application::recoverRenderDevice`); a single window
   * only asks the host to recover and then refreshes its own capabilities.
   */
  bool recoverDevice() {
    if (platform == nullptr) return false;
    if (threadedHost != nullptr) {
      if (!ownsThreadedHost) {
        diagnostics = "shared render host recovery is a session-wide operation, not a window one";
        return false;
      }
      threadedHost.reset();
      auto replacement = std::make_unique<host::ThreadedRenderHost>(threadedOptions());
      if (!replacement->waitForReady()) {
        diagnostics = replacement->diagnostics();
        return false;
      }
      threadedHost = std::move(replacement);
      renderWindowId = threadedHost->primaryTarget();
      threadedHost->setPresentationCallback(
        [impl = this](const FrameCompletion& completion) {
          impl->onPacketPresented(completion);
        });
      capabilities = std::make_shared<const RendererCapabilities>(
        threadedHost->capabilitiesFor(renderWindowId));
      if (deviceHandle != nullptr) deviceHandle->invalidate();
      deviceHandle.reset();
      ++recoveryCount;
      running = true;
      diagnostics.clear();
      if (root != nullptr) root->onDeviceRecovered();
      layoutRoot();
      return true;
    }
    if (!platform->recreate()) {
      diagnostics = platform->diagnostics();
      return false;
    }
    ++recoveryCount;
    running = true;
    diagnostics.clear();
    if (deviceHandle != nullptr) deviceHandle->invalidate();
    deviceHandle.reset();
    // A new device may have different limits, so the snapshot is re-probed with it rather than kept
    // from the old one.
    capabilities = std::make_shared<const RendererCapabilities>(
      platform->device() != nullptr
        ? queryRendererCapabilities(platform->device(), true, platform->sampleCount())
        : RendererCapabilities::raster());
    if (root != nullptr) root->onDeviceRecovered();
    layoutRoot();
    return true;
  }

  /** Refreshes this window after the shared host rebuilt its device. */
  bool recoverFromSharedHost() {
    if (threadedHost == nullptr) return false;
    capabilities = std::make_shared<const RendererCapabilities>(
      threadedHost->capabilitiesFor(renderWindowId));
    if (deviceHandle != nullptr) deviceHandle->invalidate();
    deviceHandle.reset();
    ++recoveryCount;
    running = true;
    diagnostics.clear();
    if (root != nullptr) root->onDeviceRecovered();
    layoutRoot();
    return true;
  }

  /** Called on the render thread after a packet is presented (or fails). */
  void onPacketPresented(const FrameCompletion& completion) {
    struct Presented {
      uint64_t windowId = 0;
      uint64_t sequence = 0;
      double presentMilliseconds = 0.0;
      std::chrono::steady_clock::time_point submittedAt{};
      std::chrono::steady_clock::time_point presentedAt{};
      bool presented = false;
      bool failed = false;
    } frame;
    frame.windowId = completion.windowId;
    frame.sequence = completion.sequence;
    frame.presentMilliseconds = completion.presentMilliseconds;
    frame.submittedAt = completion.submittedAt;
    frame.presentedAt = completion.presentedAt;
    frame.presented = completion.presented.load(std::memory_order_acquire);
    frame.failed = completion.failed.load(std::memory_order_acquire);
    queueUiTask([this, frame] {
      if (frame.windowId != 0 && frame.windowId != renderWindowId) return;
      if (frame.failed) {
        diagnostics = threadedHost != nullptr
                        ? threadedHost->diagnostics()
                        : "the render host failed a frame";
        // Unlike the immediate path, an asynchronous submit never makes `renderFrame()` return false,
        // so a failed present is the only device-lost signal this path gets. Recover once, on the UI
        // thread, instead of leaving the window stuck on a dead device.
        if (!recoveryInFlight && threadedHost != nullptr) {
          recoveryInFlight = true;
          bool recovered = false;
          if (ownsThreadedHost) {
            recovered = recoverDevice();
          } else if (threadedHost->recover()) {
            recovered = recoverFromSharedHost();
          }
          recoveryInFlight = false;
          if (recovered) {
            diagnostics.clear();
            markFrameNeeded();
          }
        }
        return;
      }
      if (frame.presented && platform != nullptr) {
        // Threaded host: the render thread presented the first frame; show the window on the UI
        // thread so it never comes up on an uninitialised client area.
        platform->showAfterFirstPresent();
      }
      if (clock != nullptr && frame.presented) {
        clock->onFramePresented(frame.presentedAt);
        auto milliseconds = [](const std::chrono::steady_clock::duration duration) {
          return std::chrono::duration<double, std::milli>(duration).count();
        };
        timings.present = frame.presentMilliseconds;
        if (frame.submittedAt != std::chrono::steady_clock::time_point{}) {
          timings.total = milliseconds(frame.presentedAt - frame.submittedAt);
          lastFrameMilliseconds = timings.total;
          totalFrameMilliseconds += timings.total;
        }
        notifyFrameCallbacks();
      }
    });
  }

  bool renderThreadedFrame() {
    uiAffinity.assertCurrentThread("Window::renderFrame (render thread)");
    if (threadedHost == nullptr || !running || inFrame) return false;
    struct FrameGuard {
      bool& flag;
      ~FrameGuard() { flag = false; }
    } guard{ inFrame };
    inFrame = true;
    frameWanted.store(false, std::memory_order_release);
    Layer::resetRepaintedBoundaries();
    Layer::resetCulledLayers();
    Layer::resetFrameListBytes();
    const auto frameStart = std::chrono::steady_clock::now();
    clock->requestFrame(std::max(clock->expectedPresentTime(), frameStart));
    if (!clock->waitForFrame()) return false;
    clock->onFrameStarted();
    countDirtyNodes();

    graphics::gpu::Recorder recorder(static_cast<int>(width), static_cast<int>(height), nullptr,
      "ui-thread-frame");
    graphics::Canvas& recorderCanvas = recorder.canvas();
    std::vector<ContentFrame> contentFrames;
    std::vector<ContentHost::FrameFence> contentFences;
    const auto updateStart = std::chrono::steady_clock::now();
    if (root != nullptr) {
      root->onFrame(clock->expectedPresentTime());
    }
    const auto layoutStart = std::chrono::steady_clock::now();
    if (root != nullptr) {
      if (root->needsLayout()) {
        root->measureWithConstraints(Constraints::tight(logicalSize()));
        root->layout();
      } else if (root->subtreeNeedsLayout()) {
        root->layout();
      }
    }
    // The overlay is a second tree: the page layout never touches it, so its own dirty flag is what
    // decides when it needs a new layout pass.
    if (userOverlay != nullptr && userOverlay->needsLayout()) {
      userOverlay->measureWithConstraints(Constraints::tight(logicalSize()));
      userOverlay->layout();
    }
    const auto layoutEnd = std::chrono::steady_clock::now();
    const auto drawStart = layoutEnd;
    bool damaged = false;
    const Rect frameDamage = computeFrameDamage(&damaged);
    if (damaged) {
      // The packet carries the same damage the immediate path would present with; the render thread
      // loads the persistent target and scissors to it instead of clearing the page.
      graphics::Paint clear;
      clear.color = options.clearColor;
      clear.style = graphics::Paint::Style::kFill;
      clear.blendMode = graphics::BlendMode::kSrc;
      recorderCanvas.drawRect(frameDamage, clear);
    } else {
      recorderCanvas.clear(options.clearColor);
    }
    const auto paintStart = std::chrono::steady_clock::now();
    Layer::resetRepaintedBoundaries();
    Layer::resetCulledLayers();
    Layer::resetFrameListBytes();
    std::vector<RenderContext::PlannedItem> plannedItems;
    if (root != nullptr) {
      recorderCanvas.save();
      recorderCanvas.scale(uiScale);
      Canvas uiCanvas = detail::makeCanvas(recorderCanvas);
      RenderContext context(uiCanvas, uiScale, textCache,
        Size{ static_cast<float>(width), static_cast<float>(height) }, capabilities);
      context.setOpaque(options.clearColor.alpha >= 1.0f);
      context.setContentSink(&contentFrames, &contentFences);
      // ## The render thread can take the lists instead of a flattened recording
      //
      // Same rule as the immediate path: only when the tree has boundaries, the platform can take lists
      // and the plan is enabled. Everything else records the whole tree as before, which is the packet an
      // ordinary frame has always carried.
      const bool planMode = Window::framePlanEnabled() && platform->supportsBoundarySubmission() &&
                            root != nullptr && root->subtreeHasBoundary();
      if (planMode) context.setPlanSink(&plannedItems);
      Layer::beginAnimationFrame();
      root->draw(context);
      if (auto background = context.takeHdrBackground(); background.has_value()) {
        platform->setHdrBackground(*background);
        layerBackgroundActive = true;
      } else if (layerBackgroundActive) {
        // The view that supplied the background is gone. Leaving the surface's background in place
        // would keep its owner alive -- for a TextureView that is the FrameTexture ring, and every
        // imported IOSurface behind it -- until the window closed.
        platform->clearHdrBackground();
        layerBackgroundActive = false;
      }
      if (planMode) {
        const auto collectOverlay = [&](Layer* overlay) {
          if (overlay == nullptr || !overlay->visible()) return;
          if (overlay->borrowRecording().empty() || overlay->subtreeNeedsPaint()) {
            const Size size{ static_cast<float>(width), static_cast<float>(height) };
            overlay->adoptRecording(overlay->recordInto(size, uiScale));
          }
        };
        if (candidates != nullptr && candidates->visible()) {
          placeCandidates();
          collectOverlay(candidates.get());
        }
        collectOverlay(userOverlay.get());
      } else {
        if (candidates != nullptr && candidates->visible()) {
          placeCandidates();
          candidates->draw(context);
        }
        // The overlay is a second tree above the page and above popups, so it never joins the page layout.
        if (userOverlay != nullptr) userOverlay->draw(context);
      }
      recorderCanvas.restore();
    }

    const auto paintEnd = std::chrono::steady_clock::now();
    auto recorded = recorder.finish();
    auto commands = std::make_shared<const graphics::gpu::DrawList>(std::move(recorded));
    FramePacket packet;
    packet.sequence = ++frameSequence;
    packet.windowId = renderWindowId;
    packet.commands = std::move(commands);
    // The lent lists travel in paint order after the content, and the packet presents them as one frame.
    for (const RenderContext::PlannedItem& planned: plannedItems) {
      for (const std::shared_ptr<const graphics::gpu::DrawList>& list: planned.layer->borrowRecording()) {
        if (list == nullptr) continue;
        FrameBoundaryList boundary;
        boundary.list = list;
        boundary.clip = planned.clip;
        boundary.translation = planned.translation;
        packet.boundaries.push_back(std::move(boundary));
      }
    }
    lastFramePlanItems = static_cast<uint32_t>(packet.boundaries.size());
    lastFrameCompositeItems = static_cast<uint32_t>(plannedItems.size());
    lastFrameLentBytes = Layer::lentListBytes();
    lastFramePresentItems = lastFramePlanItems == 0 ? 1u : lastFramePlanItems + 1u;
    packet.damage = damaged ? frameDamage : Rect{};
    packet.pixelSize = Size{ static_cast<float>(width), static_cast<float>(height) };
    packet.uiScale = uiScale;
    packet.contentFrames = std::move(contentFrames);
    packet.fences = std::move(contentFences);
    packet.completion = std::make_shared<FrameCompletion>();
    packet.completion->submittedAt = frameStart;
    if (!threadedHost->submit(std::move(packet))) {
      diagnostics = threadedHost->diagnostics();
      return false;
    }
    // The packet owns what the frame needed; the accumulated damage has been consumed.
    clearFrameDamage();

    const auto frameEnd = std::chrono::steady_clock::now();
    auto milliseconds = [](const std::chrono::steady_clock::duration duration) {
      return std::chrono::duration<double, std::milli>(duration).count();
    };
    timings.update = milliseconds(drawStart - updateStart);
    timings.layout = milliseconds(layoutEnd - layoutStart);
    timings.draw = milliseconds(frameEnd - drawStart);
    timings.paint = milliseconds(paintEnd - paintStart);
    timings.present = 0.0;
    timings.total = milliseconds(frameEnd - frameStart);
    timings.valid = true;
    lastRepaintedBoundaries = Layer::repaintedBoundaries();
    lastCulledLayers = Layer::culledLayers();
    lastFrameListBytes = Layer::frameListBytes();
    lastFramePlanItemsShown = lastFramePlanItems;
    lastFrameCompositeItemsShown = lastFrameCompositeItems;
    lastFrameLentBytesShown = lastFrameLentBytes;
    lastFramePresentItemsShown = lastFramePresentItems;
    lastFramePlanItems = 0;
    lastFrameCompositeItems = 0;
    lastFrameLentBytes = 0;
    lastFramePresentItems = 0;
    lastDamageRatio = damaged
                        ? (frameDamage.getWidth() * frameDamage.getHeight()) /
                          std::max(1.0f, static_cast<float>(width) * static_cast<float>(height))
                        : 0.0;
    ++frameCount;
    lastFrameMilliseconds = timings.total;
    totalFrameMilliseconds += timings.total;
    // Presentation timing and `FrameClock::onFramePresented` arrive from the render thread's
    // completion callback, which `Window::post` marshals onto this thread.
    return true;
  }

  /**
   * Records and presents one frame.
   *
   * @param pace false for a frame the user is actively waiting on (a live-resize tick). The frame
   *        clock's normal job is to start a frame just before its display deadline; during a resize
   *        that wait serialises the window server's own loop, so an interactive frame is drawn as
   *        soon as it is asked for. `renderFrameNow` is the only caller allowed to skip it.
   */
  /**
   * Renders and presents one frame, retrying once when the swapchain went stale.
   *
   * A compositor can reconfigure a surface between the acquire and the swap -- a Wayland window that
   * maps while its configure is still in flight presents OutOfDate on its very first frame. The
   * platform rebuilds the swapchain and asks for one immediate retry; dropping the frame instead
   * would leave a freshly mapped window blank, and ending the run (the old behaviour) closed the
   * application on a resize race.
   */
  bool renderFrame(const bool pace = true) {
    staleFrameRetryPending = false;
    if (renderFrameOnce(pace)) return true;
    if (!staleFrameRetryPending) return false;
    staleFrameRetryPending = false;
    return renderFrameOnce(false);
  }

  bool renderFrameOnce(const bool pace) {
    uiAffinity.assertCurrentThread("Window::renderFrame");
    if (platform == nullptr || !running || inFrame) return false;
    if (threadedHost != nullptr) return renderThreadedFrame();
    struct FrameGuard {
      bool& flag;
      ~FrameGuard() { flag = false; }
    } guard{ inFrame };
    inFrame = true;
    frameWanted.store(false, std::memory_order_release);
    Layer::resetRepaintedBoundaries();
    Layer::resetCulledLayers();
    Layer::resetFrameListBytes();
    const auto frameStart = std::chrono::steady_clock::now();
    const auto deadline = std::max(clock->expectedPresentTime(), frameStart);
    clock->requestFrame(deadline);
    bool waitForDisplay = pace;
    // Diagnostic switch for A/B profiling: `CORAL_UI_NO_FRAME_PACING=1` removes the display-deadline
    // wait so a frame's own cost can be measured without the clock's pacing.
    if (const char* noPacing = std::getenv("CORAL_UI_NO_FRAME_PACING");
      noPacing != nullptr && std::strcmp(noPacing, "0") != 0) {
      waitForDisplay = false;
    }
    if (waitForDisplay) {
      if (!clock->waitForFrame()) return false;
    }
    clock->onFrameStarted();
    countDirtyNodes();

    // A clean subtree can replay the last canvas recording. The timing split is honest: no update and
    // no draw work happened, only the present.
    if (platform->supportsRetainedFrames() && root != nullptr && !root->subtreeNeedsPaint() &&
        (userOverlay == nullptr || !userOverlay->subtreeNeedsPaint()) &&
        !hasDamage && !root->hasRunningAnimation()) {
      const auto retainedNow = std::chrono::steady_clock::now();
      if (lastRetainedPresent != std::chrono::steady_clock::time_point{} &&
          retainedNow - lastRetainedPresent < std::chrono::milliseconds(100)) {
        return true;
      }
      lastRetainedPresent = retainedNow;
      const auto retainedStart = retainedNow;
      if (platform->presentRetained()) {
        const auto retainedEnd = std::chrono::steady_clock::now();
        timings.update = 0.0;
        timings.layout = 0.0;
        timings.draw = 0.0;
        timings.paint = 0.0;
        timings.present = std::chrono::duration<double, std::milli>(retainedEnd - retainedStart).count();
        timings.total = std::chrono::duration<double, std::milli>(retainedEnd - frameStart).count();
        timings.valid = true;
        // A retained replay re-recorded nothing, so the counters describe this frame, not the last one
        // that happened to record.
        lastRepaintedBoundaries = 0;
        lastCulledLayers = 0;
        lastFrameListBytes = 0;
        lastDamageRatio = 0.0;
        clock->onFramePresented(retainedEnd);
        ++frameCount;
        lastFrameMilliseconds = timings.total;
        totalFrameMilliseconds += timings.total;
        notifyFrameCallbacks();
        return true;
      }
    }

    graphics::Canvas* canvas = platform->beginFrame();
    if (canvas == nullptr) {
      diagnostics = platform->diagnostics();
      if (diagnostics.empty()) diagnostics = "the platform did not begin a frame";
      if (std::getenv("CORAL_UI_PRESENT_DEBUG") != nullptr) {
        std::fprintf(stderr, "coral: begin frame failed: %s\n", diagnostics.c_str());
      }
      // A live resize invalidates the swapchain repeatedly. Ending the run loop here closed the
      // application on a size change; retry once the window manager has delivered another Configure,
      // and let the normal error path take over if the failure outlives the resize.
      if (std::getenv("CORAL_UI_PRESENT_DEBUG") != nullptr) {
        std::fprintf(stderr, "coral: frame not presented: %s (resizing=%d)\n", diagnostics.c_str(),
          platform->isInteractivelyResizing() ? 1 : 0);
      }
      if (platform->isInteractivelyResizing()) {
        markFrameNeeded();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        return true;
      }
      // A stale swapchain is transient: the platform has already rebuilt it, and the caller renders
      // the frame again instead of treating the window as dead.
      if (platform->takeStaleFrameRetry()) {
        staleFrameRetryPending = true;
        return false;
      }
      running = false;
      return false;
    }

    const auto updateStart = std::chrono::steady_clock::now();
    ensureOverlaysAttached();
    if (root != nullptr) {
      // Animations sample the frame's expected present time, not the wall clock at which the UI
      // thread happened to wake: a late vblank then advances the animation once rather than
      // accumulating the scheduling jitter into the next frame.
      root->onFrame(clock->expectedPresentTime());
    }
    const auto layoutStart = std::chrono::steady_clock::now();
    if (root != nullptr) {
      // A layout boundary can absorb a change below it: the root then only needs a layout pass, not a
      // fresh measurement of the whole tree.
      if (root->needsLayout()) {
        root->measureWithConstraints(Constraints::tight(logicalSize()));
        root->layout();
      } else if (root->subtreeNeedsLayout()) {
        root->layout();
      }
    }
    if (userOverlay != nullptr) {
      if (userOverlay->needsLayout()) {
        userOverlay->measureWithConstraints(Constraints::tight(logicalSize()));
        userOverlay->layout();
      } else if (userOverlay->subtreeNeedsLayout()) {
        userOverlay->layout();
      }
    }
    const auto layoutEnd = std::chrono::steady_clock::now();

    const auto drawStart = std::chrono::steady_clock::now();

    bool damaged = false;
    const Rect frameDamage = computeFrameDamage(&damaged);
    // R3's frame: a platform that can take boundary lists gets the tree recorded without them, and the
    // lists are handed over afterwards. It is only worth taking when the tree actually has boundaries --
    // without them the frame is one list and the root keeps its recording, which is the cheaper shape.
    // A plan frame repaints the whole target even when only part of it changed: the lists it lends are
    // whole-list submissions, so a scissored present would cut them.
    const bool planMode = Window::framePlanEnabled() && platform->supportsBoundarySubmission() &&
                          root != nullptr && root->subtreeHasBoundary();

    if (damaged && !planMode) {
      // Load the old target outside the damage; the clear covers only the dirty rectangle and the
      // renderer scissor keeps every draw and composite inside it.
      graphics::Paint clear;
      clear.color = options.clearColor;
      clear.style = graphics::Paint::Style::kFill;
      clear.blendMode = graphics::BlendMode::kSrc;
      canvas->drawRect(frameDamage, clear);
    } else {
      canvas->clear(options.clearColor);
    }
    const auto paintStart = std::chrono::steady_clock::now();
    Layer::resetRepaintedBoundaries();
    Layer::resetCulledLayers();
    Layer::resetFrameListBytes();
    std::vector<RenderContext::PlannedItem> plannedItems;
    if (root != nullptr) {
      canvas->save();
      canvas->scale(uiScale);
      Canvas uiCanvas = detail::makeCanvas(*canvas);
      RenderContext context(uiCanvas, uiScale, textCache,
        Size{ static_cast<float>(width), static_cast<float>(height) }, capabilities);
      context.setOpaque(options.clearColor.alpha >= 1.0f);
      if (planMode) context.setPlanSink(&plannedItems);
      Layer::beginAnimationFrame();
      root->draw(context);
      if (auto background = context.takeHdrBackground(); background.has_value()) {
        platform->setHdrBackground(*background);
        layerBackgroundActive = true;
      } else if (layerBackgroundActive) {
        // The view that supplied the background is gone. Leaving the surface's background in place
        // would keep its owner alive -- for a TextureView that is the FrameTexture ring, and every
        // imported IOSurface behind it -- until the window closed.
        platform->clearHdrBackground();
        layerBackgroundActive = false;
      }
      if (planMode) {
        // ## The overlays are items of their own, and the last ones
        //
        // They paint above every boundary, and a plan frame submits the boundary lists *after* the content
        // list -- so an overlay flattened into the content would be covered by the panels it hangs over.
        // Recording each one into its own list and appending it keeps the paint order the window means:
        // page content, the boundaries in paint order, then the overlays.

        const auto collectOverlay = [&](Layer* overlay) {
          if (overlay == nullptr || !overlay->visible()) return;
          // Recorded only when it has no current list -- exactly the rule the scroll viewport uses. An
          // overlay that is recorded every frame would re-record whatever it hosts, which on the editor
          // scene is the page itself.
          if (overlay->borrowRecording().empty() || overlay->subtreeNeedsPaint()) {
            const Size size{ static_cast<float>(width), static_cast<float>(height) };
            overlay->adoptRecording(overlay->recordInto(size, uiScale));
          }
          if (overlay->borrowRecording().empty()) return;
          RenderContext::PlannedItem item;
          item.layer = overlay;
          item.translation = Point{ overlay->bounds().getLeft() * uiScale,
                                    overlay->bounds().getTop() * uiScale };
          plannedItems.push_back(item);
        };
        if (candidates != nullptr && candidates->visible()) {
          placeCandidates();
          collectOverlay(candidates.get());
        }
        if (userOverlay != nullptr) collectOverlay(userOverlay.get());
      } else {
        if (candidates != nullptr && candidates->visible()) {
          placeCandidates();
          candidates->draw(context);
        }
        if (userOverlay != nullptr) userOverlay->draw(context);
      }
      canvas->restore();
    }
    const auto paintEnd = std::chrono::steady_clock::now();

    const auto presentStart = std::chrono::steady_clock::now();
    bool presented = false;
    if (planMode && !plannedItems.empty()) {
      std::vector<graphics::gpu::Surface::ListItem> items;
      for (const RenderContext::PlannedItem& planned: plannedItems) {
        if (planned.list != nullptr) {
          // A container's own paint travels as its own list (the viewport's scrollbar, which must end up
          // above the content it lends).
          graphics::gpu::Surface::ListItem item;
          item.list = planned.list;
          item.translation = planned.translation;
          item.clip = planned.clip;
          items.push_back(std::move(item));
          continue;
        }
        // Otherwise the list is the layer's own: a composited container records its child elsewhere and
        // hands the result back through `Layer::adoptRecording`, so the borrow returns it unchanged.
        for (const std::shared_ptr<const graphics::gpu::DrawList>& list: planned.layer->borrowRecording()) {
          if (list == nullptr) continue;
          graphics::gpu::Surface::ListItem item;
          item.list = list;
          item.translation = planned.translation;
          item.clip = planned.clip;
          items.push_back(std::move(item));
        }
      }
      if (!items.empty() && platform->presentBoundaries(items)) {
        presented = true;
        lastFramePlanItems = static_cast<uint32_t>(items.size());
        lastFrameCompositeItems = static_cast<uint32_t>(plannedItems.size());
        lastFrameLentBytes = Layer::lentListBytes();
        lastFramePresentItems = lastFramePlanItems + 1u;

      } else {
        // The platform declined after the content was already recorded without the boundaries. Fold
        // them back into the canvas rather than presenting a frame with holes in it.
        Canvas foldCanvas = detail::makeCanvas(*canvas);
        for (const graphics::gpu::Surface::ListItem& item: items) {
          detail::nativeCanvas(foldCanvas).appendRecording(*item.list);
        }
      }
    }
    if (!presented) {
      // A frame that was not assembled from lists is one list on the device, and it lent nothing.
      if (!planMode) {
        lastFrameCompositeItems = 0;
        lastFrameLentBytes = 0;
        lastFramePresentItems = 1;
      }

      if (damaged && !planMode) {
        presented = platform->presentDamage(frameDamage);
        if (!presented) presented = platform->present();
      } else {
        presented = platform->present();
      }
    }
    clearFrameDamage();
    if (!presented) {
      diagnostics = platform->diagnostics();
      if (diagnostics.empty()) {
        diagnostics = damaged
                        ? "the platform did not present the damage frame"
                        : "the platform did not present the frame";
      }
      if (std::getenv("CORAL_UI_PRESENT_DEBUG") != nullptr) {
        std::fprintf(stderr, "coral: frame not presented: %s (resizing=%d)\n", diagnostics.c_str(),
          platform->isInteractivelyResizing() ? 1 : 0);
      }
      if (platform->isInteractivelyResizing()) {
        markFrameNeeded();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        return true;
      }
      // A stale swapchain is transient: the platform has already rebuilt it, and the caller renders
      // the frame again instead of treating the window as dead.
      if (platform->takeStaleFrameRetry()) {
        staleFrameRetryPending = true;
        return false;
      }
      running = false;
      return false;
    }
    const auto frameEnd = std::chrono::steady_clock::now();
    auto milliseconds = [](const std::chrono::steady_clock::duration duration) {
      return std::chrono::duration<double, std::milli>(duration).count();
    };
    timings.update = milliseconds(drawStart - updateStart);
    timings.layout = milliseconds(layoutEnd - layoutStart);
    timings.draw = milliseconds(presentStart - drawStart);
    timings.paint = milliseconds(paintEnd - paintStart);
    timings.present = milliseconds(frameEnd - presentStart);
    timings.total = milliseconds(frameEnd - frameStart);
    timings.valid = true;
    lastRepaintedBoundaries = Layer::repaintedBoundaries();
    lastCulledLayers = Layer::culledLayers();
    lastFrameListBytes = Layer::frameListBytes();
    lastFramePlanItemsShown = lastFramePlanItems;
    lastFrameCompositeItemsShown = lastFrameCompositeItems;
    lastFrameLentBytesShown = lastFrameLentBytes;
    lastFramePresentItemsShown = lastFramePresentItems;
    lastFramePlanItems = 0;
    lastFrameCompositeItems = 0;
    lastFrameLentBytes = 0;
    lastFramePresentItems = 0;
    lastDamageRatio = damaged
                        ? (frameDamage.getWidth() * frameDamage.getHeight()) /
                          std::max(1.0f, static_cast<float>(width) * static_cast<float>(height))
                        : 0.0;

    clock->onFramePresented(frameEnd);
    ++frameCount;
    lastFrameMilliseconds = timings.total;
    totalFrameMilliseconds += timings.total;
    notifyFrameCallbacks();
    return true;
  }
};

namespace {
/** -1 follows the environment, 0 forces off, 1 forces on (tests and the benchmark A/B need forcing). */
std::atomic<int> gFramePlanOverride{ -1 };
} // namespace anonymous

void Window::setFramePlanEnabled(const bool enabled) noexcept {
  gFramePlanOverride.store(enabled ? 1 : 0, std::memory_order_release);
}

int Window::framePlanOverride() noexcept {
  return gFramePlanOverride.load(std::memory_order_acquire);
}

void Window::setFramePlanOverride(const int value) noexcept {
  gFramePlanOverride.store(value, std::memory_order_release);
}

Window::FramePlanScope::FramePlanScope(const bool enabled) noexcept
  : mPrevious(Window::framePlanOverride()) {
  Window::setFramePlanOverride(enabled ? 1 : 0);
}

Window::FramePlanScope::~FramePlanScope() {
  Window::setFramePlanOverride(mPrevious);
}

bool Window::framePlanEnabled() noexcept {
  // On unless asked off. R11 turned the viewport's content into per-band lists: a frame now submits the
  // one or two bands it overlaps instead of the whole content, and a scrolled viewport no longer asks
  // for a layout, so the plan frame is both the cheapest and the most local shape. `CORAL_UI_FRAME_PLAN=0`
  // still restores the merged frame, and the window-platform path keeps its own opt-in
  // (`CORAL_UI_FRAME_PLAN_WINDOW`) until the three platforms have been smoke-tested.
  const int overrideValue = gFramePlanOverride.load(std::memory_order_acquire);
  if (overrideValue >= 0) return overrideValue != 0;
  static const bool initial = [] {
    const char* value = std::getenv("CORAL_UI_FRAME_PLAN");
    return value == nullptr || std::strcmp(value, "0") != 0;
  }();
  return initial;
}

Window::Window(std::unique_ptr<WindowImpl> impl) : mImpl(std::move(impl)) {
  if (mImpl == nullptr) return;
  mImpl->self = this;
  // A window starts with whatever the system says: high contrast, the light/dark preference and the
  // animation policy are all read here, and the platform reports a change when they move.
  applySystemAppearance(mImpl->platform != nullptr
                          ? mImpl->platform->systemAppearance()
                          : SystemAppearance{});
  // Route this window's accessibility events to its own platform. The notifier used to be one
  // per-thread slot, so a thread with several windows sent every event to the newest window, carrying
  // a node path that belonged to another tree.
  coral::ui::setAccessibilityNotifier(this,
    [impl = mImpl.get()](Layer& layer, const AccessibilityEvent event) {
      if (impl->platform == nullptr || impl->root == nullptr) return;
      const std::string path = coral::ui::accessibilityPathOf(*impl->root, &layer);
      if (path.empty()) return;
      impl->platform->raiseAccessibilityPropertyEvent(path, event);
    });
}

Window::~Window() {
  if (mImpl == nullptr) return;
  if (mImpl->threadedHost != nullptr && !mImpl->ownsThreadedHost &&
      mImpl->renderWindowId != 0) {
    // The shared host outlives this window; detach the target and its callback before the native
    // window handle is destroyed.
    mImpl->threadedHost->removeTarget(mImpl->renderWindowId);
    mImpl->renderWindowId = 0;
  }
  if (mImpl->threadedHost != nullptr && mImpl->ownsThreadedHost) {
    // Stop the render thread while the native window still exists; the thread owns the surface that
    // presents into it. Destroying the platform window first leaves the render thread with a dead
    // HWND/wl_surface.
    mImpl->threadedHost->shutdown();
    mImpl->threadedHost.reset();
    mImpl->renderWindowId = 0;
  }
  mImpl->clock.reset();
  mImpl->vblank.reset();
  // The borrowed renderer handle must be invalidated *before* the platform destroys the device:
  // the layer tree, and the FrameTexture rings it owns, is released after this point.
  if (mImpl->deviceHandle != nullptr) mImpl->deviceHandle->invalidate();
  mImpl->platform.reset();
  mImpl->root.reset();
  // The notifier captures this window's impl; leaving it registered would let a control notify a
  // window that no longer exists.
  coral::ui::setAccessibilityNotifier(this, {});
}

namespace {
thread_local std::string gLastCreationError;

/**
 * The decoration mode the window can actually have.
 *
 * A backend without client decorations (Cocoa) keeps its system frame, so the window reports the
 * mode it has rather than the one it was asked for. The backend still receives the request and
 * applies its platform equivalent (a full-size content view under a transparent titlebar).
 */
Window::Decorations effectiveDecorations(const WindowImpl& impl,
    const Window::Decorations requested) {
  if (impl.platform != nullptr && !impl.platform->supportsClientDecorations()) {
    return Window::Decorations::System;
  }
  return requested;
}
}

std::string Window::lastCreationError() { return gLastCreationError; }

std::unique_ptr<Window> Window::create(const Options& options) {
  gLastCreationError.clear();
  if (options.width <= 0 || options.height <= 0) {
    gLastCreationError = "the requested window size is empty";
    return nullptr;
  }

  auto impl = std::make_unique<WindowImpl>(options);
  impl->policy = options.framePolicy;
  // Applied before `createWindowPlatform()` so the first visible frame already has the requested
  // frame; the platform reads the same options when it creates its native window. A backend that
  // cannot draw a client caption reports the system frame instead (see `effectiveDecorations`).
  impl->requestedDecorations = options.decorations;
  impl->decorations = options.decorations;
  impl->chromeMetrics = options.chromeMetrics;
  // The renderer's CPU stages are parallel across independent work and the whole window is one
  // application of that: a first paint rasterises every coverage field the page owns. A caller that did
  // not bring a pool gets one, because the alternative default is a 50 ms frame spent on one thread.
  if (impl->options.jobSystem == nullptr) {
    impl->ownedJobSystem = std::make_unique<graphics::gpu::JobSystem>(0, "coral-ui");
    impl->options.jobSystem = impl->ownedJobSystem.get();
  }
  std::string platformDiagnostics;
  backend::Device* sharedDevice = options.sharedDevice != nullptr
                                    ? static_cast<backend::Device*>(options.sharedDevice->nativeHandle())
                                    : nullptr;
  impl->platform = detail::createWindowPlatform(impl->options, sharedDevice, &platformDiagnostics);
  if (impl->platform == nullptr) {
    impl->diagnostics = platformDiagnostics.empty() ? "no UI platform is available" : platformDiagnostics;
    gLastCreationError = impl->diagnostics;
    return nullptr;
  }
  // A backend computes its native frame while it creates the window, and Win32 answers the first
  // WM_NCCALCSIZE inside CreateWindowExW -- before its window procedure can find the platform through
  // GWLP_USERDATA -- so a client-decorated window was created with a real title bar and kept it. Ask
  // the backend again now that it can answer; the window is still hidden, so the first visible frame is
  // the one the application drew.
  impl->decorations = effectiveDecorations(*impl, options.decorations);
  if (options.decorations != Window::Decorations::System) {
    // The backend receives the *request*: Cocoa needs it to apply its full-size/transparent
    // equivalent even though the window keeps its system frame.
    impl->platform->setDecorations(options.decorations);
  }

  impl->platform->setAccessibilityTreeProvider(
    [impl = impl.get()] {
      return coral::ui::accessibilityTree(*impl->root, impl->focused);
    },
    [impl = impl.get()](const std::string_view path, const AccessibilityAction action,
      const std::string_view value) {
      // UIA calls this on the client thread, so the action is queued as a window task: performing it
      // inline would mutate layers outside the frame and race the renderer.
      std::string pathCopy(path);
      std::string valueCopy(value);
      {
        std::lock_guard<std::mutex> lock(impl->taskMutex);
        impl->tasks.push_back([impl, pathCopy = std::move(pathCopy), valueCopy = std::move(valueCopy),
          action] {
          if (Layer* layer = coral::ui::accessibilityLayerAtPath(*impl->root, pathCopy)) {
            (void) layer->performAccessibilityAction(action, valueCopy);
          }
        });
      }
      impl->markFrameNeeded();
      return true;
    });
  impl->width = impl->platform->width();
  impl->height = impl->platform->height();
  impl->dpiScale = impl->platform->dpiScale();
  impl->uiScale = options.uiScale > 0.0f
                    ? options.uiScale
                    : (options.headless || !options.useDpiScale ? 1.0f : impl->dpiScale);
  // Seed the event caches with the geometry and presence the window is created with, so the first
  // platform notification after creation is a real change rather than a re-report of the initial
  // placement (Win32's WM_MOVE during CreateWindowExW, X11's map-time configure, AppKit's frame).
  impl->seedReportedState();
  if (options.renderHost == RenderHostKind::RenderThread) {
    if (options.sharedRenderHost != nullptr) {
      impl->threadedHost = options.sharedRenderHost;
      impl->ownsThreadedHost = false;
      impl->renderWindowId = impl->threadedHost->addTarget(impl->threadedOptions());
      if (impl->renderWindowId == 0) {
        impl->diagnostics = impl->threadedHost->diagnostics();
        gLastCreationError = impl->diagnostics.empty()
                               ? "the shared render host rejected the window target"
                               : impl->diagnostics;
        return nullptr;
      }
    } else {
      impl->threadedHost = std::make_shared<host::ThreadedRenderHost>(impl->threadedOptions());
      impl->renderWindowId = impl->threadedHost->primaryTarget();
      if (impl->renderWindowId == 0 || !impl->threadedHost->waitForReady()) {
        impl->diagnostics = impl->threadedHost->diagnostics();
        gLastCreationError = impl->diagnostics.empty()
                               ? "the threaded render host could not start"
                               : impl->diagnostics;
        return nullptr;
      }
    }
    impl->capabilities = std::make_shared<const RendererCapabilities>(
      impl->threadedHost->capabilitiesFor(impl->renderWindowId));
  } else {
    impl->capabilities = std::make_shared<const RendererCapabilities>(
      impl->platform->device() != nullptr
        ? queryRendererCapabilities(impl->platform->device(), true, impl->platform->sampleCount())
        : RendererCapabilities::raster());
  }

  if (impl->platform->headless()) {
    impl->clock = std::make_unique<graphics::gpu::ManualFrameClock>(
      std::chrono::steady_clock::now());
    impl->clock->setMode(graphics::gpu::FrameMode::OnDemand);
  } else {
    const graphics::gpu::NativeDisplay native = impl->platform->nativeDisplay();
    impl->vblank = graphics::gpu::makePlatformVBlankSource(native,
      options.renderHost != RenderHostKind::RenderThread);
    if (impl->vblank != nullptr) {
      impl->clock = std::make_unique<graphics::gpu::PlatformFrameClock>(*impl->vblank);
    } else {
      impl->clock = std::make_unique<graphics::gpu::PresentFrameClock>(
        std::chrono::steady_clock::now());
    }
    impl->clock->setMode(impl->policy == FramePolicy::Continuous
                           ? graphics::gpu::FrameMode::Continuous
                           : graphics::gpu::FrameMode::OnDemand);
  }
  if (impl->threadedHost != nullptr) {
    // The host calls this on the render thread; `onPacketPresented` only copies the completion and
    // posts a task, so it is safe for the render thread to run.
    impl->threadedHost->setPresentationCallback(impl->renderWindowId,
      [impl = impl.get()](const FrameCompletion& completion) {
        impl->onPacketPresented(completion);
      });
  }
  // A fresh window has never rendered, so the first frame is always needed.
  impl->markFrameNeeded();
  auto result = std::unique_ptr<Window>(new Window(std::move(impl)));
  result->mImpl->extension = result->mImpl->platform->createExtension(*result);
  return result;
}

platform::WindowExtension* Window::platformExtension() noexcept {
  return mImpl != nullptr ? mImpl->extension.get() : nullptr;
}

const platform::WindowExtension* Window::platformExtension() const noexcept {
  return mImpl != nullptr ? mImpl->extension.get() : nullptr;
}

void Window::setRoot(std::shared_ptr<Layer> root) {
  if (mImpl == nullptr) return;
  if (mImpl->root != nullptr && mImpl->root != root) {
    // Replacing the tree must detach it from this window: a background TextureView uses the window
    // pointer to release the window-level HDR background it owns, and the hook only runs on a change.
    mImpl->root->attachToWindow(nullptr);
  }
  mImpl->setFocus(nullptr);
  mImpl->root = std::move(root);
  mImpl->hovered = nullptr;
  mImpl->pointerCapture = nullptr;
  mImpl->gestureTarget = nullptr;
  mImpl->gestureObservers.clear();
  mImpl->gestureCandidates.clear();
  if (mImpl->root != nullptr) {
    mImpl->root->setTheme(mImpl->theme);
    // The window's sheet has to reach the new tree, exactly like the theme does.
    mImpl->root->inheritStyleSheet(mImpl->styleSheet);
    mImpl->root->attachToWindow(this);
    // The overlay host is a child of the page root, so replacing the root orphans it: everything
    // pushed through `pushOverlay` would keep living in a tree nobody draws, and the next push would
    // add to that invisible host. Re-attach it instead of dropping live overlays.
    if (mImpl->overlays != nullptr) {
      mImpl->root->addChild(mImpl->overlays);
      mImpl->overlays->attachToWindow(this);
    }
  }
  mImpl->layoutRoot();
  mImpl->markFrameNeeded();
}

void Window::setOverlay(std::shared_ptr<Layer> overlay) {
  if (mImpl == nullptr) return;
  mImpl->setUserOverlay(std::move(overlay));
}

void Window::clearOverlay() {
  if (mImpl == nullptr) return;
  mImpl->setUserOverlay(nullptr);
}

const std::shared_ptr<Layer>& Window::overlay() const noexcept {
  static const std::shared_ptr<Layer> empty;
  if (mImpl == nullptr) return empty;
  return mImpl->userOverlay;
}

AccessibilityNode Window::accessibilityTree() const {
  if (mImpl == nullptr || mImpl->root == nullptr) return {};
  return coral::ui::accessibilityTree(*mImpl->root, mImpl->focused);
}

std::vector<AccessibilityNode> Window::accessibilityFocusNodes() const {
  const AccessibilityNode tree = accessibilityTree();
  const std::vector<const AccessibilityNode*> order = accessibilityFocusOrder(tree);
  std::vector<AccessibilityNode> result;
  result.reserve(order.size());
  for (const AccessibilityNode* node: order) {
    if (node != nullptr) result.push_back(*node);
  }
  return result;
}

const std::shared_ptr<Layer>& Window::root() const noexcept {
  static const std::shared_ptr<Layer> empty;
  return mImpl != nullptr ? mImpl->root : empty;
}

Layer* Window::focusedLayer() const noexcept {
  return mImpl != nullptr ? mImpl->focused : nullptr;
}

Layer* Window::activeFocusScope() const noexcept {
  if (mImpl == nullptr || mImpl->root == nullptr) return nullptr;
  return mImpl->topmostFocusScope(mImpl->root.get());
}

int Window::width() const noexcept {
  return mImpl != nullptr ? mImpl->width : 0;
}

int Window::height() const noexcept {
  return mImpl != nullptr ? mImpl->height : 0;
}

void Window::setTitle(std::string title) {
  if (mImpl == nullptr) return;
  mImpl->windowTitle = std::move(title);
  if (mImpl->platform != nullptr) mImpl->platform->setTitle(mImpl->windowTitle);
}

const std::string& Window::title() const noexcept {
  static const std::string empty;
  return mImpl != nullptr ? mImpl->windowTitle : empty;
}

void Window::setRepresentedFile(std::string path) {
  if (mImpl == nullptr) return;
  mImpl->representedFile = std::move(path);
  if (mImpl->platform != nullptr) mImpl->platform->setRepresentedFile(mImpl->representedFile);
}

const std::string& Window::representedFile() const noexcept {
  static const std::string empty;
  return mImpl != nullptr ? mImpl->representedFile : empty;
}

void Window::setDocumentEdited(const bool edited) {
  if (mImpl == nullptr) return;
  mImpl->documentEdited = edited;
  if (mImpl->platform != nullptr) mImpl->platform->setDocumentEdited(edited);
}

bool Window::isDocumentEdited() const noexcept {
  return mImpl != nullptr && mImpl->documentEdited;
}

void Window::markDocumentSaved(std::string path) {
  if (!path.empty()) setRepresentedFile(std::move(path));
  setDocumentEdited(false);
}


DragEffect Window::beginPlatformDrag(const DragPayload& payload, const DragEffect allowed) {
  if (mImpl == nullptr || mImpl->platform == nullptr || mImpl->platform->headless()) {
    return DragEffect::None;
  }
  return mImpl->platform->beginDragOut(payload, allowed);
}

void Window::setPosition(const int x, const int y) {
  if (mImpl == nullptr) return;
  if (mImpl->platform != nullptr) {
    mImpl->platform->setPosition(x, y);
    // Win32 and AppKit apply the move before the call returns, so the application gets `Moved`
    // immediately even when this runs before the first pump. X11's configure arrives later and the
    // window deduplicates it; Wayland has no position and `applyScreenBounds` ignores the query.
    mImpl->applyScreenBounds(mImpl->platform->screenBounds());
  }
}

void Window::setIcon(const std::string_view path) {
  if (mImpl != nullptr && mImpl->platform != nullptr) mImpl->platform->setIcon(path);
}

void Window::setMinimumSize(const int width, const int height) {
  if (mImpl == nullptr) return;
  mImpl->minWidth = std::max(0, width);
  mImpl->minHeight = std::max(0, height);
  if (mImpl->platform != nullptr) mImpl->platform->setMinimumSize(mImpl->minWidth, mImpl->minHeight);
}

int Window::minimumWidth() const noexcept {
  return mImpl != nullptr ? mImpl->minWidth : 0;
}

int Window::minimumHeight() const noexcept {
  return mImpl != nullptr ? mImpl->minHeight : 0;
}

void Window::setToolbarItems(std::vector<ToolbarItem> items) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setToolbarItems(std::move(items));
  }
}

void Window::setTitlebarAccessoryItems(std::vector<TitlebarAccessoryItem> items) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setTitlebarAccessoryItems(std::move(items));
  }
}

void Window::setTitlebarAccessorySelectionHandler(std::function<void(int)> handler) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setTitlebarAccessorySelectionHandler(std::move(handler));
  }
}

void Window::setNativeMenusEnabled(const bool enabled) {
  if (mImpl != nullptr) mImpl->options.nativeMenus = enabled;
}

bool Window::nativeMenusEnabled() const noexcept {
  return mImpl != nullptr && mImpl->options.nativeMenus;
}

void Window::setToolbarStyle(const ToolbarStyle style) {
  if (mImpl != nullptr && mImpl->platform != nullptr) mImpl->platform->setToolbarStyle(style);
}

Window::ToolbarStyle Window::toolbarStyle() const noexcept {
  return mImpl != nullptr ? mImpl->options.toolbarStyle : ToolbarStyle::Automatic;
}

void Window::setTitlebarVisible(const bool visible) {
  if (mImpl != nullptr && mImpl->platform != nullptr) mImpl->platform->setTitlebarVisible(visible);
}

void Window::setWindowButtonsVisible(const bool visible) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setWindowButtonsVisible(visible);
  }
}

void Window::showNativePopover(void* nativeView, const Rect anchor) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->showNativePopover(nativeView, anchor);
  }
}

void Window::hideNativePopover() {
  if (mImpl != nullptr && mImpl->platform != nullptr) mImpl->platform->hideNativePopover();
}

bool Window::isNativePopoverVisible() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr &&
         mImpl->platform->isNativePopoverVisible();
}

void Window::setNativeViewBounds(void* nativeView, const Rect bounds, const bool visible) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setNativeViewBounds(nativeView, bounds, visible);
  }
}

void Window::removeNativeView(void* nativeView) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->removeNativeView(nativeView);
  }
}

bool Window::supportsNativePopover() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr &&
         mImpl->platform->supportsNativePopover();
}

void Window::setTitlebarAccessoryView(void* nativeView) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setTitlebarAccessoryView(nativeView);
  }
}

void Window::showNativeContextMenu(std::vector<NativeMenuItem> items, const Point position,
  std::function<void(std::string_view)> handler) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->showNativeContextMenu(std::move(items), position, std::move(handler));
  }
}

void Window::setNativeMenuBar(std::vector<NativeMenuItem> items,
  std::function<void(std::string_view)> handler) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setNativeMenuBar(std::move(items), std::move(handler));
  }
}

void Window::clearNativeMenuBar() {
  setNativeMenuBar({}, {});
}

void Window::setSidebarItems(std::vector<SidebarItem> items) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setSidebarItems(std::move(items));
  }
}

void Window::setSidebarVisible(const bool visible) {
  if (mImpl != nullptr && mImpl->platform != nullptr) mImpl->platform->setSidebarVisible(visible);
}

void Window::setSidebarSelectionHandler(std::function<void(std::string_view)> handler) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setSidebarSelectionHandler(std::move(handler));
  }
}

void Window::setSidebarEditHandler(
  std::function<void(std::string_view, std::string_view)> handler) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setSidebarEditHandler(std::move(handler));
  }
}

void Window::setSidebarMoveHandler(
  std::function<void(std::string_view, std::string_view, int)> handler) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setSidebarMoveHandler(std::move(handler));
  }
}

bool Window::moveSidebarItem(const std::string_view id, const std::string_view parentId,
  const int index) {
  return mImpl != nullptr && mImpl->platform != nullptr &&
         mImpl->platform->moveSidebarItem(id, parentId, index);
}

void Window::setSidebarContextActions(std::vector<SidebarContextAction> actions) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setSidebarContextActions(std::move(actions));
  }
}

void Window::setSidebarContextActionHandler(
  std::function<void(std::string_view, std::string_view)> handler) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setSidebarContextActionHandler(std::move(handler));
  }
}

void Window::setSafeAreaChangedHandler(std::function<void(Insets)> handler) {
  if (mImpl != nullptr) mImpl->safeAreaHandler = std::move(handler);
}

Insets Window::safeAreaInsets() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr
           ? mImpl->platform->safeAreaInsets()
           : Insets{};
}

std::string Window::selectedSidebarItem() const {
  return mImpl != nullptr && mImpl->platform != nullptr
           ? mImpl->platform->selectedSidebarItem()
           : std::string();
}

void Window::setBackdrop(const Backdrop backdrop) {
  if (mImpl == nullptr || mImpl->platform == nullptr) return;
  if (!mImpl->platform->supportsBackdrop(backdrop)) return;
  if (mImpl->backdrop == backdrop) return;
  const bool material = backdrop != Backdrop::None;
  if (material && !mImpl->hasPreMaterialClearColor) {
    mImpl->preMaterialClearColor = mImpl->options.clearColor;
    mImpl->hasPreMaterialClearColor = true;
    Color transparent = mImpl->options.clearColor;
    transparent.alpha = 0.0f;
    setClearColor(transparent);
  } else if (!material && mImpl->hasPreMaterialClearColor) {
    mImpl->hasPreMaterialClearColor = false;
    setClearColor(mImpl->preMaterialClearColor);
  }
  mImpl->backdrop = backdrop;
  if (mImpl->platform != nullptr) mImpl->platform->setBackdrop(backdrop);
}

OutputColorSpace Window::outputColorSpace() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr
           ? mImpl->platform->outputColorSpace()
           : OutputColorSpace::Srgb;
}

bool Window::printWindow() {
  return mImpl != nullptr && mImpl->platform != nullptr && mImpl->platform->printWindow();
}

bool Window::captureWindow(graphics::Bitmap* out) {
  return mImpl != nullptr && mImpl->platform != nullptr &&
         mImpl->platform->captureWindow(out);
}

bool Window::printToFile(const std::string_view path) {
  return mImpl != nullptr && mImpl->platform != nullptr &&
         mImpl->platform->printToFile(path);
}

bool Window::supportsPrinting() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr &&
         mImpl->platform->supportsPrinting();
}

void Window::showShareSheet(const std::string_view text, const Rect anchor) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->showShareSheet(text, anchor);
  }
}

bool Window::supportsShareSheet() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr &&
         mImpl->platform->supportsShareSheet();
}

void Window::setContentFocusRingEnabled(const bool enabled) {
  if (mImpl == nullptr) return;
  mImpl->contentFocusRingEnabled = enabled;
  if (mImpl->platform != nullptr) mImpl->platform->setContentFocusRingEnabled(enabled);
}

bool Window::contentFocusRingEnabled() const noexcept {
  return mImpl != nullptr && mImpl->contentFocusRingEnabled;
}

void Window::setDockBadge(const std::string_view text) {
  if (mImpl != nullptr && mImpl->platform != nullptr) mImpl->platform->setDockBadge(text);
}

void Window::requestUserAttention(const bool critical) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->requestUserAttention(critical);
  }
}

void Window::setTaskbarProgress(const TaskbarProgressState state, const float value) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setTaskbarProgress(state, std::clamp(value, 0.0f, 1.0f));
  }
}

void Window::clearTaskbarProgress() {
  setTaskbarProgress(TaskbarProgressState::None);
}

void Window::setTaskbarOverlayIcon(const std::string_view path,
  const std::string_view description) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setTaskbarOverlayIcon(path, description);
  }
}

void Window::clearTaskbarOverlayIcon() {
  setTaskbarOverlayIcon({}, {});
}

void Window::setTaskbarThumbnailButtons(std::vector<TaskbarThumbnailButton> buttons,
  std::function<void(uint32_t)> handler) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setTaskbarThumbnailButtons(std::move(buttons), std::move(handler));
  }
}

void Window::clearTaskbarThumbnailButtons() {
  setTaskbarThumbnailButtons({}, {});
}

void Window::setSecureInputEnabled(const bool enabled) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setSecureInputEnabled(enabled);
  }
}

void Window::setHdrStaticMetadata(const uint16_t maxContentLightLevel,
        const uint16_t maxFrameAverageLightLevel) {
  if (mImpl == nullptr || mImpl->platform == nullptr) return;
  mImpl->platform->setHdrStaticMetadata(maxContentLightLevel, maxFrameAverageLightLevel);
}

void Window::setHdrBackground(HdrBackground background) {
  if (mImpl == nullptr || mImpl->platform == nullptr) return;
  mImpl->platform->setHdrBackground(background);
  mImpl->layerBackgroundActive = false;
}

void Window::clearHdrBackground() {
  if (mImpl == nullptr || mImpl->platform == nullptr) return;
  mImpl->platform->clearHdrBackground();
  mImpl->layerBackgroundActive = false;
}


float Window::displayHeadroom() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr
           ? mImpl->platform->displayHeadroom()
           : 1.0f;
}

bool Window::supportsWideColor() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr &&
         mImpl->platform->supportsWideColor();
}

bool Window::isSecureInputEnabled() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr &&
         mImpl->platform->isSecureInputEnabled();
}

void Window::setToolbarVisible(const bool visible) {
  if (mImpl != nullptr && mImpl->platform != nullptr) mImpl->platform->setToolbarVisible(visible);
}

void Window::setToolbarAutoHideInFullScreen(const bool enabled) {
  if (mImpl == nullptr) return;
  mImpl->options.fullscreenToolbarAutoHide = enabled;
  if (mImpl->platform != nullptr) {
    mImpl->platform->setToolbarAutoHideInFullScreen(enabled);
  }
}

bool Window::toolbarAutoHideInFullScreen() const noexcept {
  return mImpl != nullptr && mImpl->options.fullscreenToolbarAutoHide;
}

void Window::setToolbarActionHandler(std::function<void(std::string_view)> handler) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setToolbarActionHandler(std::move(handler));
  }
}

void Window::setDecorations(const Decorations decorations) {
  if (mImpl == nullptr || mImpl->requestedDecorations == decorations) return;
  mImpl->requestedDecorations = decorations;
  mImpl->decorations = effectiveDecorations(*mImpl, decorations);
  if (mImpl->platform != nullptr) {
    // The backend receives the request, not the effective mode: Cocoa uses `Client` to switch to
    // its full-size/transparent caption equivalent while the window keeps the system frame.
    mImpl->platform->setDecorations(decorations);
  }
  // A title bar reacts to the change (a system frame already draws the window buttons, a client frame
  // does not), so the layer tree has to lay out again instead of only repainting.
  if (mImpl->root != nullptr) mImpl->root->setNeedsLayout();
  mImpl->damageAll();
  mImpl->markFrameNeeded();
}

Window::Decorations Window::decorations() const noexcept {
  return mImpl != nullptr ? mImpl->decorations : Decorations::System;
}

void Window::setChromeMetrics(WindowChromeMetrics metrics) {
  if (mImpl == nullptr) return;
  mImpl->chromeMetrics = metrics;
  if (mImpl->decorations == Decorations::Client) {
    mImpl->damageAll();
    mImpl->markFrameNeeded();
  }
}

const WindowChromeMetrics& Window::chromeMetrics() const noexcept {
  static const WindowChromeMetrics defaults;
  return mImpl != nullptr ? mImpl->chromeMetrics : defaults;
}

namespace {

WindowHit resolveChromeHit(const WindowImpl& impl, const Point logical) {
  const float ui = impl.uiScale > 0.0f ? impl.uiScale : 1.0f;
  const float logicalWidth = static_cast<float>(impl.width) / ui;
  const float logicalHeight = static_cast<float>(impl.height) / ui;
  if (logical.x < 0.0f || logical.y < 0.0f || logical.x >= logicalWidth ||
      logical.y >= logicalHeight) {
    return WindowHit::None;
  }
  if (impl.decorations != Window::Decorations::Client) return WindowHit::Client;
  if (impl.fullscreen) return WindowHit::Client;

  // A control inside the caption band owns the press; anything passive is part of the drag band.
  if (impl.layerHandlesPoint(logical)) return WindowHit::Client;
  return hitTestWindowChrome(Size{ logicalWidth, logicalHeight }, logical, impl.chromeMetrics);
}

} // namespace

WindowHit Window::hitTest(const Point point) const {
  if (mImpl == nullptr) return WindowHit::None;
  return resolveChromeHit(*mImpl, point);
}

void Window::setCursor(const Cursor cursor) {
  if (mImpl == nullptr || mImpl->cursor == cursor) return;
  mImpl->cursor = cursor;
  if (mImpl->platform != nullptr) mImpl->platform->setCursor(cursor);
}

Window::Cursor Window::cursor() const noexcept {
  return mImpl != nullptr ? mImpl->cursor : Cursor::Arrow;
}

void Window::maximize() {
  if (mImpl == nullptr || mImpl->fullscreen || mImpl->maximized) return;
  mImpl->maximized = true;
  mImpl->minimized = false;
  if (mImpl->platform != nullptr) mImpl->platform->setMaximized(true);
  mImpl->damageAll();
  mImpl->markFrameNeeded();
  mImpl->notifyStateChanged();
}

void Window::restore() {
  if (mImpl == nullptr) return;
  const bool wasMaximized = mImpl->maximized;
  const bool wasMinimized = mImpl->minimized;
  mImpl->maximized = false;
  mImpl->minimized = false;
  if (mImpl->platform != nullptr) {
    if (wasMaximized) mImpl->platform->setMaximized(false);
    if (wasMinimized) mImpl->platform->setMinimized(false);
  }
  if (wasMaximized || wasMinimized) {
    mImpl->damageAll();
    mImpl->markFrameNeeded();
  }
  mImpl->notifyStateChanged();
}

void Window::minimize() {
  if (mImpl == nullptr || mImpl->minimized) return;
  mImpl->minimized = true;
  if (mImpl->platform != nullptr) mImpl->platform->setMinimized(true);
  mImpl->markFrameNeeded();
  mImpl->notifyStateChanged();
}

bool Window::isActive() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr && mImpl->platform->isActive();
}

void Window::setActiveChangedHandler(std::function<void(bool)> handler) {
  if (mImpl != nullptr) mImpl->activeChanged = std::move(handler);
}

bool Window::isMaximized() const noexcept {
  return mImpl != nullptr && mImpl->maximized;
}

bool Window::isMinimized() const noexcept {
  return mImpl != nullptr && mImpl->minimized;
}

Window::State Window::state() const noexcept {
  return mImpl != nullptr ? mImpl->currentState() : State::Normal;
}

void Window::setStateChangedHandler(std::function<void(State)> handler) {
  if (mImpl == nullptr) return;
  mImpl->stateChanged = std::move(handler);
  mImpl->reportedState = mImpl->currentState();
}

observer::Observation Window::observeEvents(EventHandler handler,
    const std::shared_ptr<observer::Executor> executor) const {
  if (mImpl == nullptr || !handler) return {};
  return mImpl->events.observe(std::move(handler), executor);
}

const observer::Event<Window::Event>& Window::events() const noexcept {
  // A window built around a null implementation (only possible through a failed factory path that
  // should not hand out an object) still answers a valid, always-empty stream.
  static const observer::Event<Event> empty;
  return mImpl != nullptr ? mImpl->events : empty;
}

void Window::setOpacity(const float opacity) {
  if (mImpl == nullptr) return;
  const float clamped = std::clamp(opacity, 0.0f, 1.0f);
  if (mImpl->opacity == clamped) return;
  mImpl->opacity = clamped;
  if (mImpl->platform != nullptr) mImpl->platform->setOpacity(clamped);
  mImpl->markFrameNeeded();
}

float Window::opacity() const noexcept {
  return mImpl != nullptr ? mImpl->opacity : 1.0f;
}

void Window::setAlwaysOnTop(const bool onTop) {
  if (mImpl == nullptr || mImpl->alwaysOnTop == onTop) return;
  mImpl->alwaysOnTop = onTop;
  if (mImpl->platform != nullptr) mImpl->platform->setAlwaysOnTop(onTop);
}

bool Window::isAlwaysOnTop() const noexcept {
  return mImpl != nullptr && mImpl->alwaysOnTop;
}

void Window::setTransientFor(Window* parent) {
  if (mImpl == nullptr) return;
  mImpl->transientParent = parent;
  if (mImpl->platform != nullptr) {
    mImpl->platform->setTransientFor(parent != nullptr && parent->mImpl != nullptr
                                       ? parent->mImpl->platform.get()
                                       : nullptr);
  }
}

Window* Window::transientFor() const noexcept {
  return mImpl != nullptr ? mImpl->transientParent : nullptr;
}

void Window::setModal(const bool modal) {
  if (mImpl == nullptr) return;
  mImpl->modal = modal;
  if (mImpl->platform != nullptr) mImpl->platform->setModal(modal);
}

bool Window::isModal() const noexcept {
  return mImpl != nullptr && mImpl->modal;
}

void Window::setFullscreen(const bool fullscreen) {
  if (mImpl == nullptr || mImpl->fullscreen == fullscreen) return;
  mImpl->fullscreen = fullscreen;
  if (mImpl->platform != nullptr) mImpl->platform->setFullscreen(fullscreen);
  mImpl->damageAll();
  mImpl->markFrameNeeded();
  mImpl->notifyStateChanged();
}

bool Window::isFullscreen() const noexcept {
  return mImpl != nullptr && mImpl->fullscreen;
}

Rect Window::bounds() const {
  if (mImpl == nullptr || mImpl->platform == nullptr) return Rect{};
  return mImpl->platform->screenBounds();
}

Window::ScreenPosition Window::screenPosition() const noexcept {
  const bool known = mImpl != nullptr && mImpl->platform != nullptr &&
                     mImpl->platform->supportsScreenPosition();
  return known ? ScreenPosition::Known : ScreenPosition::Unknown;
}
bool Window::presentAsSheet(std::shared_ptr<Window> sheet,
  std::function<void(int)> completion) {
  return mImpl != nullptr && mImpl->presentAsSheet(std::move(sheet), std::move(completion));
}

void Window::dismissSheet(const int result) {
  if (mImpl != nullptr) mImpl->dismissSheet(result);
}

bool Window::isSheet() const noexcept {
  return mImpl != nullptr && mImpl->sheetParent != nullptr;
}

Window* Window::sheetParent() const noexcept {
  return mImpl != nullptr ? mImpl->sheetParent : nullptr;
}

Window* Window::presentedSheet() const noexcept {
  return mImpl != nullptr ? mImpl->sheet.get() : nullptr;
}

void Window::setCloseRequestedCallback(std::function<bool()> callback) {
  if (mImpl != nullptr) mImpl->closeRequested = std::move(callback);
}

void Window::setCloseRequestHandler(CloseRequestHandler handler) {
  if (mImpl != nullptr) mImpl->closeRequestHandler = std::move(handler);
}

void Window::requestClose() {
  if (mImpl == nullptr) return;
  mImpl->requestClose();
  if (mImpl->platform != nullptr) mImpl->platform->wake();
}

void Window::restoreGeometry(const Rect screenBounds) {
  if (mImpl == nullptr) return;
  setPosition(static_cast<int>(screenBounds.getLeft()), static_cast<int>(screenBounds.getTop()));
  const int width = static_cast<int>(screenBounds.getWidth());
  const int height = static_cast<int>(screenBounds.getHeight());
  if (width > 0 && height > 0) resize(width, height);
}

void Window::raise() {
  if (mImpl == nullptr || mImpl->platform == nullptr) return;
  mImpl->platform->raise();
  mImpl->markFrameNeeded();
}

bool Window::pump() {
  if (mImpl == nullptr || !mImpl->running || mImpl->platform == nullptr) return false;
  std::vector<std::function<void()>> tasks;
  {
    std::lock_guard<std::mutex> lock(mImpl->taskMutex);
    tasks.swap(mImpl->tasks);
  }
  for (const std::function<void()>& task: tasks) {
    if (task) task();
  }
  const bool alive = mImpl->platform->pump(*mImpl);
  if (alive) {
    mImpl->platform->updateImeCursorRect(mImpl->imeCursorRect());
  }
  if (mImpl->options.headless && mImpl->options.frameLimit > 0 &&
      mImpl->frameCount >= mImpl->options.frameLimit) {
    mImpl->running = false;
  }
  return alive && mImpl->running;
}

bool Window::renderFrame() {
#if defined(__APPLE__)
  // Drain per rendered frame. The pool also covers the command buffers, descriptors and drawable the
  // Metal presentation path autoreleases while recording and presenting.
  void* pool = objc_autoreleasePoolPush();
  const bool rendered = mImpl != nullptr && mImpl->renderFrame();
  objc_autoreleasePoolPop(pool);
  return rendered;
#else
  return mImpl != nullptr && mImpl->renderFrame();
#endif
}

int Window::run() {
  while (mImpl != nullptr && mImpl->running) {
    if (!tick()) break;
  }
  return mImpl != nullptr ? mImpl->frameCount : 0;
}

bool Window::tick(const bool blockOnIdle) {
  if (mImpl == nullptr || !mImpl->running) return false;
  if (!pump()) return false;


  const bool animating = mImpl->root != nullptr && mImpl->root->hasRunningAnimation();
  // `frameLimit` is a run-loop bound, not an input-driven request: a headless/native demo asking for
  // N frames must produce N without an external `requestFrame` per frame. Production windows leave
  // the limit at 0, so OnDemand still renders only when something asks.
  const bool limitPending = mImpl->options.frameLimit > 0 &&
                            mImpl->frameCount < mImpl->options.frameLimit;
  // An occluded window keeps its pending request (do not exchange it away): the first visible tick
  // then renders, while the idle loop can stay parked without a full repaint per animation tick.
  const bool resizing = mImpl->platform != nullptr && mImpl->platform->isInteractivelyResizing();
  bool wanted = mImpl->policy == FramePolicy::Continuous || animating || limitPending || resizing;
  if (!wanted && !mImpl->occluded) {
    wanted = mImpl->frameWanted.exchange(false, std::memory_order_acq_rel);
  }
  if (wanted && !mImpl->occluded) {
#if defined(__APPLE__)
    // This is the call that reaches nextDrawable on the main thread. The application loop does not
    // wrap each frame in an autorelease pool, so without this the drawable stayed in AppKit's outer
    // pool until the run loop happened to spin; CAMetalLayer then allocated a new drawable every
    // frame instead of recycling the old one.
    void* framePool = objc_autoreleasePoolPush();
    const bool rendered = mImpl->renderFrame();
    objc_autoreleasePoolPop(framePool);
    if (!rendered) {
#else
    if (!mImpl->renderFrame()) {
#endif
      if (mImpl->recoveryCount < 1 && recoverDevice()) return true;
      return false;
    }
  } else if (mImpl->platform != nullptr) {
    // `run` waits indefinitely on the display/self-pipe; `Application` polls each window instead.
    mImpl->platform->waitForEvents(blockOnIdle ? -1 : 0);
  }
  mImpl->tickSheet();
  if (mImpl->options.frameLimit > 0 && mImpl->frameCount >= mImpl->options.frameLimit) {
    mImpl->running = false;
  }
  return mImpl->running;
}

bool Window::running() const noexcept {
  return mImpl != nullptr && mImpl->running;
}

void Window::requestFrame() {
  if (mImpl == nullptr) return;
  mImpl->markFrameNeeded();
  if (mImpl->platform != nullptr) mImpl->platform->wake();
}

bool Window::frameRequested() const noexcept {
  return mImpl != nullptr && mImpl->frameWanted.load(std::memory_order_acquire);
}

void Window::invalidate(const Rect& deviceRect) {
  if (mImpl == nullptr || deviceRect.getWidth() <= 0.0f || deviceRect.getHeight() <= 0.0f) return;
  if (!mImpl->hasDamage) {
    mImpl->damage = deviceRect;
    mImpl->hasDamage = true;
  } else {
    mImpl->damage = Rect::MakeLTRB(std::min(mImpl->damage.getLeft(), deviceRect.getLeft()),
      std::min(mImpl->damage.getTop(), deviceRect.getTop()),
      std::max(mImpl->damage.getRight(), deviceRect.getRight()),
      std::max(mImpl->damage.getBottom(), deviceRect.getBottom()));
  }
  mImpl->hasDamage = true;
  requestFrame();
}

Rect Window::damage() const noexcept {
  return mImpl != nullptr && mImpl->hasDamage ? mImpl->damage : Rect{};
}

void Window::clearDamage() noexcept {
  if (mImpl == nullptr) return;
  mImpl->damage = Rect{};
  mImpl->hasDamage = false;
}

void Window::setFramePolicy(const FramePolicy policy) {
  if (mImpl == nullptr) return;
  mImpl->policy = policy;
  if (mImpl->clock != nullptr) {
    mImpl->clock->setMode(policy == FramePolicy::Continuous
                            ? graphics::gpu::FrameMode::Continuous
                            : graphics::gpu::FrameMode::OnDemand);
  }
}

FramePolicy Window::framePolicy() const noexcept {
  return mImpl != nullptr ? mImpl->policy : FramePolicy::Continuous;
}

void Window::quit() {
  if (mImpl != nullptr) {
    mImpl->running = false;
    if (mImpl->platform != nullptr) mImpl->platform->wake();
  }
}

FrameTimings Window::lastFrameTimings() const noexcept {
  return mImpl != nullptr ? mImpl->timings : FrameTimings{};
}

FrameStatistics Window::frameStatistics() const noexcept {
  FrameStatistics stats;
  if (mImpl == nullptr) return stats;
  stats.frames = static_cast<uint64_t>(mImpl->frameCount);
  stats.recoveries = static_cast<uint32_t>(mImpl->recoveryCount);
  stats.lastTotalMilliseconds = mImpl->lastFrameMilliseconds;
  stats.averageTotalMilliseconds = mImpl->frameCount > 0
                                     ? mImpl->totalFrameMilliseconds / mImpl->frameCount
                                     : 0.0;
  stats.lastPresentMilliseconds = mImpl->timings.present;
  stats.dirtyNodes = mImpl->lastDirtyNodes;
  stats.layoutDirtyNodes = mImpl->lastLayoutDirtyNodes;
  stats.damagedAreaRatio = mImpl->lastDamageRatio;
  stats.repaintedBoundaries = mImpl->lastRepaintedBoundaries;
  stats.culledLayers = mImpl->lastCulledLayers;
  stats.frameListBytes = mImpl->lastFrameListBytes;
  stats.framePlanItems = mImpl->lastFramePlanItemsShown;
  stats.compositeItems = mImpl->lastFrameCompositeItemsShown;
  stats.lentListBytes = mImpl->lastFrameLentBytesShown;
  stats.presentItems = mImpl->lastFramePresentItemsShown;
  stats.commandBuffers = mImpl->platform != nullptr ? mImpl->platform->lastFrameCommandBuffers() : 0;
  stats.drawCalls = mImpl->platform != nullptr ? mImpl->platform->lastFrameDrawCalls() : 0;
  stats.batches = mImpl->platform != nullptr ? mImpl->platform->lastFrameBatches() : 0;
  if (mImpl->platform != nullptr) {
    const graphics::gpu::FrameStages stages = mImpl->platform->lastFrameStages();
    stats.renderStages = { stages.fields, stages.placeImages, stages.precompile, stages.targets,
                           stages.arena, stages.vertexUpload, stages.record, stages.execute, stages.total,
                           stages.rect, stages.gradient, stages.image, stages.path, stages.field, stages.composite };
  }
  if (mImpl->platform != nullptr) {
    const detail::WindowPlatform::FrameRenderTiming render = mImpl->platform->lastFrameRenderTiming();
    stats.lastRenderMilliseconds = render.record;
    stats.lastExecuteMilliseconds = render.execute;
    stats.lastGpuMilliseconds = render.gpu;
    stats.residentBytes = render.residentBytes;
    stats.hdrOutput = mImpl->platform->outputIsHdr();
    stats.outputColorSpace = mImpl->platform->outputColorSpace();
  }
  stats.hostKind = mImpl->threadedHost != nullptr
                     ? RenderHostKind::RenderThread
                     : RenderHostKind::SameThread;
  if (mImpl->clock != nullptr) {
    const graphics::gpu::RefreshInfo info = mImpl->clock->refresh();
    stats.refreshHertz = info.valid ? info.hertz : 0.0;
  }
  if (mImpl->threadedHost != nullptr) {
    // Queue depth and drops are what the latest-wins packet queue can report: one pending packet
    // per target, and the count of packets replaced before the render thread reached them.
    const host::ThreadedRenderHost::TargetStats target =
      mImpl->threadedHost->targetStats(mImpl->renderWindowId);
    stats.queueDepth = target.queued;
    stats.droppedFrames = target.dropped;
    stats.failedFrames = target.failed;
  }
  if (mImpl->root != nullptr) {
    // O(tree) per call; a diagnostics overlay samples this once per frame, which is cheap next to
    // recording and drawing the same tree.
    std::vector<const Layer*> pending{ mImpl->root.get() };
    while (!pending.empty()) {
      const Layer* node = pending.back();
      pending.pop_back();
      ++stats.layers;
      if (node->visible()) ++stats.visibleLayers;
      for (const std::shared_ptr<Layer>& child: node->children()) {
        if (child != nullptr) pending.push_back(child.get());
      }
    }
  }
  return stats;
}

bool Window::snapshot(graphics::Bitmap* out) {
  if (mImpl == nullptr || out == nullptr) return false;
  if (mImpl->threadedHost != nullptr) return mImpl->threadedHost->snapshot(mImpl->renderWindowId, out);
  return mImpl->platform != nullptr && mImpl->platform->snapshot(out);
}

bool Window::resize(const int width, const int height) {
  if (mImpl == nullptr || mImpl->platform == nullptr || width <= 0 || height <= 0) return false;
  if (!mImpl->platform->resize(static_cast<uint32_t>(width), static_cast<uint32_t>(height))) {
    mImpl->diagnostics = mImpl->platform->diagnostics();
    return false;
  }
  // The window manager may clamp the request, and a headless platform never reports through
  // `platformResized`; one apply path keeps the size, the layout and the notification in sync.
  mImpl->applyClientSize(mImpl->platform->width(), mImpl->platform->height());
  return true;
}

float Window::dpiScale() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr ? mImpl->platform->dpiScale() : 1.0f;
}

std::string Window::portalParentHandle() const {
  if (mImpl == nullptr || mImpl->platform == nullptr) return {};
  return mImpl->platform->portalParentHandle();
}

std::string Window::restorationIdentifier() const {
  return mImpl != nullptr ? mImpl->options.restorationIdentifier : std::string();
}

bool Window::setCaptureExclusion(bool enabled) {
  return mImpl != nullptr && mImpl->platform != nullptr &&
         mImpl->platform->setCaptureExclusion(enabled);
}

bool Window::captureExclusion() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr && mImpl->platform->captureExclusion();
}

void Window::announceAccessibility(std::string_view message) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->announceAccessibility(message);
  }
}

void Window::setPowerEventHandler(PowerEventHandler handler) {
  if (mImpl != nullptr && mImpl->platform != nullptr) {
    mImpl->platform->setPowerEventHandler(std::move(handler));
  }
}

bool Window::textServicesActive() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr && mImpl->platform->textServicesActive();
}

void* Window::nativeWindowHandle() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr
           ? mImpl->platform->nativeWindowHandle()
           : nullptr;
}

void* Window::nativeHandle() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr ? mImpl->platform->nativeWindow() : nullptr;
}

float Window::uiScale() const noexcept {
  return mImpl != nullptr ? mImpl->uiScale : 1.0f;
}

float Window::devicePixelRatio() const noexcept {
  return uiScale();
}

Window::NativePlatform Window::nativePlatform() const noexcept {
  return mImpl != nullptr && mImpl->platform != nullptr
           ? mImpl->platform->kind()
           : NativePlatform::Auto;
}

std::shared_ptr<RendererDevice> Window::rendererDevice() const {
  if (mImpl == nullptr || mImpl->platform == nullptr) return nullptr;
  if (mImpl->deviceHandle == nullptr) {
    mImpl->deviceHandle = RendererDevice::borrow(mImpl->platform->device());
  }
  return mImpl->deviceHandle;
}

std::shared_ptr<RendererDevice> Window::releaseRendererDevice() {
  if (mImpl == nullptr || mImpl->platform == nullptr) return nullptr;
  std::shared_ptr<RendererDevice> released = RendererDevice::own(mImpl->platform->releaseDevice());
  if (released != nullptr) mImpl->deviceHandle = released;
  return released;
}

const RendererCapabilities& Window::rendererCapabilities() const noexcept {
  static const RendererCapabilities raster = RendererCapabilities::raster();
  return mImpl != nullptr && mImpl->capabilities != nullptr ? *mImpl->capabilities : raster;
}

RendererKind Window::rendererKind() const noexcept {
  if (mImpl == nullptr) return RendererKind::Unknown;
  return rendererCapabilities().backend == "software" ? RendererKind::Raster : RendererKind::GPU;
}

const RendererCapabilities& Window::capabilities() const noexcept {
  return rendererCapabilities();
}

bool Window::recover() {
  return recoverDevice();
}

bool Window::recoverFromSharedHost() {
  if (mImpl == nullptr) return false;
  return mImpl->recoverFromSharedHost();
}

bool Window::recoverDevice() {
  if (mImpl == nullptr) return false;
  return mImpl->recoverDevice();
}

std::string Window::diagnostics() const {
  if (mImpl == nullptr) return {};
  if (!mImpl->diagnostics.empty()) return mImpl->diagnostics;
  return mImpl->platform != nullptr ? mImpl->platform->diagnostics() : std::string();
}

bool Window::isRenderTargetOnScreen() const {
  if (mImpl == nullptr) return false;
  if (mImpl->threadedHost != nullptr) {
    return mImpl->threadedHost->targetIsWindow(mImpl->renderWindowId);
  }
  return mImpl->platform != nullptr && mImpl->platform->nativeWindow() != nullptr;
}

double Window::refreshHertz() const noexcept {
  if (mImpl == nullptr || mImpl->clock == nullptr) return 0.0;
  const graphics::gpu::RefreshInfo info = mImpl->clock->refresh();
  return info.valid ? info.hertz : 0.0;
}

VsyncSample Window::vsyncSample() const noexcept {
  if (mImpl == nullptr || mImpl->vblank == nullptr) return {};
  VsyncSample sample;
  sample.valid = mImpl->vblank->sampleVsync(sample.timeNs, sample.durationNs);
  return sample;
}

double Window::lastFrameMilliseconds() const noexcept {
  return mImpl != nullptr ? mImpl->lastFrameMilliseconds : 0.0;
}

int Window::frameCount() const noexcept {
  return mImpl != nullptr ? mImpl->frameCount : 0;
}

void Window::setFrameCallback(std::function<void()> callback) {
  if (mImpl != nullptr) mImpl->frameCallback = std::move(callback);
}

uint64_t Window::addFrameCallback(std::function<void()> callback) {
  if (mImpl == nullptr || !callback) return 0;
  const uint64_t id = mImpl->nextFrameCallbackId++;
  mImpl->frameCallbacks.emplace(id, std::move(callback));
  return id;
}

void Window::removeFrameCallback(const uint64_t id) {
  if (mImpl == nullptr || id == 0) return;
  mImpl->frameCallbacks.erase(id);
}

int Window::recoveryCount() const noexcept {
  return mImpl != nullptr ? mImpl->recoveryCount : 0;
}

void Window::focusLayer(Layer* layer) {
  if (mImpl != nullptr) mImpl->setFocus(layer);
}

CommandRegistry& Window::commands() {
  static CommandRegistry empty;
  return mImpl != nullptr ? mImpl->commands : empty;
}

void Window::post(std::function<void()> task) {
  if (mImpl == nullptr || !task) return;
  {
    std::lock_guard<std::mutex> lock(mImpl->taskMutex);
    mImpl->tasks.push_back(std::move(task));
  }
  // A posted task usually changes the tree. The UI may be idle in `OnDemand` mode, so a task is a
  // frame request as well as a wake-up.
  mImpl->markFrameNeeded();
  if (mImpl->platform != nullptr) mImpl->platform->wake();
}

bool Window::pointerDown(const PointerEvent& event) {
  if (mImpl == nullptr) return false;
  mImpl->dispatchPointer(event, 1);
  return true;
}

bool Window::pointerUp(const PointerEvent& event) {
  if (mImpl == nullptr) return false;
  mImpl->dispatchPointer(event, 2);
  return true;
}

bool Window::pointerMove(const PointerEvent& event) {
  if (mImpl == nullptr) return false;
  mImpl->dispatchPointer(event, 0);
  return true;
}

bool Window::pointerPressure(const PointerEvent& event) {
  if (mImpl == nullptr) return false;
  return mImpl->dispatchPressure(event);
}

void Window::setPointerCapture(const std::shared_ptr<Layer>& layer, const std::uint32_t pointerId) {
  if (mImpl == nullptr) return;
  mImpl->publicPointerCapture = layer;
  mImpl->publicPointerCaptureId = pointerId;
  if (mImpl->platform != nullptr) mImpl->platform->setPointerCapture(layer != nullptr);
}

void Window::releasePointerCapture() {
  if (mImpl == nullptr) return;
  mImpl->publicPointerCapture.reset();
  mImpl->publicPointerCaptureId = 0;
  if (mImpl->platform != nullptr) mImpl->platform->setPointerCapture(false);
}

void Window::notifyLayerRemoved(const Layer* layer) {
  if (mImpl == nullptr || layer == nullptr) return;
  const auto within = [layer](const Layer* target) {
    for (const Layer* current = target; current != nullptr; current = current->parent()) {
      if (current == layer) return true;
    }
    return false;
  };
  if (within(mImpl->hovered)) mImpl->hovered = nullptr;
  if (within(mImpl->gestureTarget)) mImpl->gestureTarget = nullptr;
  std::erase_if(mImpl->gestureObservers, [&within](Layer* observer) { return within(observer); });
  std::erase_if(mImpl->gestureCandidates, [&within](Layer* candidate) { return within(candidate); });
  if (within(mImpl->pointerCapture)) {
    if (mImpl->platform != nullptr) mImpl->platform->setPointerCapture(false);
    mImpl->pointerCapture = nullptr;
  }
}

Layer* Window::pointerCapture() const noexcept {
  return mImpl != nullptr ? mImpl->publicPointerCapture.lock().get() : nullptr;
}

std::uint32_t Window::pointerCaptureId() const noexcept {
  return mImpl != nullptr ? mImpl->publicPointerCaptureId : 0;
}

bool Window::keyDown(const KeyEvent& event) {
  if (mImpl == nullptr) return false;
  mImpl->dispatchKey(event, true);
  return true;
}

bool Window::keyUp(const KeyEvent& event) {
  if (mImpl == nullptr) return false;
  mImpl->dispatchKey(event, false);
  return true;
}

bool Window::textInput(const char32_t character) {
  if (mImpl == nullptr) return false;
  mImpl->dispatchText(character);
  return true;
}

bool Window::textComposition(const std::string& text) {
  if (mImpl == nullptr) return false;
  mImpl->dispatchComposition(text);
  return true;
}

bool Window::textCommit(const std::string& text) {
  if (mImpl == nullptr) return false;
  mImpl->dispatchCommit(text);
  return true;
}

void Window::setImeCandidates(std::vector<std::string> candidates, const size_t selected) {
  if (mImpl == nullptr) return;
  mImpl->showCandidates(std::move(candidates), selected);
}

void Window::clearImeCandidates() {
  if (mImpl == nullptr || mImpl->candidates == nullptr) return;
  mImpl->candidates->setCandidates({});
  mImpl->candidates->setVisible(false);
  mImpl->markFrameNeeded();
}

bool Window::imeCandidatesVisible() const noexcept {
  return mImpl != nullptr && mImpl->candidates != nullptr && mImpl->candidates->visible();
}

size_t Window::imeCandidateCount() const noexcept {
  return mImpl != nullptr && mImpl->candidates != nullptr ? mImpl->candidates->candidates().size() : 0;
}

size_t Window::imeCandidateSelected() const noexcept {
  return mImpl != nullptr && mImpl->candidates != nullptr ? mImpl->candidates->selected() : 0;
}

bool Window::scroll(const ScrollEvent& event) {
  if (mImpl == nullptr) return false;
  mImpl->dispatchScroll(event);
  return true;
}

bool Window::gesture(const GestureEvent& event) {
  if (mImpl == nullptr) return false;
  return mImpl->dispatchGesture(event);
}

void Window::drop(const DropEvent& event) {
  if (mImpl != nullptr) mImpl->dispatchDrop(event);
}

uint64_t Window::pushOverlay(std::shared_ptr<Layer> layer, OverlayOptions options) {
  if (mImpl == nullptr) return 0;
  return mImpl->pushOverlay(std::move(layer), std::move(options));
}

bool Window::dismissOverlay(const uint64_t id) {
  return mImpl != nullptr && mImpl->dismissOverlay(id);
}

bool Window::dismissTopOverlay() {
  return mImpl != nullptr && mImpl->dismissTopOverlay();
}

void Window::dismissAllOverlays() {
  if (mImpl != nullptr) mImpl->dismissAllOverlays();
}

bool Window::hasOverlay() const noexcept {
  return mImpl != nullptr && mImpl->hasOverlay();
}

UndoStack& Window::undoStack() {
  static UndoStack unavailable;
  return mImpl != nullptr ? mImpl->undoStack : unavailable;
}

const UndoStack& Window::undoStack() const {
  return const_cast<Window*>(this)->undoStack();
}

bool Window::beginDrag(DragPayload payload, std::shared_ptr<Layer> preview) {
  return mImpl != nullptr && mImpl->beginDrag(std::move(payload), std::move(preview));
}

DragEffect Window::dragHover(const DragPayload& payload, const Point position) {
  if (mImpl == nullptr || mImpl->root == nullptr) return DragEffect::None;
  DragEvent event;
  event.position = position;
  event.payload = payload;
  Layer* hit = mImpl->root->hitTest(position);
  Layer* acceptor = nullptr;
  DragEffect effect = DragEffect::None;
  for (Layer* layer = hit; layer != nullptr; layer = layer->parent()) {
    const DragEffect candidate = layer == mImpl->hoverDragTarget
                                   ? layer->onDragOver(event)
                                   : layer->onDragEnter(event);
    if (candidate != DragEffect::None) {
      acceptor = layer;
      effect = candidate;
      break;
    }
  }
  if (mImpl->hoverDragTarget != nullptr && mImpl->hoverDragTarget != acceptor) {
    mImpl->hoverDragTarget->onDragLeave();
  }
  mImpl->hoverDragTarget = acceptor;
  mImpl->hoverDragEffect = effect;
  mImpl->markFrameNeeded();
  return effect;
}

void Window::dragLeave() {
  if (mImpl == nullptr || mImpl->hoverDragTarget == nullptr) return;
  mImpl->hoverDragTarget->onDragLeave();
  mImpl->hoverDragTarget = nullptr;
  mImpl->hoverDragEffect = DragEffect::None;
  mImpl->markFrameNeeded();
}

bool Window::dragDrop(const DragPayload& payload, const Point position) {
  if (mImpl == nullptr || mImpl->root == nullptr) return false;
  DropEvent drop;
  drop.position = position;
  drop.payload = payload;
  drop.effect = mImpl->hoverDragEffect;
  bool accepted = false;
  Layer* hit = mImpl->root->hitTest(position);
  for (Layer* layer = hit; layer != nullptr; layer = layer->parent()) {
    if (layer->onDrop(drop)) {
      accepted = true;
      break;
    }
    if (layer == mImpl->hoverDragTarget) break;
  }
  dragLeave();
  return accepted;
}

void Window::cancelDrag() {
  if (mImpl != nullptr) mImpl->cancelDrag();
}

bool Window::isDragging() const noexcept {
  return mImpl != nullptr && mImpl->isDragging();
}

const DragPayload* Window::dragPayload() const noexcept {
  return mImpl != nullptr ? mImpl->currentDragPayload() : nullptr;
}

void Window::setThemeMode(const ThemeMode mode) {
  if (mImpl == nullptr || mImpl->themeMode == mode) return;
  mImpl->themeMode = mode;
  const bool dark = mode == ThemeMode::Dark ||
                    (mode == ThemeMode::System && mImpl->platform != nullptr &&
                     mImpl->platform->prefersDarkAppearance());
  setTheme(dark ? Theme::dark() : Theme::light());
}

void Window::setStyleSheet(std::shared_ptr<const StyleSheet> sheet) {
  if (mImpl == nullptr) return;
  mImpl->styleSheet = std::move(sheet);
  if (mImpl->root != nullptr) {
    mImpl->root->setStyleSheet(mImpl->styleSheet);
  }
  mImpl->markFrameNeeded();
}

std::shared_ptr<const StyleSheet> Window::styleSheet() const noexcept {
  return mImpl != nullptr ? mImpl->styleSheet : nullptr;
}

void Window::refreshThemeMode() {
  if (mImpl == nullptr || mImpl->themeMode != ThemeMode::System) return;
  const bool dark = mImpl->platform != nullptr && mImpl->platform->prefersDarkAppearance();
  auto next = std::make_shared<const Theme>(dark ? Theme::dark() : Theme::light());
  // While high contrast is on, the resolved light/dark theme is what the app gets back when the mode
  // turns off; applying it now would replace the system palette.
  if (mImpl->highContrast) {
    mImpl->baseTheme = std::move(next);
    return;
  }
  applyResolvedTheme(std::move(next));
}

void Window::applySystemAppearance(const SystemAppearance& appearance) {
  if (mImpl == nullptr) return;
  mImpl->systemAppearance = appearance;
  // The policy is process-wide because animations start from layers that do not know their window.
  setReduceMotion(appearance.reduceMotion);
  const bool wantHighContrast = appearance.highContrast && isUsable(appearance.colors);
  if (wantHighContrast) {
    if (!mImpl->highContrast) {
      if (mImpl->theme != nullptr) mImpl->baseTheme = mImpl->theme;
      mImpl->highContrast = true;
    }
    applyResolvedTheme(std::make_shared<const Theme>(highContrastTheme(appearance.colors)));
    return;
  }
  if (mImpl->highContrast) {
    mImpl->highContrast = false;
    if (mImpl->baseTheme != nullptr) {
      applyResolvedTheme(std::move(mImpl->baseTheme));
      mImpl->baseTheme.reset();
    } else {
      refreshThemeMode();
    }
  }
  // Normal appearance: tint the built-in/current theme with the system accent. The untouched base
  // theme is retained so a later accent change replaces rather than compounds the override.
  if (appearance.accentColor != 0 && mImpl->theme != nullptr) {
    if (!mImpl->accentApplied) {
      mImpl->accentBaseTheme = mImpl->theme;
      mImpl->accentApplied = true;
    }
    const Theme next = themeWithAccent(*mImpl->accentBaseTheme, colorFromArgb(appearance.accentColor));
    applyResolvedTheme(std::make_shared<const Theme>(next));
  } else if (mImpl->accentApplied) {
    mImpl->accentApplied = false;
    if (mImpl->accentBaseTheme != nullptr) applyResolvedTheme(std::move(mImpl->accentBaseTheme));
    mImpl->accentBaseTheme.reset();
  }
}

bool Window::highContrast() const noexcept {
  return mImpl != nullptr && mImpl->highContrast;
}

SystemAppearance Window::systemAppearance() const {
  return mImpl != nullptr ? mImpl->systemAppearance : SystemAppearance{};
}

Window::ThemeMode Window::themeMode() const noexcept {
  return mImpl != nullptr ? mImpl->themeMode : ThemeMode::Dark;
}

void Window::applyResolvedTheme(std::shared_ptr<const Theme> theme) {
  if (mImpl == nullptr || theme == nullptr) return;
  auto next = std::move(theme);
  // A window that still uses the theme background should follow it; an application that supplied a
  // custom clear colour keeps that colour across theme switches.
  if (mImpl->theme != nullptr && mImpl->options.clearColor == mImpl->theme->background) {
    mImpl->options.clearColor = next->background;
  }
  mImpl->theme = std::move(next);
  if (mImpl->root != nullptr) {
    mImpl->root->setTheme(mImpl->theme);
    // The window's sheet has to reach the new tree, exactly like the theme does.
    mImpl->root->inheritStyleSheet(mImpl->styleSheet);
    mImpl->root->attachToWindow(this);
  }
  mImpl->markFrameNeeded();
}

void Window::setTheme(Theme theme) {
  if (mImpl == nullptr) return;
  auto next = std::make_shared<const Theme>(std::move(theme));
  // While high contrast is on, what the application installs is remembered rather than applied: the
  // system palette wins until the mode turns off, and the app then gets the theme it asked for.
  if (mImpl->highContrast) {
    mImpl->baseTheme = std::move(next);
    return;
  }
  applyResolvedTheme(std::move(next));
}

void Window::setClearColor(const Color color) {
  if (mImpl == nullptr) return;
  mImpl->options.clearColor = color;
  mImpl->damageAll();
  mImpl->markFrameNeeded();
}

Color Window::clearColor() const noexcept {
  return mImpl != nullptr ? mImpl->options.clearColor : Color{};
}

const Theme& Window::theme() const noexcept {
  static const Theme fallback = Theme::dark();
  return mImpl != nullptr && mImpl->theme != nullptr ? *mImpl->theme : fallback;
}

} // namespace coral::ui
