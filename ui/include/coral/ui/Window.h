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

#ifndef CORAL_UI_WINDOW_H
#define CORAL_UI_WINDOW_H

#include <coral/core/observer/Event.h>
#include <coral/core/observer/Observation.h>

#include <coral/graphics/ExternalImage.h>
#include <coral/ui/TextureColor.h>
#include <coral/ui/Types.h>

#include <coral/ui/Event.h>
#include <coral/ui/Geometry.h>
#include <coral/ui/Layer.h>
#include <coral/ui/Renderer.h>
#include <coral/ui/RendererCapabilities.h>
#include <coral/ui/Overlay.h>
#include <coral/ui/SystemAppearance.h>
#include <coral/ui/platform/WindowExtension.h>
#include <coral/ui/Theme.h>
#include <coral/ui/Undo.h>
#include <coral/ui/WindowChrome.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace graphics::gpu {
class JobSystem;
} // namespace graphics::gpu

namespace backend {
class Device;
} // namespace backend

namespace coral::ui {

/**
 * A texture composited behind the SDR UI canvas on the next frame.
 *
 * The destination is normalized top-left coordinates. A window that has not wired an HDR path yet
 * ignores the request; `Cocoa` forwards it to its `WindowSurface`.
 */
struct HdrBackground {
  graphics::ExternalImage image;
  std::shared_ptr<void> owner;
  TextureColorInfo color;
  float x = 0.0f;
  float y = 0.0f;
  float width = 1.0f;
  float height = 1.0f;

  [[nodiscard]] bool valid() const noexcept {
    return image.isValid() && width > 0.0f && height > 0.0f;
  }
};

class CommandRegistry;
class RendererDevice;
struct AccessibilityNode;
struct WindowImpl;

namespace host {
class ThreadedRenderHost;
}

/**
 * When a window produces frames.
 *
 * `Continuous` renders whenever the loop wakes, which is the first-milestone behaviour. `OnDemand`
 * renders only after `requestFrame` (input, a posted task, an animation, a content frame), which is
 * what keeps an idle editor from recording and submitting 60 frames a second.
 */
/** Result passed to a sheet completion handler. */
enum class SheetResult : int {
  Cancelled = 0,
  Accepted = 1,
};

enum class FramePolicy {
  Continuous,
  OnDemand,
};

/**
 * Which side owns the device and presents the frame.
 *
 * `SameThread` (the default): the UI thread records and presents on the same thread.
 * `RenderThread` records a `FramePacket` on the UI thread and submits it to a render thread that owns
 * the device. Headless, Windows native and X11 native targets are supported; Wayland is refused
 * because its surface shares the wl_display event queue with UI input dispatch until that queue is
 * moved to the render thread. Presentation completion, async resize and multi-window sharing one
 * render host are wired; `Application` installs the shared host for threaded windows.
 */
enum class RenderHostKind {
  SameThread,
  RenderThread,
};

/** Where the last frame's wall clock went; all values are milliseconds. */
struct FrameTimings {
  /** Animation advance plus the layout pass (the phases before any drawing). */
  double update = 0.0;
  /** The measure + layout pass, a subset of `update`. Zero when the frame relaid nothing out. */
  double layout = 0.0;
  /** Recording the tree (and any overlay) into the frame's command stream. */
  double draw = 0.0;
  /** The tree-recording part of `draw`, excluding the content-frame and overlay bookkeeping. */
  double paint = 0.0;
  double present = 0.0;
  double total = 0.0;
  bool valid = false;
};

/** Cumulative frame counters for a diagnostics overlay or a product status line. */
/** The presentation color space requested by a Window. */
enum class OutputColorSpace : uint8_t {
  Srgb,
  DisplayP3,
  ExtendedLinearP3,
  Hdr10Pq,
};

struct FrameStatistics {
  uint64_t frames = 0;
  uint32_t recoveries = 0;
  double lastTotalMilliseconds = 0.0;
  double averageTotalMilliseconds = 0.0;
  double lastPresentMilliseconds = 0.0;
  /** The render host serving this window; the render-thread path also fills the queue/drop counters. */
  RenderHostKind hostKind = RenderHostKind::SameThread;
  /** The window's refresh rate in Hz, or 0 when the platform does not report one. */
  double refreshHertz = 0.0;
  /**
   * Render-thread host: packets waiting for the render thread (0 or 1, because it keeps only the newest).
   *
   * The same-thread path presents on the UI thread and always reports 0.
   */
  uint32_t queueDepth = 0;
  /** Render-thread host: packets superseded by a newer one before the render thread picked them up. */
  uint64_t droppedFrames = 0;
  /** Render-thread host: frames the render thread could not present (device loss and similar). */
  uint64_t failedFrames = 0;
  /** The renderer's record stage and driver submit for the last frame, in milliseconds (0 if unknown). */
  double lastRenderMilliseconds = 0.0;
  double lastExecuteMilliseconds = 0.0;
  /** The device's own time for the last completed frame, from timestamp queries (0 if unavailable). */
  double lastGpuMilliseconds = 0.0;
  /** Bytes of texture and buffer memory the device holds live (VRAM residency). */
  uint64_t residentBytes = 0;
  /** Content counters for the current layer tree. */
  uint32_t layers = 0;
  uint32_t visibleLayers = 0;
  /**
   * Layers that asked for a repaint / a layout pass when this frame started.
   *
   * These are the retained-mode counters: one control changing colour should move `dirtyNodes` by
   * one and leave `layoutDirtyNodes` at zero; a text or size change moves both. A frame that moves
   * neither is a retained replay with no work.
   */
  uint32_t dirtyNodes = 0;
  uint32_t layoutDirtyNodes = 0;
  /** The frame's damage rectangle as a fraction of the window; 0 when the frame was a full repaint. */
  double damagedAreaRatio = 0.0;
  /**
   * How many repaint boundaries rebuilt their display list in this frame.
   *
   * A static frame must report 0 (nothing re-recorded), and a change confined to one boundary must
   * report 1. This is the §9 gate for "only the changed boundary is rebuilt"; it is the counter R3/R4
   * decisions are supposed to be based on, so it exists before those stages do.
   */
  uint32_t repaintedBoundaries = 0;
  /**
   * Layers the draw pass skipped because their paint rectangle missed the clip.
   *
   * This is the counter that says a scrolled page costs what its viewport shows: a frame that draws a
   * 2400-row list should report most rows here and only a viewport's worth of drawing work.
   */
  uint32_t culledLayers = 0;
  /**
   * Boundary lists the last frame was assembled from, or 0 when it recorded everything into one list.
   *
   * A frame that reports a non-zero count went through the frame plan: content recorded once, boundaries
   * lent rather than re-recorded, which is R3's frame shape.
   */
  uint32_t framePlanItems = 0;
  /** Composite items the frame was assembled from: boundaries + composited viewports + overlays. */
  uint32_t compositeItems = 0;
  /** Bytes of recorded lists the frame lent instead of copying; the complement of `frameListBytes`. */
  uint64_t lentListBytes = 0;
  /** Lists the device actually received: 1 for a flattened frame, 1 + `framePlanItems` for a planned one. */
  uint32_t presentItems = 0;
  /**
   * Command buffers (GPU render passes) the last frame took to present those lists.
   *
   * Every list opens its own pass unless it fits the frame that is already open, so this is the number
   * the plan path minimizes: a plan frame that lends three lists in one pass reports 1.
   */
  uint32_t commandBuffers = 0;
  /** Draw calls and batches the last frame's lists produced, summed over the frame. */
  uint32_t drawCalls = 0;
  uint32_t batches = 0;
  /**
   * Where the last frame's CPU time went, in milliseconds, summed over every list it was made of.
   *
   * The renderer's own stages: a plan frame is several lists and each is precompiled, assembled and
   * recorded, so only the totals across the frame say where its milliseconds are.
   */
  struct RenderStages {
    double fields = 0.0;
    double placeImages = 0.0;
    double precompile = 0.0;
    double targets = 0.0;
    double arena = 0.0;
    double vertexUpload = 0.0;
    double record = 0.0;
    double execute = 0.0;
    double total = 0.0;
    /** The parts of record by draw source; they add up to at most record. */
    double rect = 0.0;
    double gradient = 0.0;
    double image = 0.0;
    double path = 0.0;
    double field = 0.0;
    double composite = 0.0;
  } renderStages;

  /**
   * Bytes of recorded lists copied into the frame.
   *
   * Static frames must report 0; a frame that redraws copies every replayed list, which is the cost
   * R3 would remove.
   */
  uint64_t frameListBytes = 0;
  /** True when the window presented HDR/EDR content rather than SDR. */
  bool hdrOutput = false;
  /** The actual color space granted by the backend. */
  OutputColorSpace outputColorSpace = OutputColorSpace::Srgb;
};

/**
 * A native window with a layer tree, or the headless surface the tests use.
 *
 * The window owns one `gpu::WindowSurface` and one layer tree. Its run loop is the M0/M1 frame loop:
 * pump platform events, ask the `FrameClock` for the next frame, draw the tree, present. In headless
 * mode the same loop draws into an offscreen `gpu::Surface`, which is how layout and drawing are
 * tested without a display (and how a screenshot is produced).
 *
 * ## Threading
 *
 * The window and its layers are thread-affine: create, render and destroy them on one thread. The
 * platform message loop also runs there, so no lock is needed around the tree.
 */
namespace win32 {
class Win32WindowExtension;
}

namespace linux_platform {
class LinuxWindowExtension;
}

namespace cocoa {
class CocoaWindowExtension;
}

class Window final : public Renderer {
  friend class Application;
  friend struct WindowImpl;

public:
  enum class NativePlatform {
    Auto,
    Win32,
    X11,
    Wayland,
    Cocoa,
  };

  /** One native toolbar item; `symbol` is an SF Symbol name on macOS. */
  struct ToolbarItem {
    std::string id;
    std::string label;
    std::string symbol;
    std::string tooltip;
    /** Optional native view (`NSView*` on macOS) used instead of the standard toolbar button. */
    void* nativeView = nullptr;
    /** Insert an NSToolbar flexible-space item. */
    bool flexibleSpace = false;
    /** Insert an NSToolbar separator item. */
    bool separator = false;
  };

  /** One item in a native NSMenu. */
  struct NativeMenuItem {
    std::string id;
    std::string title;
    bool separator = false;
    bool enabled = true;
    bool checked = false;
    /** Optional accelerator, for example "Ctrl+S" or "F5". */
    std::string shortcut;
    std::vector<NativeMenuItem> children;
    /** Optional image path for a native menu item; ignored by backends without menu icons. */
    std::string iconPath;
  };

  /** One native titlebar accessory segment. */
  struct TitlebarAccessoryItem {
    std::string label;
    std::string symbol;
  };

  /** One native sidebar row. */
  struct SidebarItem {
    std::string id;
    std::string label;
    std::string symbol;
    /** A non-selectable section header in the native source list. */
    bool group = false;
    /** Nested rows; the native sidebar uses an NSOutlineView. */
    std::vector<SidebarItem> children;
    /** Allows the native outline row label to be edited in place. */
    bool editable = false;
  };

  /** macOS native toolbar visuals. Automatic follows the current platform default. */
  enum class ToolbarStyle : uint8_t {
    Automatic,
    Expanded,
    Preference,
    Unified,
    UnifiedCompact,
  };

  /** One item in the native sidebar context menu. */
  struct SidebarContextAction {
    std::string id;
    std::string title;
  };

  /** macOS native window tabbing preference; ignored by the other backends. */
  enum class TabbingMode : uint8_t {
    Automatic,
    Preferred,
    Disallowed,
  };

  /** Windows backdrop material; other platforms ignore it. */
  /** OS power/session transitions a native window reports. */
  enum class PowerEvent : uint8_t {
    Suspend,
    Resume,
    SessionLock,
    SessionUnlock,
    DisplayChange,
  };

  using PowerEventHandler = std::function<void(PowerEvent)>;
  /**
   * Cross-platform window backdrop. Windows implements Mica/Acrylic; the macOS backend maps the
   * material values to NSVisualEffectMaterial; backends without a compositor backdrop ignore it.
   */
  enum class Backdrop : uint8_t {
    None,
    Mica,
    Acrylic,
    Sidebar,
    HeaderView,
    UnderWindowBackground,
    ContentBackground,
    HUDWindow,
  };

  /**
   * Whether the OS (system) or the framework (client) draws the title bar and border.
   *
   * `Client` is the mode a player or an editor uses for a custom header. The window keeps its system
   * frame styles -- snap, double-click-to-maximize, edge resize and the system menu keep working --
   * but the framework stops painting the non-client area, answers the platform's hit test from
   * `hitTestWindowChrome()` and lets the application draw the whole title bar. A press on a passive
   * layer (the bar's background, the title text) drags the window; a press on a control belongs to the
   * control.
   *
   * The macOS backend keeps the native frame: `Client` is accepted but the window reports `System`,
   * because the window server owns drag, edge resize, zoom and the traffic lights. The backend
   * applies the macOS equivalent of a custom caption when `Client` is requested -- a full-size
   * content view under a transparent titlebar with the native title hidden and the traffic lights
   * kept -- and `safeAreaInsets()` reports both the titlebar height and the width the traffic
   * lights occupy. `fullSizeContentView` with `titlebarVisible(false)` and
   * `windowButtonsVisible(true)` is the same layout requested explicitly.
   *
   * A control the application draws in the macOS titlebar band is still clickable: the backend
   * routes a press on a non-passive layer to the layer tree, while passive band areas remain a
   * native window drag and the traffic lights keep their own handling. Keep such a toolbar to the
   * right of `safeAreaInsets().left`; a native toolbar or titlebar accessory owns the band instead.
   */
  enum class Decorations : uint8_t { System, Client };
  struct Options {
    /**
     * Initial client size.
     *
     * Native Windows and Linux windows interpret it as device pixels; a macOS window interprets it
     * as points, because AppKit's window geometry is point-based. The layer tree still lays out at
     * `width() / uiScale()` logical units on every platform.
     */
    int width = 1280;
    /** Initial client size (device pixels; points on macOS). */
    int height = 720;
    std::string title = "Coral UI";
    /** Desktop application id: Wayland `app_id`, X11 `WM_CLASS`, used for grouping and the task bar. */
    std::string appId = "coral-ui";
    /** Render into an offscreen surface and never create a native window. */
    bool headless = false;
    /**
     * Opt into the platform text-services backend (Windows TSF). The default IMM32/IME path remains
     * active on Windows; TSF is an opt-in client while composition integration is completed.
     */
    bool textServices = false;
    /**
     * Force a pure CPU raster frame sink. `Auto` uses the platform GPU path; `Raster` creates a
     * headless bitmap-backed window with no device at all.
     */
    RendererBackend rendererBackend = RendererBackend::Auto;
    /** When frames are produced. `OnDemand` needs `requestFrame` (input, tasks and animations do it). */
    FramePolicy framePolicy = FramePolicy::OnDemand;

    /**
 * Whether the UI thread also owns the device (`SameThread`) or records packets for a render
 * thread (`RenderThread`). Defaults to `SameThread`, the historical path.
     */
    RenderHostKind renderHost = RenderHostKind::SameThread;

    /**
     * Worker pool for the renderer's CPU stages, or null to let the window create one.
     *
     * Coverage-field rasterisation, path precompilation and the image placement stage are parallel
     * across independent work, and they are the window's largest CPU cost on a frame that reveals new
     * content: measured at 3840x2400, a page's first paint spends 50 ms rasterising its coverage fields
     * on one thread. The renderer's own measurement puts the pool at a 3.9x speed-up of that stage.
     *
     * Null asks the window to create and own a pool sized to the machine, which is what an application
     * wants unless it already has one: pass a pool here to share it (it is **borrowed**, so it must
     * outlive the window) or to control its thread count. The pool is also handed to a render-thread
     * host, so every path the window can take uses it.
     */
    graphics::gpu::JobSystem* jobSystem = nullptr;

    /**
     * Advanced: an application/session host shared by several windows. `Application` installs one
     * automatically for render-thread windows; a single window leaves it null and owns its own host.
     */
    std::shared_ptr<host::ThreadedRenderHost> sharedRenderHost;
    /** Headless runs stop after this many frames; 0 means no limit. */
    int frameLimit = 0;
    /**
     * Native backend preference.
     *
     * Linux only: Auto prefers Wayland when WAYLAND_DISPLAY is set and falls back to X11 when the
     * Wayland connection or surface creation fails; X11/Wayland force one native backend. On macOS
     * `Cocoa` is the only native backend and `Auto` selects it; Windows ignores the field.
     */
    NativePlatform platform = NativePlatform::Auto;
    Color clearColor = Color::MakeRGBA8(24, 26, 32, 255);
    bool enableValidation = false;

    /**
     * Where to place the native window, in virtual-screen coordinates; unset keeps the platform default.
     *
     * An acceptance run that has to cover a specific monitor names that monitor's origin here (the
     * secondary display on a two-monitor desktop can start at a negative x). Headless windows ignore it.
     */
    std::optional<Point> position;

    /**
     * Ask for a PQ (HDR10) presentation when the display offers one.
     *
     * The canvas draws sRGB-encoded colours; the presentation pass converts them with the BT.2408 white
     * point. A display without HDR10 keeps the SDR picture (`FrameStatistics::hdrOutput` says which one
     * happened). `CORAL_HDR_OUTPUT=1` in the environment requests the same thing.
     */
    bool hdrOutput = false;

    /**
     * Requested presentation color space. `hdrOutput` is the compatibility shorthand for
     * Hdr10Pq; an explicit non-Srgb value wins.
     */
    OutputColorSpace outputColorSpace = OutputColorSpace::Srgb;

    /** Windows: DWM backdrop material for a system-framed window. */
    Backdrop backdrop = Backdrop::None;

    /**
     * An existing renderer device to share with this window, or null to create one.
     *
     * Native Win32/X11/Wayland windows can share a device; the handle must outlive every window
     * that borrowed it. `Application` owns the handle and passes it to every window.
     */
    std::shared_ptr<RendererDevice> sharedDevice;

    /**
     * Which renderer API to prefer, or `Auto` to let the platform choose.
     *
     * Normal applications leave this at `Auto`. The explicit values exist for backend conformance
     * tests and benchmarking; no application needs to know whether frames land on a GPU or a raster
     * surface.
     */
    RendererApi rendererApi = RendererApi::Auto;

    /**
     * Logical-to-physical pixels. 0 means "automatic": the platform DPI for a native window and 1.0
     * for a headless one. A non-zero value overrides it (a design preview at 2x, a test at 1.5x).
     */
    float uiScale = 0.0f;
    /** When false, an automatic scale stays 1.0 even on a high-DPI display. */
    bool useDpiScale = true;

    /**
     * macOS only: AppKit frame autosave name, so the window restores its frame across launches.
     * Empty disables frame saving; the position is centred as before.
     */
    std::string frameAutosaveName;

    /** macOS only: native window tabbing preference. */
    TabbingMode tabbingMode = TabbingMode::Automatic;

    /**
     * macOS only: extend the content view under a transparent titlebar
     * (NSWindowStyleMaskFullSizeContentView). Use `safeAreaInsets().top` to keep content clear of
     * the titlebar and `safeAreaInsets().left` to keep it clear of the traffic lights. In native
     * fullscreen the inset is also reported without this option, because the titlebar/toolbar
     * overlays the content. Requesting `Decorations::Client` turns this layout on implicitly.
     */
    bool fullSizeContentView = false;
    /** macOS only: default newly attached Menu/ContextMenu layers to native NSMenu presentation. */
    bool nativeMenus = false;
    /** macOS only: toolbar visual style. */
    ToolbarStyle toolbarStyle = ToolbarStyle::Automatic;
    /** macOS only: hide the native toolbar in full screen until the pointer reaches the top edge. */
    bool fullscreenToolbarAutoHide = true;
    /**
     * macOS only: show the title in the titlebar. A client caption draws its own, so it stays
     * hidden.
     */
    bool titlebarVisible = true;
    /**
     * macOS only: show the close/minimize/zoom buttons. A client caption keeps them shown by
     * default.
     */
    bool windowButtonsVisible = true;

    /**
     * Whether the OS or the framework draws the title bar and border.
     *
     * Set at creation so the first visible frame already has the requested frame. Calling
     * `setDecorations()` after creation works too, but the window has to recompute its non-client area
     * and can flash the native frame.
     */
    Decorations decorations = Decorations::System;

    /** Chrome geometry for client-side decorations; ignored in system-decoration mode. */
    WindowChromeMetrics chromeMetrics;

    /** macOS only: AppKit state-restoration identifier; empty disables restoration. */
    std::string restorationIdentifier;
  };

  ~Window() override;
  Window(const Window&) = delete;
  Window& operator=(const Window&) = delete;

  /** @return null when no device (or, for a native window, no platform window) could be created. */
  [[nodiscard]] static std::unique_ptr<Window> create(const Options& options);

  /**
   * The reason the last `create()` on this thread returned null.
   *
   * Platform and host creation failures otherwise have no object to report diagnostics through; a
   * caller that shows an error message (or a test that expects a rejection) reads this instead.
   */
  [[nodiscard]] static std::string lastCreationError();

  void setRoot(std::shared_ptr<Layer> root);

  /**
   * A layer the window draws above the page and above its own popups, laid out at the window size.
   *
   * This is the slot for a development panel (frame statistics, a debug HUD, a profiler readout) that
   * has to survive root rebuilds and stay readable while a menu is open. The layer is hit-test
   * transparent, so it never takes a click away from the product; a `Flex` in this slot positions its
   * children absolutely, which is how a fixed-size panel goes in a corner.
   *
   * Pass nullptr (or call `clearOverlay`) to remove it.
   */
  void setOverlay(std::shared_ptr<Layer> overlay);
  /** Removes the overlay layer; safe when none is set. */
  void clearOverlay();
  /** The layer passed to `setOverlay`, or null. */
  [[nodiscard]] const std::shared_ptr<Layer>& overlay() const noexcept;
  [[nodiscard]] const std::shared_ptr<Layer>& root() const noexcept;
  /** A snapshot for a platform accessibility bridge; safe to call at any time. */
  [[nodiscard]] AccessibilityNode accessibilityTree() const;

  /**
   * Focusable nodes in platform tab order, copied out of the temporary tree.
   *
   * A platform AX bridge can consume this directly without re-sorting children itself.
   */
  [[nodiscard]] std::vector<AccessibilityNode> accessibilityFocusNodes() const;
  [[nodiscard]] Layer* focusedLayer() const noexcept;

  /**
   * The topmost visible focus scope, or null when focus is not trapped.
   *
   * A recycling list uses this before re-focusing a row so a restored row cannot steal focus out of
   * a modal/popup scope that appeared while the row was detached.
   */
  [[nodiscard]] Layer* activeFocusScope() const noexcept;

  [[nodiscard]] int width() const noexcept;
  [[nodiscard]] int height() const noexcept;

  /** Updates the native title bar/task switcher name. No-op on a headless window. */
  void setTitle(std::string title);
  [[nodiscard]] const std::string& title() const noexcept;
  /**
   * macOS document proxy icon / represented file; empty clears it. Other platforms ignore it.
   */
  void setRepresentedFile(std::string path);
  [[nodiscard]] const std::string& representedFile() const noexcept;
  /** Convenience: set the represented path (when non-empty) and clear the edited state. */
  void markDocumentSaved(std::string path = {});
  /**
   * macOS document-edited dot in the close button; other platforms keep the state for the window.
   */
  void setDocumentEdited(bool edited);
  [[nodiscard]] bool isDocumentEdited() const noexcept;

  /** Moves the native window's top-left to screen coordinates (@p x, @p y), in device pixels. */
  void setPosition(int x, int y);

  /**
   * Loads a native window icon from an image file; empty removes it.
   *
   * macOS has no per-window icon: this maps to `NSApplication.applicationIconImage`, which is
   * process-wide. Windows sets the window's own HICON; X11/Wayland currently ignore it.
   */
  void setIcon(std::string_view path);
  /** Sets the native minimum client size; 0 disables that axis. Already-clamped by the platform. */
  void setMinimumSize(int width, int height);
  [[nodiscard]] int minimumWidth() const noexcept;
  [[nodiscard]] int minimumHeight() const noexcept;

  /** Enters/leaves native fullscreen. Wayland lets the compositor decide the final state. */
  void setFullscreen(bool fullscreen);
  [[nodiscard]] bool isFullscreen() const noexcept;

  /** The pointer shape the window requests; a control can override it while hovered. */
  enum class Cursor : uint8_t {
    Arrow,
    IBeam,
    Hand,
    ResizeHorizontal,
    ResizeVertical,
    Move,
    Crosshair,
    NotAllowed,
    Wait,
  };

  void setCursor(Cursor cursor);
  [[nodiscard]] Cursor cursor() const noexcept;


  /** macOS only: use native NSMenu for attached Menu/ContextMenu layers by default. */
  void setNativeMenusEnabled(bool enabled);
  [[nodiscard]] bool nativeMenusEnabled() const noexcept;

  /** macOS only: native window toolbar appearance. */
  void setToolbarStyle(ToolbarStyle style);
  [[nodiscard]] ToolbarStyle toolbarStyle() const noexcept;
  /** macOS only: titlebar title and standard window buttons. */
  void setTitlebarVisible(bool visible);
  void setWindowButtonsVisible(bool visible);

  /**
   * Shows an AppKit `NSView` in a native NSPopover anchored to a logical window rectangle.
   * The view is borrowed and must outlive the popover.
   */
  void showNativePopover(void* nativeView, Rect anchor);
  void hideNativePopover();
  [[nodiscard]] bool isNativePopoverVisible() const noexcept;
  [[nodiscard]] bool supportsNativePopover() const noexcept;

  /** Hosts a native view above the Metal content at an absolute logical rectangle. */
  void setNativeViewBounds(void* nativeView, Rect bounds, bool visible);
  void removeNativeView(void* nativeView);

  void setDecorations(Decorations decorations);
  /**
   * Whether the OS (system) or the framework (client) draws the title bar and border.
   *
   * This is the mode the window actually has. A backend that cannot remove its system frame --
   * macOS -- reports `System` even after `Client` was requested; see the enum documentation.
   */
  [[nodiscard]] Decorations decorations() const noexcept;

  /**
   * Replaces the native toolbar items (macOS `NSToolbar`); an empty list removes the toolbar.
   * Other backends currently ignore it.
   */
  void setToolbarItems(std::vector<ToolbarItem> items);
  /** Shows or hides the native toolbar without discarding its items. */
  void setToolbarVisible(bool visible);
  /**
   * macOS only: auto-hide the native toolbar in full screen. The toolbar is revealed when the pointer
   * reaches the top edge and hidden again after leaving it.
   */
  void setToolbarAutoHideInFullScreen(bool enabled);
  [[nodiscard]] bool toolbarAutoHideInFullScreen() const noexcept;
  /**
   * Enables macOS secure event input for password fields. Process-wide and reference-counted by the
   * OS; the backend balances its own enable. Other platforms ignore it.
   */
  void setSecureInputEnabled(bool enabled);
  [[nodiscard]] bool isSecureInputEnabled() const noexcept;
  /** Enables AppKit's exterior focus ring around the content view. */
  void setContentFocusRingEnabled(bool enabled);
  [[nodiscard]] bool contentFocusRingEnabled() const noexcept;

  /** Opens the native print panel for the current frame; false when unsupported/no surface. */
  bool printWindow();
  /** Prints to @p path without showing a panel (PDF by default). */
  bool printToFile(std::string_view path);
  [[nodiscard]] bool supportsPrinting() const noexcept;

  /** Shows the native share sheet for @p text, anchored at a logical window rectangle. */
  void showShareSheet(std::string_view text, Rect anchor = {});
  [[nodiscard]] bool supportsShareSheet() const noexcept;

  /** Sets the Dock tile badge (macOS only); empty clears it. */
  void setDockBadge(std::string_view text);

  /** Windows taskbar progress presentation for a long-running operation. */
  enum class TaskbarProgressState : uint8_t {
    None,
    Normal,
    Indeterminate,
    Paused,
    Error,
  };

  /** One taskbar thumbnail-toolbar button. iconPath must name a file loadable by the platform. */
  struct TaskbarThumbnailButton {
    uint32_t id = 0;
    std::string tooltip;
    std::string iconPath;
  };

  /** Requests Dock user attention (macOS only). */
  void requestUserAttention(bool critical = false);
  /** Called with the item id when a toolbar item is clicked. */
  void setToolbarActionHandler(std::function<void(std::string_view)> handler);

  /** Replaces the native titlebar accessory segments (macOS `NSTitlebarAccessoryViewController`). */
  void setTitlebarAccessoryItems(std::vector<TitlebarAccessoryItem> items);
  void setTitlebarAccessorySelectionHandler(std::function<void(int)> handler);
  /**
   * Installs an arbitrary AppKit `NSView*` as the trailing titlebar accessory (macOS only).
   * The view is borrowed and must outlive the window; pass null to restore the segmented items.
   */
  void setTitlebarAccessoryView(void* nativeView);
  /** Safe-area insets caused by native chrome (top is the titlebar under full-size content). */
  [[nodiscard]] Insets safeAreaInsets() const noexcept;
  /**
   * Called when the macOS titlebar/toolbar safe area changes (fullscreen toolbar reveal/hide,
   * titlebar visibility). Use it to offset a fixed content root.
   *
   * On macOS the `left` inset is the width the window controls occupy under full-size content: a
   * title or toolbar laid out from the content view's leading edge starts after it, which is what
   * `TitleBar` does so its title does not run under the traffic lights.
   */
  void setSafeAreaChangedHandler(std::function<void(Insets)> handler);

  /** Replaces the native sidebar rows (macOS `NSSplitViewController`); empty removes the sidebar. */
  void setSidebarItems(std::vector<SidebarItem> items);
  void setSidebarVisible(bool visible);
  void setSidebarSelectionHandler(std::function<void(std::string_view)> handler);
  /** Called with (id, new label) after an editable sidebar row is committed. */
  void setSidebarEditHandler(
    std::function<void(std::string_view, std::string_view)> handler);
  /** Called after a drag/programmatic sidebar move with the new parent id and index. */
  void setSidebarMoveHandler(
    std::function<void(std::string_view, std::string_view, int)> handler);
  /** Moves an item under parentId (empty for the root) at index; returns false on an invalid target. */
  bool moveSidebarItem(std::string_view id, std::string_view parentId, int index);
  /** Replaces the native sidebar right-click menu; empty removes the menu. */
  void setSidebarContextActions(std::vector<SidebarContextAction> actions);
  /** Called with (sidebar item id, action id). */
  void setSidebarContextActionHandler(
    std::function<void(std::string_view, std::string_view)> handler);
  [[nodiscard]] std::string selectedSidebarItem() const;

  /** Chrome geometry used by client-side decorations; ignored in system-decoration mode. */
  void setChromeMetrics(WindowChromeMetrics metrics);
  [[nodiscard]] const WindowChromeMetrics& chromeMetrics() const noexcept;

  /**
   * Hit-tests a window-local logical point in client-decoration mode.
   *
   * A system-decorated window answers `Client` (the OS owns the frame). In client-decoration mode the
   * layer tree answers first: a point over a layer that handles input is `Client`, and only a point
   * over a passive layer (or no layer at all) is resolved into the caption band, the resize border or
   * one of the three native button zones. A fullscreen window has no chrome and answers `Client`
   * everywhere inside. A platform maps the result to its native hit-test constants; the framework
   * itself only needs it for the client-drawn buttons.
   */
  [[nodiscard]] WindowHit hitTest(Point point) const;

  /** Sets (or replaces) the HDR image composited behind the UI canvas on the next frame. */
  void setHdrBackground(HdrBackground background);
  void clearHdrBackground();

  /**
   * The backend device the window renders through, or null in raster/headless fallback modes.
   *
   * A producer can import its platform texture (for example an IOSurface on macOS) into this
   * device and hand the resulting `graphics::ExternalImage` to a `TextureView`.
   */
  [[nodiscard]] backend::Device* device() const noexcept;

  /**
   * The display's current EDR headroom: 1.0 for SDR, >1 on an EDR-capable display with brightness
   * headroom. This is reporting/foundation only; the canvas still presents SDR sRGB until the
   * CoralGraphics PQ/EDR output stage is wired in.
   */
  [[nodiscard]] float displayHeadroom() const noexcept;
  /** True when the window's display advertises a wide-gamut (Display P3) colour space. */
  [[nodiscard]] bool supportsWideColor() const noexcept;
  /** The actual presentation color space granted by the backend. */
  [[nodiscard]] OutputColorSpace outputColorSpace() const noexcept;

  /** What the window is currently doing, as the platform reports it. */
  enum class State : uint8_t { Normal, Maximized, Minimized, Fullscreen };

  /**
   * Whether the platform can report where the window is on screen.
   *
   * This is a separate state rather than a sentinel coordinate: `-1` is a legitimate position on a
   * virtual desktop (a monitor left of the primary one), and `INT_MIN` cannot share a `Rect` with a
   * real size because `Rect` stores floats -- `INT_MIN + 320` quantizes to a multiple of 256. A
   * separate state keeps `bounds()`'s size exact on every platform while saying plainly that the
   * origin means nothing.
   */
  enum class ScreenPosition : uint8_t {
    /** `bounds()` is a real screen rectangle. */
    Known,
    /** No global placement (Wayland, headless): `bounds()` carries only the client size, at the origin. */
    Unknown,
  };
  /**
   * The current state. Fullscreen dominates, then minimized, then maximized, so a window that is both
   * maximized and fullscreen reports `Fullscreen`.
   */
  [[nodiscard]] State state() const noexcept;
  /**
   * Called when the state changes, whether the user dragged the window to a screen edge, pressed the
   * native maximize button or the application called `maximize()`/`restore()`/`minimize()`/
   * `setFullscreen()`. A custom maximize button uses it to swap its glyph.
   */
  void setStateChangedHandler(std::function<void(State)> handler);

  /**
   * A window-level event, delivered through `observeEvents()`.
   *
   * One tagged payload rather than a type per event keeps a single subscription able to follow every
   * platform notification, and matches how the input event types (`PointerEvent`, `KeyEvent`) carry
   * their data. Read only the fields named for `kind`; every other field keeps its default.
   *
   * Coverage is portable but not identical, because the platforms differ:
   *
   * | Kind | Windows | macOS | X11 | Wayland |
   * |---|---|---|---|---|
   * | `Resized` | native | native | native | native |
   * | `Moved` | native | native | native | not reported (no global position) |
   * | `StateChanged` | native | native | native | native |
   * | `ActiveChanged` | native | native | native | native |
   * | `OcclusionChanged` | not reported | native | approximate | not reported |
   * | `SafeAreaChanged` | not reported | native | not reported | not reported |
   * | `ScaleChanged` | native | native | not reported | native |
   * | `AppearanceChanged` | native | native | not reported | not reported |
   * | `MoveResizeBegan`/`Ended` | native | native (resize only) | derived | derived |
   * | `PointerEntered`/`Left` | native | native (content) | native | native |
   *
   * "Derived" means the platform has no start/end notification (X11 and Wayland send only a
   * configure stream), so the window brackets the drag from the configure traffic itself: the pair
   * is reported when a resize burst starts and when it has been quiet for the backend's settle time.
   * A headless window reports `Resized`, the state changes an API call performs, and nothing else.
   *
   * `PointerEntered`/`PointerLeft` describe the pointer entering or leaving the window surface. On
   * Windows that includes the native caption and border, which a client-decorated window draws
   * itself; X11 and Wayland report the client surface, so the window-manager frame is outside. On
   * macOS the tracking area covers the content view: a native titlebar is outside, while a
   * client/full-size caption spans the whole window.
   */
  struct Event {
    enum class Kind : uint8_t {
      /** Client size changed; also reported for a programmatic resize and on a headless window. */
      Resized,
      /** Screen position changed. Wayland has no global position and never reports it. */
      Moved,
      /** `Window::state()` changed; see `state`. */
      StateChanged,
      /** The window became or resigned the key window; see `active`. */
      ActiveChanged,
      /** The OS hid or revealed the window; see `visible`. */
      OcclusionChanged,
      /** The macOS titlebar/toolbar safe area changed; see `safeArea`. */
      SafeAreaChanged,
      /** The display scale of the window changed; see `dpiScale`/`uiScale`/`width`/`height`. */
      ScaleChanged,
      /** The system appearance changed; see `highContrast`/`reduceMotion`. */
      AppearanceChanged,
      /** An interactive window move/resize drag began. */
      MoveResizeBegan,
      /** The interactive drag ended; the reported size and position are final. */
      MoveResizeEnded,
      /**
       * The pointer entered the window's content or its client-drawn chrome.
       *
       * A player uses the pair to reveal and auto-hide its controls; both fire on state changes, so
       * a window that already has the pointer reports nothing until it leaves and enters again.
       */
      PointerEntered,
      /** The pointer left the window. */
      PointerLeft,
    };

    Kind kind = Kind::Resized;
    /** Client size in device pixels (`Resized`, `ScaleChanged`, and the size at the time of any event). */
    int width = 0;
    int height = 0;
    /** Logical units per device pixel (`Resized`, `ScaleChanged`). */
    float uiScale = 1.0f;
    /** Device pixels per logical unit (`Resized`, `ScaleChanged`). */
    float dpiScale = 1.0f;
    /** Screen bounds in device pixels (`Moved`); the same rectangle `Window::bounds()` returns. */
    Rect bounds;
    /** `StateChanged`: the state the platform reports. */
    State state = State::Normal;
    /** `ActiveChanged`: true when the window became the key window. */
    bool active = false;
    /** `OcclusionChanged`: true when the window is visible again. */
    bool visible = true;
    /** `SafeAreaChanged`: the new insets. */
    Insets safeArea;
    /** `AppearanceChanged`: true while the high-contrast palette is in use. */
    bool highContrast = false;
    /** `AppearanceChanged`: true when the system asks for reduced motion. */
    bool reduceMotion = false;
    /**
     * Whether `bounds`' origin is a real screen position.
     *
     * `Unknown` on Wayland and on a headless window, which have no global placement; `bounds` then
     * carries the client size at the origin and only `width`/`height` are meaningful.
     */
    ScreenPosition screenPosition = ScreenPosition::Known;
  };
  /** Receives each window event; see `observeEvents()`. */
  using EventHandler = std::function<void(const Event&)>;

  /**
   * Subscribes to every window event.
   *
   * The handler runs on the UI thread that emitted the event; the returned observation unsubscribes
   * when it is destroyed. Several components may observe the same window, which the single-slot
   * `set*Handler` calls below cannot do. Pass an `observer::Executor` (for example `ui::UiExecutor`)
   * to marshal a handler to another thread.
   *
   * Events are transitions: a window that is already maximized, active or hidden reports the change
   * only when it moves again. Read `state()`, `isActive()`, `bounds()` or `safeAreaInsets()` for the
   * current value, for example once after subscribing.
   *
   * A headless window emits `Resized` for `resize()` and `StateChanged` for `maximize()`/`restore()`/
   * `minimize()`/`setFullscreen()`; it has no native window, so no other kind is reported.
   */
  [[nodiscard]] observer::Observation observeEvents(EventHandler handler,
      std::shared_ptr<observer::Executor> executor = nullptr) const;

  /**
   * The window's event stream, for a model that binds observers directly.
   *
   * `observeEvents()` is the normal entry point; this accessor exists so an `observer::Event` can be
   * handed to code that already takes one (a `mvvm` binding, a test helper).
   */
  [[nodiscard]] const observer::Event<Event>& events() const noexcept;

  /** Native maximize/restore/minimize. Fullscreen owns the state while it is active. */
  void maximize();
  void restore();
  void minimize();
  [[nodiscard]] bool isMaximized() const noexcept;
  /** True when the OS currently considers this the active/key window. */
  [[nodiscard]] bool isActive() const noexcept;
  /**
   * Called when the native window becomes or resigns the key window.
   *
   * This is the single-slot convenience form of `Event::Kind::ActiveChanged`; new code should use
   * `observeEvents()` so several components can listen. Unlike the event stream, which reports
   * transitions, this handler is called for every native report (a repeated state included).
   */
  void setActiveChangedHandler(std::function<void(bool)> handler);
  [[nodiscard]] bool isMinimized() const noexcept;

  /** Whole-window opacity in [0,1]; platforms without compositing keep the value but ignore it. */
  void setOpacity(float opacity);
  [[nodiscard]] float opacity() const noexcept;
  void setAlwaysOnTop(bool onTop);
  [[nodiscard]] bool isAlwaysOnTop() const noexcept;

  /**
   * Makes this window transient for @p parent: it stays above the parent and must close with it.
   *
   * The relationship is also what `WindowManager::isBlocked` uses to enforce modality.
   */
  void setTransientFor(Window* parent);
  [[nodiscard]] Window* transientFor() const noexcept;
  /** A modal window blocks its transient parent's input until it closes. */
  void setModal(bool modal);
  [[nodiscard]] bool isModal() const noexcept;

  /**
   * Presents @p sheet as a native sheet attached to this window.
   *
   * The parent keeps the shared sheet alive until it ends and completion runs exactly once.
   * Sheets may nest; closing a parent sheet first dismisses its nested child sheet.
   */
  bool presentAsSheet(std::shared_ptr<Window> sheet,
    std::function<void(int)> completion = {});
  /** Ends the current sheet and reports @p result. No-op when no sheet is active. */
  void dismissSheet(int result = static_cast<int>(SheetResult::Cancelled));
  [[nodiscard]] bool isSheet() const noexcept;
  [[nodiscard]] Window* sheetParent() const noexcept;
  [[nodiscard]] Window* presentedSheet() const noexcept;

  /**
   * The window rectangle in screen coordinates (device pixels).
   *
   * Wayland has no global window position and a headless window has no screen, so both return
   * `{0, 0, width, height}`: the client size is real, the origin is not. Check `screenPosition()`
   * (or `Event::screenPosition` inside a handler) before restoring or persisting the origin.
   */
  [[nodiscard]] Rect bounds() const;

  /**
   * Whether `bounds()`' origin is a real screen position.
   *
   * `Known` on Win32, X11 and macOS. `Unknown` on Wayland and on a headless window, whose `bounds()`
   * then only carries the client size at the origin. `Moved` events are only emitted when it is
   * `Known`, because a platform without global placement never reports a move.
   */
  [[nodiscard]] ScreenPosition screenPosition() const noexcept;

  /**
   * Installs a close interceptor, called on the UI thread for a title-bar close / Alt+F4 / `requestClose`.
   *
   * Return true to allow the close, false to veto it (for example after showing a save prompt). The
   * default (no callback) allows the close.
   */
  void setCloseRequestedCallback(std::function<bool()> callback);

  /**
   * Asynchronous close negotiation for documents with a save prompt.
   *
   * The handler receives a completion function; call `complete(true)` to close, or
   * `complete(false)`/never to keep the window open. The legacy synchronous callback above is
   * still used when this handler is empty.
   */
  using CloseRequestHandler = std::function<void(std::function<void(bool)>)>;
  void setCloseRequestHandler(CloseRequestHandler handler);

  /** Requests a close through the interceptor; a native close button uses the same path. */
  void requestClose();

  /**
   * Sets initial geometry before the first frame; the native window is moved/resized immediately.
   *
   * Runs before the first frame so a restored window does not flash at the default position.
   */
  void restoreGeometry(Rect screenBounds);

  /**
   * Raises the window and asks the OS to activate it.
   *
   * Wayland has no client-side activation protocol, and a headless window has no OS presence, so
   * both are no-ops. The call is safe on any platform and does not block.
   */
  void raise();

  /** Processes pending platform messages. @return false when the window is closing. */
  bool pump();

  /** Injects input as if it came from the platform. The tests use these; the WndProc uses them too. */
  bool pointerDown(const PointerEvent& event);
  bool pointerUp(const PointerEvent& event);
  bool pointerMove(const PointerEvent& event);
  /** Delivers a Force Touch pressure update to the hit layer chain. */
  bool pointerPressure(const PointerEvent& event);

  /**
   * Routes every pointer event for @p pointerId to @p layer until it is released.
   *
   * A layer that starts a gesture on press uses this when the gesture has to keep tracking the pointer
   * after it leaves the layer's bounds -- a slider, a splitter, a canvas tool. The capture is held
   * weakly, so a layer removed from the tree loses it instead of leaving a dangling target; a pointer
   * up releases it as well. Mouse events use pointer id 0.
   */
  void setPointerCapture(const std::shared_ptr<Layer>& layer, std::uint32_t pointerId = 0);
  /** Ends a capture started with `setPointerCapture`; safe when none is held. */
  void releasePointerCapture();
  /** The layer currently capturing the pointer, or null. */
  [[nodiscard]] Layer* pointerCapture() const noexcept;
  /**
   * Internal teardown hook: clears hover/capture references inside a removed subtree.
   *
   * A recycled list can remove the row under the pointer while a mouse-drag is in flight; keeping the
   * bare layer pointer would call into freed storage on the next move event.
   */
  void notifyLayerRemoved(const Layer* layer);
  /** The pointer id a capture is held for. */
  [[nodiscard]] std::uint32_t pointerCaptureId() const noexcept;
  bool keyDown(const KeyEvent& event);
  bool keyUp(const KeyEvent& event);
  bool textInput(char32_t character);
  bool textComposition(const std::string& text);
  bool textCommit(const std::string& text);

  /**
   * Shows the input method's candidate list near the focused control's caret.
   *
   * The IME backend supplies the strings (typically `1. candidate`); the window owns presentation,
   * placement and keyboard navigation. An empty list hides the popup.
   */
  void setImeCandidates(std::vector<std::string> candidates, size_t selected = 0);
  void clearImeCandidates();
  [[nodiscard]] bool imeCandidatesVisible() const noexcept;
  [[nodiscard]] size_t imeCandidateCount() const noexcept;
  [[nodiscard]] size_t imeCandidateSelected() const noexcept;
  bool scroll(const ScrollEvent& event);
  /** Delivers a trackpad gesture to the layer under `event.position`; true when handled. */
  bool gesture(const GestureEvent& event);
  /** Injects a file drop as if it came from the platform. */
  void drop(const DropEvent& event);

  /** Draws and presents one frame. */
  bool renderFrame() override;

  [[nodiscard]] RendererKind rendererKind() const noexcept override;
  [[nodiscard]] const RendererCapabilities& capabilities() const noexcept override;
  bool recover() override;

  /**
   * Asks for one frame.
   *
   * Thread-safe and coalescing: any number of requests before the next frame produce one frame. In
   * `Continuous` mode this is a no-op for the loop; in `OnDemand` mode it is what wakes an idle
   * window. Input, `post` and a running `Layer` animation already request frames themselves.
   */
  void requestFrame();

  /** The policy new requests are interpreted under; changing it takes effect on the next loop pass. */
  void setFramePolicy(FramePolicy policy);
  [[nodiscard]] FramePolicy framePolicy() const noexcept;

  /** Stops the run loop after the current pass. Use from the UI thread (a posted task works). */
  void quit();

  /** Where the last completed frame's time went, or an invalid record before the first frame. */
  [[nodiscard]] FrameTimings lastFrameTimings() const noexcept;

  /** Frame count, recovery count and total/average frame time since creation. */
  [[nodiscard]] FrameStatistics frameStatistics() const noexcept;

  /** True when a frame has been requested and not yet produced. */
  [[nodiscard]] bool frameRequested() const noexcept;

  /** Called on the UI thread after a frame has been presented (including a retained replay). */
  void setFrameCallback(std::function<void()> callback);

  /**
   * Adds a frame-completion observer without replacing the legacy `setFrameCallback` slot.
   *
   * Several diagnostics (a stats overlay, a profiler, a test probe) can observe the same window.
   * @return a token for `removeFrameCallback`.
   */
  uint64_t addFrameCallback(std::function<void()> callback);
  void removeFrameCallback(uint64_t id);

  /**
   * Marks @p deviceRect as needing a repaint on the next frame.
   *
   * The rectangle is in device pixels. A platform without partial-damage support still repaints the
   * whole window, so this is a hint rather than a contract about pixels outside the rect.
   */
  void invalidate(const Rect& deviceRect);

  /** The union of invalidation rectangles accumulated for the next frame. */
  [[nodiscard]] Rect damage() const noexcept;

  /** Clears the accumulated damage without drawing. */
  void clearDamage() noexcept;

  /** Runs `pump` + `renderFrame` until the window closes or the headless frame limit is reached. */
  int run();

  /**
   * One non-blocking run-loop iteration: pump events, render one frame when the policy asks for it.
   *
   * `Application` drives several windows with this. @return false when the window stopped.
   */
  bool tick(bool blockOnIdle = true);

  /** @return true while the window has not been closed or quit. */
  [[nodiscard]] bool running() const noexcept;

  /** Re-renders the last frame into a bitmap. Works for headless windows and native ones. */
  [[nodiscard]] bool snapshot(Bitmap* out) override;

  /**
   * Requests a client size in **device pixels** and lays the tree out again.
   *
   * `width()`/`height()` afterwards are the size the platform actually granted: a window manager
   * can clamp it, and DPI scaling can make an exact request impossible. Logical layout units are
   * always `width() / uiScale()`; callers must not assume the requested value was preserved.
   */
  bool resize(int width, int height);

  /**
   * The platform extension for the current backend, or null when it exposes no optional capabilities.
   *
   * Use `extension<T>()` with a `coral::ui::platform` capability interface to test and use a specific
   * platform feature without adding more methods to Window.
   */
  [[nodiscard]] platform::WindowExtension* platformExtension() noexcept;
  [[nodiscard]] const platform::WindowExtension* platformExtension() const noexcept;

  /** Returns this backend's implementation of @p T, or null when the capability is unavailable. */
  /** True when this backend implements capability @p T. */
  template<class T>
  [[nodiscard]] bool supports() const noexcept {
    return extension<T>() != nullptr;
  }

  template<class T>
  [[nodiscard]] T* extension() noexcept {
    return dynamic_cast<T*>(platformExtension());
  }

  template<class T>
  [[nodiscard]] const T* extension() const noexcept {
    return dynamic_cast<const T*>(platformExtension());
  }

  /** The native window handle (HWND/X11 Window/wl_surface), or null for headless. */
  [[nodiscard]] void* nativeHandle() const noexcept;
  /** The platform window object (NSWindow on macOS), or `nativeHandle()` elsewhere. */
  [[nodiscard]] void* nativeWindowHandle() const noexcept;
  /** The AppKit restoration identifier configured at creation, or empty. */
  [[nodiscard]] std::string restorationIdentifier() const;

  /**
   * The value to pass to `FileDialogOptions::parentWindow`.
   *
   * X11 returns `x11:<window-id>`; Wayland exports the toplevel through xdg-foreign and returns
   * `wayland:<handle>`. Empty when the platform has no handle or the protocol is unavailable.
   */
  [[nodiscard]] std::string portalParentHandle() const;

  /** The display scale (1.0 at 96 DPI). Headless windows always report 1.0 unless overridden. */
  [[nodiscard]] float dpiScale() const noexcept;

  /** Logical-to-physical scale used for layout and drawing. */
  [[nodiscard]] float uiScale() const noexcept;

  /** The effective devicePixelRatio; the same value as `uiScale()`. */
  [[nodiscard]] float devicePixelRatio() const noexcept;

  /** The native backend that was actually selected (Auto for headless windows). */
  [[nodiscard]] NativePlatform nativePlatform() const noexcept;

  /**
   * The opaque renderer device this window draws through, or null when the backend is not up.
   *
   * Content producers that need the RHI device use `ui/WindowBackend.h`; ordinary UI code needs
   * only this handle to share a device between windows.
   */
  [[nodiscard]] std::shared_ptr<RendererDevice> rendererDevice() const;

  /**
   * Transfers ownership of a device this window created to the caller.
   *
   * The window keeps rendering through it but no longer deletes it. `Application` uses this to own
   * one device for all windows; a window created with `Options::sharedDevice` returns null.
   */
  [[nodiscard]] std::shared_ptr<RendererDevice> releaseRendererDevice();

  /**
   * The platform differences this window's frames can rely on.
   *
   * Captured once after the device comes up and refreshed by `recoverDevice`, so it is stable for a
   * frame and safe to read from the UI thread. Layers read it through `RenderContext::capabilities`.
   */
  [[nodiscard]] const RendererCapabilities& rendererCapabilities() const noexcept;

  /**
   * Recreates the window/offscreen surface after a device or swapchain loss.
   *
   * The run loop calls this once when a frame fails; an application that owns its own loop can call it
   * explicitly. @return false when no new surface could be created.
   */
  bool recoverDevice();
  /** Re-probes capabilities after the sharing Application recovered the host device. */
  bool recoverFromSharedHost();

  /** The platform diagnostics, empty when nothing went wrong. */
  [[nodiscard]] std::string diagnostics() const;

  /**
   * @return true when frames reach a native window.
   *
   * False for headless targets and for a render-thread host that fell back to an offscreen surface
   * because the platform did not expose a window handle. Frames and `snapshot()` still work in that
   * case, so tests must use this instead of assuming presentation.
   */
  [[nodiscard]] bool isRenderTargetOnScreen() const;

  /** The clock's measured refresh, valid once the display source has warmed up. */
  [[nodiscard]] double refreshHertz() const noexcept;

  /** Wall-clock time of the last completed frame, in milliseconds. */
  [[nodiscard]] double lastFrameMilliseconds() const noexcept;

  /** Number of completed frames since creation. */
  [[nodiscard]] int frameCount() const noexcept;

  /** Number of successful device/surface recreations. */
  [[nodiscard]] int recoveryCount() const noexcept;

  /** Sets the keyboard/IME focus to @p layer (or clears it with nullptr). */
  void focusLayer(Layer* layer);

  /**
   * The window's command table.
   *
   * A key event first goes to the focused layer (so a text field owns its editing shortcuts) and
   * then to this table. Bind shortcuts with `CommandRegistry::bind`.
   */
  [[nodiscard]] CommandRegistry& commands();

  /**
   * Queues @p task to run on the UI thread at the start of the next pump.
   *
   * Thread-safe. Model/background producers use this (directly or through a `UiExecutor`) to apply
   * changes to the layer tree without touching it from their own thread.
   */
  void post(std::function<void()> task);

  /** Replaces the theme used by the clear colour and the helpers that read it. */
  /**
   * Shows @p layer above the page and returns an id for `dismissOverlay`.
   *
   * This is the single entry point for transient surfaces: stacking, light dismiss, the modal scrim,
   * Escape and the focus trap are owned here rather than re-implemented by every popup. The window
   * keeps the layer alive; dismissing detaches it and restores the focus it interrupted.
   */
  uint64_t pushOverlay(std::shared_ptr<Layer> layer, OverlayOptions options = {});

  /**
   * Starts an internal drag carrying @p payload; the window routes moves and the drop until the
   * pointer is released, Escape is pressed or `cancelDrag` is called.
   *
   * @p preview is an optional layer that follows the pointer (a drag image). It is hosted by the
   * overlay, so the page cannot interact with it. `beginDrag` fails when a drag is already running
   * or the payload is empty.
   */
  bool beginDrag(DragPayload payload, std::shared_ptr<Layer> preview = {});

  /**
   * Hands the payload to the platform for an external drag (Win32 OLE today).
   *
   * Call from a mouse-down gesture: on Win32 this runs the blocking `DoDragDrop` loop and
   * returns the effect the drop target chose. A headless window has no platform drag, so it
   * returns `DragEffect::None`. Other platforms are not wired yet and also return None.
   */
  DragEffect beginPlatformDrag(const DragPayload& payload, DragEffect allowed);
  /**
   * Routes a cross-window drag hover into this window.
   *
   * The manager calls this when the pointer is over this window's screen rectangle; the window walks
   * the layer tree from the hit layer upwards and returns the effect the acceptor chose. A window
   * that is not receiving hovers keeps no state, so `dragLeave()` is cheap to call defensively.
   */
  DragEffect dragHover(const DragPayload& payload, Point position);
  void dragLeave();
  /** Delivers a drop; returns whether some layer accepted it. */
  bool dragDrop(const DragPayload& payload, Point position);
  void cancelDrag();
  [[nodiscard]] bool isDragging() const noexcept;
  /** The payload of the drag in progress, or null. Valid until the drag ends. */
  [[nodiscard]] const DragPayload* dragPayload() const noexcept;
  /** Dismisses one overlay by id; @return false when it is no longer open. */
  bool dismissOverlay(uint64_t id);
  /** Dismisses the topmost overlay. */
  bool dismissTopOverlay();
  /** Dismisses every overlay. */
  void dismissAllOverlays();
  [[nodiscard]] bool hasOverlay() const noexcept;

  /**
   * The window-level undo history.
   *
   * The window also binds `edit.undo` (Ctrl+Z) and `edit.redo` (Ctrl+Shift+Z, Ctrl+Y) to it, so a
   * menu can bind those names and get correct enabled state without any extra wiring. A focused
   * editor that handles the shortcut itself wins over the window command.
   */
  [[nodiscard]] UndoStack& undoStack();
  [[nodiscard]] const UndoStack& undoStack() const;

  /** The two built-in skins; a theme mode switches every control through `Window::setTheme`. */
  enum class ThemeMode : uint8_t {
    Light,
    Dark,
    /** Follow the operating system's light/dark preference. */
    System,
  };

  void setTheme(Theme theme);
  /** Applies the built-in light or dark theme and remembers the mode. */
  void setThemeMode(ThemeMode mode);
  [[nodiscard]] ThemeMode themeMode() const noexcept;
  /** Re-reads the OS preference when the mode is `System` (call it from a settings/system event). */
  void refreshThemeMode();

  /**
   * Applies what the platform reports about the system's appearance.
   *
   * High contrast replaces the app theme with a flat palette built from the system colours (see
   * `highContrastTheme`), and turning it off restores the theme the app had installed. The reduce-motion
   * flag is applied process-wide, so animations started afterwards snap instead of animating. The
   * window calls this when it is created and again whenever the platform reports `WM_SETTINGCHANGE`.
   */
  void applySystemAppearance(const SystemAppearance& appearance);
  /** True while the high-contrast palette is the theme in use. */
  [[nodiscard]] bool highContrast() const noexcept;
  /** The last appearance the platform reported (invalid when it reports nothing). */
  [[nodiscard]] SystemAppearance systemAppearance() const;
  /**
   * Installs a style sheet on the whole window.
   *
   * Swapping the sheet re-resolves every style-named layer, which is the hot-reload path for a theme
   * editor; `nullptr` clears it and falls back to each control's theme colours.
   */
  void setStyleSheet(std::shared_ptr<const StyleSheet> sheet);
  [[nodiscard]] std::shared_ptr<const StyleSheet> styleSheet() const noexcept;
  /** Sets the GPU clear colour used for the whole window background. */
  void setClearColor(Color color);
  [[nodiscard]] Color clearColor() const noexcept;
  /**
   * Development switch for the R3 frame plan; defaults to on unless `CORAL_UI_FRAME_PLAN=0`.
   *
   * Only affects frames that are full repaints on a platform that can take boundary lists.
   */
  static void setFramePlanEnabled(bool enabled) noexcept;
  /**
   * Forces the frame plan on or off for a scope and restores the previous setting.
   *
   * The switch is process-wide, so a test that turns it on would otherwise leave every later test running
   * a different frame path -- which is how a test ordering turns into a timing measurement nobody can
   * compare.
   */
  class FramePlanScope {
  public:
    explicit FramePlanScope(bool enabled) noexcept;
    ~FramePlanScope();
    FramePlanScope(const FramePlanScope&) = delete;
    FramePlanScope& operator=(const FramePlanScope&) = delete;

  private:
    int mPrevious = -1;
  };

  /** The raw override: -1 follows the environment, 0 forces off, 1 forces on. Used by `FramePlanScope`. */
  static int framePlanOverride() noexcept;
  static void setFramePlanOverride(int value) noexcept;
  [[nodiscard]] static bool framePlanEnabled() noexcept;

  [[nodiscard]] const Theme& theme() const noexcept;

private:
  explicit Window(std::unique_ptr<WindowImpl> impl);

  /**
   * Applies a theme that has already been resolved.
   *
   * `setTheme` resolves what the caller asked for against the high-contrast state; this is the part
   * that hands the result to the tree and asks for a frame, so both paths share it.
   */
  void applyResolvedTheme(std::shared_ptr<const Theme> theme);

  friend class win32::Win32WindowExtension;
  friend class cocoa::CocoaWindowExtension;
  friend class linux_platform::LinuxWindowExtension;

  /** Compatibility implementation used by platform::WindowCapture. */
  bool captureWindow(graphics::Bitmap* out);

  // Platform-specific operations live behind WindowExtension interfaces. These private methods are
  // the compatibility implementation used by the platform extension classes.
  void setBackdrop(Backdrop backdrop);
  void setTaskbarProgress(TaskbarProgressState state, float value = 0.0f);
  void clearTaskbarProgress();
  void setTaskbarOverlayIcon(std::string_view path, std::string_view description = {});
  void clearTaskbarOverlayIcon();
  void setTaskbarThumbnailButtons(std::vector<TaskbarThumbnailButton> buttons,
    std::function<void(uint32_t)> handler = {});
  void clearTaskbarThumbnailButtons();
  void setPowerEventHandler(PowerEventHandler handler);
  void showNativeContextMenu(std::vector<NativeMenuItem> items, Point position,
    std::function<void(std::string_view)> handler);
  void setNativeMenuBar(std::vector<NativeMenuItem> items,
    std::function<void(std::string_view)> handler = {});
  void clearNativeMenuBar();
  void announceAccessibility(std::string_view message);
  [[nodiscard]] bool textServicesActive() const noexcept;
  bool setCaptureExclusion(bool enabled);
  [[nodiscard]] bool captureExclusion() const noexcept;

  std::unique_ptr<WindowImpl> mImpl;
};

} // namespace coral::ui

#endif // CORAL_UI_WINDOW_H
