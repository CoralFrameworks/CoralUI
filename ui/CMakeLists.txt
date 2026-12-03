cmake_minimum_required(VERSION 3.19)
# One library for the whole framework: the window, the layer tree, the controls, the DSL and the UI-side
# MVVM adapters are compiled into coral-ui (or libcoral-ui.so when CORAL_BUILD_LIBRARY_SHARED is on).
# ui stays an in-tree alias for the tests, tools and examples written against the old target name.
set(TARGET coral-ui)
set(PUBLIC_HDR_DIR include)

set(PUBLIC_HDRS
    include/coral/ui/Accessibility.h
    include/coral/ui/AccessibilityAtSpi.h
    include/coral/ui/Animation.h
    include/coral/ui/Curve.h
    include/coral/ui/DateFormat.h
    include/coral/ui/DSL.h
    include/coral/ui/DSLExperimental.h
    include/coral/ui/DSLStyle.h
    include/coral/ui/DSLCore.h
    include/coral/ui/DSLOverlay.h
    include/coral/ui/DateField.h
    include/coral/ui/DateTimeField.h
    include/coral/ui/DateRangeField.h
    include/coral/ui/DatePickerPanel.h
    include/coral/ui/NativeViewLayer.h


    include/coral/ui/Binding.h
    include/coral/ui/Button.h
    include/coral/ui/Divider.h
    include/coral/ui/Canvas.h
    include/coral/ui/CanvasBackend.h
    include/coral/ui/CheckBox.h
    include/coral/ui/CheckBoxGroup.h
    include/coral/ui/Clipboard.h
    include/coral/ui/ClipboardMime.h
    include/coral/ui/Command.h
    include/coral/ui/CrashReporter.h
    include/coral/ui/ElementRegistry.h
    include/coral/ui/ElementSpec.h
    include/coral/ui/Component.h
    include/coral/ui/Element.h
    include/coral/ui/ElementContentLayer.h
    include/coral/ui/ElementHost.h
    include/coral/ui/FrameStatsOverlay.h
    include/coral/ui/Reconciler.h
    include/coral/ui/PlatformClock.h
    include/coral/ui/RecyclingListView.h
    include/coral/ui/ContentFrame.h
    include/coral/ui/ContentFrameBackend.h
    include/coral/ui/ContentHost.h
    include/coral/ui/ContentView.h
    include/coral/ui/Application.h
    include/coral/ui/ApplicationLifecycle.h
    include/coral/ui/CandidateListView.h
    include/coral/ui/ColorButton.h
    include/coral/ui/ColorDialog.h
    include/coral/ui/ColorInput.h
    include/coral/ui/ColorPicker.h
    include/coral/ui/ColorLayer.h
    include/coral/ui/Dialog.h
    include/coral/ui/DockView.h
    include/coral/ui/DragDrop.h
    include/coral/ui/Event.h
    include/coral/ui/FileDialog.h
    include/coral/ui/Flex.h
    include/coral/ui/FormField.h
    include/coral/ui/Geometry.h
    include/coral/ui/Grid.h
    include/coral/ui/HotReload.h
    include/coral/ui/host/FramePacket.h
    include/coral/ui/host/PreviewScheduler.h
    include/coral/ui/host/RenderHost.h
    include/coral/ui/mvvm/Binding.h
    include/coral/ui/mvvm/DataContext.h
    include/coral/ui/mvvm/Dispatcher.h
    include/coral/ui/host/ThreadAffinity.h
    include/coral/ui/host/ThreadedRenderHost.h
    include/coral/ui/IconButton.h
    include/coral/ui/IconTheme.h
    include/coral/ui/FramePlan.h
    include/coral/ui/Layer.h
    include/coral/ui/NativeAlert.h
    include/coral/ui/LineBreakPolicy.h
    include/coral/ui/Icon.h
    include/coral/ui/Kbd.h
    include/coral/ui/Link.h
    include/coral/ui/ListView.h
    include/coral/ui/Menu.h
    include/coral/ui/Meter.h
    include/coral/ui/MultiSelect.h
    include/coral/ui/MenuBar.h
    include/coral/ui/NumberField.h
    include/coral/ui/Overlay.h
include/coral/ui/OverlayHost.h
    include/coral/ui/Pagination.h
    include/coral/ui/PasswordField.h
    include/coral/ui/Popup.h
    include/coral/ui/ProcessStats.h
    include/coral/ui/Ref.h
    include/coral/ui/Positioner.h
    include/coral/ui/ProgressBar.h
    include/coral/ui/PropertyRow.h
    include/coral/ui/ProgressRing.h
    include/coral/ui/RadioGroup.h
    include/coral/ui/RangeSlider.h
    include/coral/ui/Rating.h
    include/coral/ui/RadioButton.h
    include/coral/ui/RenderContext.h
    include/coral/ui/RasterRenderer.h
    include/coral/ui/Renderer.h
    include/coral/ui/RendererCapabilities.h
    include/coral/ui/RendererDevice.h
    include/coral/ui/Types.h
    include/coral/ui/WindowBackend.h
    include/coral/ui/RichText.h
    include/coral/ui/RichTextLayer.h
include/coral/ui/StyledText.h
    include/coral/ui/ScrollView.h
    include/coral/ui/SearchField.h
    include/coral/ui/SegmentedControl.h
    include/coral/ui/SectionHeader.h
    include/coral/ui/Select.h
    include/coral/ui/Calendar.h
    include/coral/ui/ComboBox.h
    include/coral/ui/Breadcrumb.h
    include/coral/ui/Badge.h
    include/coral/ui/Banner.h
    include/coral/ui/Avatar.h
    include/coral/ui/AvatarGroup.h
    include/coral/ui/Skeleton.h
    include/coral/ui/Chip.h
    include/coral/ui/Card.h
    include/coral/ui/TimeField.h
    include/coral/ui/TimeRangeField.h
    include/coral/ui/SplitButton.h
    include/coral/ui/TimePicker.h
    include/coral/ui/Toolbar.h
    include/coral/ui/Stat.h
    include/coral/ui/StepIndicator.h
    include/coral/ui/StatusBar.h
    include/coral/ui/StatusIndicator.h
    include/coral/ui/DragSource.h
    include/coral/ui/DropZone.h
    include/coral/ui/EmptyState.h
    include/coral/ui/Expander.h
    include/coral/ui/Stepper.h
    include/coral/ui/Slider.h
    include/coral/ui/SplitView.h
    include/coral/ui/State.h
    include/coral/ui/Style.h
    include/coral/ui/TabBar.h
    include/coral/ui/TagInput.h
    include/coral/ui/TagList.h
    include/coral/ui/TextInput.h
    include/coral/ui/TitleBar.h
    include/coral/ui/TextLayer.h
    include/coral/ui/TextBidi.h
    include/coral/ui/TextLayout.h
    include/coral/ui/TextRendererStats.h
    include/coral/ui/SystemFonts.h
    include/coral/ui/SystemImage.h
    include/coral/ui/SingleInstance.h
    include/coral/ui/TrayIcon.h
    include/coral/ui/SpellCheck.h
    include/coral/ui/SecurityScopedBookmark.h
    include/coral/ui/InputSource.h
    include/coral/ui/SystemSettings.h
    include/coral/ui/FontPanel.h
    include/coral/ui/ScreenCapture.h
    include/coral/ui/Notification.h
    include/coral/ui/ColorPanel.h
    include/coral/ui/WindowRestoration.h
    include/coral/ui/Motion.h
    include/coral/ui/NumberFormat.h
    include/coral/ui/Spinner.h
    include/coral/ui/Table.h
    include/coral/ui/TableView.h
    include/coral/ui/SystemAppearance.h
    include/coral/ui/Theme.h
    include/coral/ui/ThemeFile.h
    include/coral/ui/ThemeHotReload.h
    include/coral/ui/Translation.h
    include/coral/ui/Undo.h
    include/coral/ui/Timeline.h
    include/coral/ui/Toast.h
    include/coral/ui/ToastStack.h
    include/coral/ui/Toggle.h
    include/coral/ui/ToggleButton.h
    include/coral/ui/ToggleGroup.h
    include/coral/ui/UI.h
    include/coral/ui/Tooltip.h
    include/coral/ui/TreeView.h
    include/coral/ui/UiExecutor.h
    include/coral/ui/Window.h
    include/coral/ui/WindowChrome.h
    include/coral/ui/platform/WindowExtension.h
    include/coral/ui/platform/Taskbar.h
    include/coral/ui/platform/Backdrop.h
    include/coral/ui/platform/PowerEvents.h
    include/coral/ui/platform/AccessibilityAnnouncement.h
    include/coral/ui/platform/NativeMenuBar.h
    include/coral/ui/platform/NativeContextMenu.h
    include/coral/ui/platform/CaptureExclusion.h
    include/coral/ui/platform/WindowCapture.h
    include/coral/ui/platform/TextServices.h
    include/coral/ui/platform/win32/Win32WindowExtension.h
    include/coral/ui/platform/cocoa/CocoaWindowExtension.h
    include/coral/ui/platform/linux/LinuxWindowExtension.h
    include/coral/ui/platform/win32/Win32DragOut.h
    include/coral/ui/platform/win32/JumpList.h
    include/coral/ui/platform/win32/ShellIntegration.h
    include/coral/ui/WindowManager.h
)

set(SRCS
    src/Accessibility.cpp
    src/AccessibilityAtSpi.cpp
    src/Animation.cpp
    src/Curve.cpp
    src/DateFormat.cpp
    src/DSL.cpp
    src/DSLStyle.cpp
    src/DSLOverlay.cpp
    src/DateField.cpp
    src/DateTimeField.cpp
    src/DateRangeField.cpp
    src/Application.cpp
    src/ApplicationLifecycle.cpp
    src/Binding.cpp
    src/Button.cpp
    src/Divider.cpp
    src/CandidateListView.cpp
    src/CheckBox.cpp
    src/CheckBoxGroup.cpp
    src/Clipboard.cpp
    src/ClipboardImage.cpp
    src/ClipboardMime.cpp
    src/Command.cpp
    src/CrashReporter.cpp
    src/ElementContentLayer.cpp
    src/ElementRegistry.cpp
    src/ElementSpec.cpp
    src/Component.cpp
    src/Canvas.cpp
    src/ContentFrame.cpp
    src/ContentHost.cpp
    src/ContentView.cpp
    src/ColorButton.cpp
    src/ColorInput.cpp
    src/ColorPicker.cpp
    src/ColorLayer.cpp
    src/Dialog.cpp
    src/DockView.cpp
    src/DragDrop.cpp
    src/DragSource.cpp
    src/FileDialog.cpp
    src/Flex.cpp
    src/FormField.cpp
    src/FrameStatsOverlay.cpp
    src/Grid.cpp
    src/HotReload.cpp
    src/IconButton.cpp
    src/IconTheme.cpp
    src/FramePlan.cpp
    src/Layer.cpp
    src/LineBreakPolicy.cpp
    src/DictionaryBackends.cpp
    src/Icon.cpp
    src/Kbd.cpp
    src/Link.cpp
    src/ListView.cpp
    src/Menu.cpp
    src/Meter.cpp
    src/MultiSelect.cpp
    src/MenuBar.cpp
    src/NativeViewLayer.cpp
    src/NumberField.cpp
    src/Overlay.cpp
    src/OverlayHost.cpp
    src/Pagination.cpp
    src/PasswordField.cpp
    src/Popup.cpp
    src/ProcessStats.cpp
    src/Positioner.cpp
    src/ProgressBar.cpp
    src/PropertyRow.cpp
    src/ProgressRing.cpp
    src/RadioGroup.cpp
    src/RangeSlider.cpp
    src/Rating.cpp
    src/RadioButton.cpp
    src/Reconciler.cpp
    src/PlatformClock.cpp
    src/RecyclingListView.cpp
    src/RenderContext.cpp
    src/RasterRenderer.cpp
    src/RendererCapabilities.cpp
    src/RendererDevice.cpp
    src/RichText.cpp
    src/RichTextLayoutCache.cpp
    src/RichTextLayer.cpp
    src/StyledText.cpp
    src/ScrollView.cpp
    src/SearchField.cpp
    src/SegmentedControl.cpp
    src/SectionHeader.cpp
    src/Select.cpp
    src/Calendar.cpp
    src/ComboBox.cpp
    src/Breadcrumb.cpp
    src/Badge.cpp
    src/Banner.cpp
    src/Avatar.cpp
    src/AvatarGroup.cpp
    src/Skeleton.cpp
    src/Chip.cpp
    src/Card.cpp
    src/TimeField.cpp
    src/TimeRangeField.cpp
    src/SplitButton.cpp
    src/TimePicker.cpp
    src/Toolbar.cpp
    src/Stat.cpp
    src/StepIndicator.cpp
    src/StatusBar.cpp
    src/StatusIndicator.cpp
    src/DropZone.cpp
    src/EmptyState.cpp
    src/Expander.cpp
    src/Stepper.cpp
    src/Slider.cpp
    src/SplitView.cpp
    src/Style.cpp
    src/SystemAppearance.cpp
    src/TabBar.cpp
    src/Motion.cpp
    src/NumberFormat.cpp
    src/Spinner.cpp
    src/Table.cpp
    src/TableView.cpp
    src/TagInput.cpp
    src/TagList.cpp
    src/TextInput.cpp
    src/TitleBar.cpp
    src/ThemeFile.cpp
    src/ThemeHotReload.cpp
    src/Translation.cpp
    src/TextLayer.cpp
    src/TextBidi.cpp
    src/TextLayout.cpp
    src/TextLayoutCache.cpp
    src/TextRendererStats.cpp
    src/ShapedAdvances.cpp
    src/TextShapeCache.cpp
    src/SystemFonts.cpp
    src/unicode/BidiProperties.generated.cpp
    src/unicode/BidiResolver.cpp
    src/unicode/GraphemeBreak.cpp
    src/unicode/GraphemeBreakProperties.generated.cpp
    src/unicode/Hyphenation.cpp
    src/unicode/HyphenationPatterns.generated.cpp
    src/unicode/LineBreakIterator.cpp
    src/unicode/LineBreakProperties.generated.cpp
    src/unicode/WordBreak.cpp
    src/unicode/WordBreakProperties.generated.cpp
    src/unicode/WordTrie.cpp
    src/unicode/WordTries.generated.cpp
    src/Timeline.cpp
    src/Toast.cpp
    src/ToastStack.cpp
    src/Toggle.cpp
    src/ToggleButton.cpp
    src/ToggleGroup.cpp
    src/Tooltip.cpp
    src/Undo.cpp
    src/TreeView.cpp
    src/Window.cpp
    src/WindowChrome.cpp
    src/WindowManager.cpp
    src/WindowRestoration.cpp
    src/host/ThreadedRenderHost.cpp
    src/platform/WindowPlatform.cpp
    src/platform/WindowHeadless.cpp
    src/platform/WindowRaster.cpp
)

set(CLIPBOARD_PLATFORM_SOURCE src/platform/ClipboardPlatformFallback.cpp)
set(FILEDIALOG_PLATFORM_SOURCE src/platform/FileDialogPlatformFallback.cpp)

include_directories(${PUBLIC_HDR_DIR})
include_directories(src)

add_library(${TARGET} ${CORAL_UI_LIBRARY_TYPE} ${PUBLIC_HDRS} ${SRCS})
add_library(ui ALIAS ${TARGET})
set(_coral_public_include "${PUBLIC_HDR_DIR}")
if (NOT IS_ABSOLUTE "${_coral_public_include}")
  set(_coral_public_include "${CMAKE_CURRENT_SOURCE_DIR}/${_coral_public_include}")
endif ()
target_include_directories(${TARGET} PUBLIC $<BUILD_INTERFACE:${_coral_public_include}> $<INSTALL_INTERFACE:include>)
set_target_properties(${TARGET} PROPERTIES FOLDER Libs)

target_link_libraries(${TARGET} PUBLIC coral-graphics observer coral-core)
target_link_libraries(${TARGET} PRIVATE $<BUILD_INTERFACE:minilog>)

if (WIN32)
  # psapi/dbghelp: process counters and the minidump writer behind `ui/CrashReporter.h`.
  # comctl32: TaskDialogIndirect behind `ui/NativeAlert.h`.
  target_link_libraries(${TARGET} PRIVATE user32 imm32 ole32 shell32 comdlg32 advapi32 psapi dbghelp
      uiautomationcore comctl32 dwmapi winspool windowsapp wtsapi32 shlwapi d3d11)
  target_sources(${TARGET} PRIVATE src/platform/win32/WindowWin32.cpp
      src/platform/win32/WgcCapture.cpp
      src/platform/win32/Win32DragOut.cpp)
  target_sources(${TARGET} PRIVATE src/platform/win32/DropTargetWin32.cpp
      src/platform/win32/UiaProvider.cpp
      src/platform/win32/NativeAlertWin32.cpp
      src/platform/win32/JumpListWin32.cpp
      src/platform/win32/TsfTextStore.cpp
      src/platform/win32/TsfInput.cpp
      src/platform/win32/SingleInstanceWin32.cpp
      src/platform/win32/TrayIconWin32.cpp
      src/platform/win32/Win32FontFile.cpp
      src/platform/win32/SystemFontsWin32.cpp
      src/platform/win32/SystemImageWin32.cpp
      src/platform/win32/SystemSettingsWin32.cpp
      src/platform/win32/InputSourceWin32.cpp
      src/platform/win32/SpellCheckWin32.cpp
      src/platform/win32/NotificationWin32.cpp
      src/platform/win32/ColorDialogWin32.cpp
      src/platform/win32/ProcessStatsWin32.cpp
      src/platform/win32/SystemLocaleWin32.cpp
      src/platform/win32/CrashReporterWin32.cpp
      src/platform/win32/ShellIntegrationWin32.cpp
      src/platform/win32/ScreenCaptureWin32.cpp
      src/platform/win32/ColorPanelWin32.cpp
      src/platform/win32/FontPanelWin32.cpp)
  set(CLIPBOARD_PLATFORM_SOURCE src/platform/win32/ClipboardWin32.cpp)
  set(FILEDIALOG_PLATFORM_SOURCE src/platform/win32/FileDialogWin32.cpp)
endif ()

# Process-wide platform state: only the Linux backends own one (the shared display connection), so
# they provide the real shutdown. Everywhere else -- Windows, macOS/iOS and the platforms without a
# backend -- Application's destructor still calls detail::shutdownPlatform(), so the no-op fallback
# must be part of the target on those platforms too. Keeping this separate from the Linux source
# list below matters: the fallback used to be in the `else` of a block that macOS reached through
# `elseif`, which left the symbol undefined and broke the macOS link.
if (UNIX AND NOT APPLE)
  target_sources(${TARGET} PRIVATE src/platform/linux/PlatformLifecycleLinux.cpp)
else ()
  target_sources(${TARGET} PRIVATE src/platform/PlatformLifecycleFallback.cpp)
endif ()

if (UNIX AND NOT APPLE)
  # D-Bus backs the session services (single instance, notifications and the Wayland tray), the
  # logind power events and the AT-SPI accessibility tree. Discover it before choosing those sources:
  # a minimal image without libdbus still builds a working X11/headless window and uses the portable
  # no-op fallbacks.
  find_package(PkgConfig QUIET)
  set(CORAL_DBUS_AVAILABLE FALSE)
  if (PkgConfig_FOUND)
    pkg_check_modules(CORAL_DBUS QUIET IMPORTED_TARGET dbus-1)
    if (CORAL_DBUS_FOUND AND TARGET PkgConfig::CORAL_DBUS)
      set(CORAL_DBUS_AVAILABLE TRUE)
    endif ()
  endif ()
  target_sources(${TARGET} PRIVATE src/platform/linux/LinuxWindowExtension.cpp)
  if (CORAL_DBUS_AVAILABLE)
    target_sources(${TARGET} PRIVATE
        src/platform/linux/SingleInstanceLinux.cpp
        src/platform/linux/NotificationLinux.cpp
        src/platform/linux/TrayIconLinux.cpp
        src/platform/linux/x11/TrayIconX11.cpp
        src/platform/linux/wayland/TrayIconWayland.cpp)
    target_link_libraries(${TARGET} PRIVATE $<BUILD_INTERFACE:PkgConfig::CORAL_DBUS>)
    target_compile_definitions(${TARGET} PRIVATE CORAL_UI_HAS_DBUS=1)
  else ()
    target_sources(${TARGET} PRIVATE
        src/SingleInstanceFallback.cpp
        src/platform/NotificationFallback.cpp
        src/TrayIconFallback.cpp)
  endif ()
  # Portable desktop services that have a Linux implementation instead of the generic fallback.
  target_sources(${TARGET} PRIVATE
      src/platform/linux/RecentDocumentsLinux.cpp
      src/platform/linux/SystemSettingsLinux.cpp
      src/platform/linux/SystemFontsLinux.cpp
      src/platform/linux/SystemFontsPathsLinux.cpp
      src/platform/linux/SpellCheckLinux.cpp
      src/platform/linux/ColorDialogLinux.cpp
      src/platform/linux/ScreenCaptureLinux.cpp
      src/platform/linux/InputSourceLinux.cpp
      src/platform/linux/wayland/WindowCaptureWayland.cpp)
  if (CORAL_DBUS_AVAILABLE)
    target_sources(${TARGET} PRIVATE src/platform/linux/wayland/WaylandScreenCast.cpp)
  else ()
    target_sources(${TARGET} PRIVATE src/platform/linux/wayland/WaylandScreenCastStub.cpp)
  endif ()
elseif (NOT WIN32 AND NOT APPLE)
  target_sources(${TARGET} PRIVATE src/SingleInstanceFallback.cpp)
endif ()
if (WIN32)
  target_sources(${TARGET} PRIVATE src/platform/win32/ProcessStatsWin32.cpp)
elseif (UNIX AND NOT APPLE)
  target_sources(${TARGET} PRIVATE src/platform/linux/ProcessStatsLinux.cpp)
elseif (NOT APPLE)
  target_sources(${TARGET} PRIVATE src/platform/ProcessStatsFallback.cpp)
endif ()
if (NOT WIN32 AND NOT (UNIX AND NOT APPLE) AND NOT APPLE)
  target_sources(${TARGET} PRIVATE src/TrayIconFallback.cpp)
endif ()
if (NOT WIN32)
  target_sources(${TARGET} PRIVATE src/platform/CrashReporterPosix.cpp)
endif ()
if (NOT WIN32 AND NOT APPLE)
  target_sources(${TARGET} PRIVATE src/platform/SystemLocaleFallback.cpp)
  if (NOT UNIX)
    target_sources(${TARGET} PRIVATE src/ColorDialogFallback.cpp)
  endif ()
endif ()
if (WIN32)
  target_sources(${TARGET} PRIVATE src/platform/RecentDocumentsWin32.cpp)
elseif (UNIX AND NOT APPLE)
  # RecentDocumentsLinux.cpp is part of the Linux source list above.
elseif (NOT APPLE OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
  target_sources(${TARGET} PRIVATE src/platform/RecentDocumentsFallback.cpp)
endif ()
# iOS has no Cocoa desktop services and is not covered by the Linux/Unix blocks above.
if (CMAKE_SYSTEM_NAME STREQUAL "iOS")
  target_sources(${TARGET} PRIVATE
      src/platform/ProcessStatsFallback.cpp
      src/platform/SystemLocaleFallback.cpp
      src/ColorDialogFallback.cpp
      src/TrayIconFallback.cpp
      src/SingleInstanceFallback.cpp)
endif ()

if (NOT APPLE OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
  if (NOT WIN32)
    target_sources(${TARGET} PRIVATE src/platform/SystemImageFallback.cpp)
  endif ()
  if (NOT WIN32)
    # Windows has a real TaskDialog backend; the other non-Apple platforms fall back to -1.
    target_sources(${TARGET} PRIVATE src/platform/NativeAlertFallback.cpp)
  endif ()
  if (NOT WIN32)
    if (NOT (UNIX AND NOT APPLE))
      target_sources(${TARGET} PRIVATE src/platform/SpellCheckFallback.cpp)
    endif ()
  endif ()
  target_sources(${TARGET} PRIVATE src/platform/SecurityScopedBookmarkFallback.cpp)
  if (NOT WIN32)
    if (NOT (UNIX AND NOT APPLE))
      target_sources(${TARGET} PRIVATE src/platform/InputSourceFallback.cpp)
      target_sources(${TARGET} PRIVATE src/platform/SystemSettingsFallback.cpp)
    endif ()
  endif ()
  if (NOT WIN32)
    if (NOT (UNIX AND NOT APPLE))
      target_sources(${TARGET} PRIVATE src/platform/SystemFontsFallback.cpp)
    endif ()
    target_sources(${TARGET} PRIVATE src/platform/FontPanelFallback.cpp)
    target_sources(${TARGET} PRIVATE src/platform/ColorPanelFallback.cpp)
  endif ()
  if (NOT WIN32)
    if (NOT (UNIX AND NOT APPLE))
      target_sources(${TARGET} PRIVATE src/platform/ScreenCaptureFallback.cpp)
    endif ()
    if (NOT UNIX OR APPLE)
      target_sources(${TARGET} PRIVATE src/platform/NotificationFallback.cpp)
    endif()
  endif ()
  target_sources(${TARGET} PRIVATE src/platform/DatePickerPanelFallback.cpp)
endif ()

if (APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
  # The Cocoa window: one NSWindow whose content view is backed by a CAMetalLayer, handed to
  # graphics::gpu::WindowSurface. AppKit's event queue is drained from the framework's own run loop,
  # so the backend never calls `[NSApp run]`.
  find_library(COCOA_FRAMEWORK Cocoa REQUIRED)
  find_library(METAL_FRAMEWORK Metal REQUIRED)
  find_library(QUARTZCORE_FRAMEWORK QuartzCore REQUIRED)
  find_library(UNIFORMTYPEIDENTIFIERS_FRAMEWORK UniformTypeIdentifiers REQUIRED)
  find_library(CARBON_FRAMEWORK Carbon REQUIRED)
  find_library(CORETEXT_FRAMEWORK CoreText REQUIRED)
  find_library(COREGRAPHICS_FRAMEWORK CoreGraphics REQUIRED)
  find_library(USERNOTIFICATIONS_FRAMEWORK UserNotifications REQUIRED)
  find_library(SCREENCAPTUREKIT_FRAMEWORK ScreenCaptureKit REQUIRED)
  target_sources(${TARGET} PRIVATE src/platform/darwin/WindowCocoa.mm
      src/platform/darwin/ClipboardCocoa.mm src/platform/darwin/FileDialogCocoa.mm
      src/platform/darwin/SystemImageCocoa.mm src/platform/darwin/NativeAlertCocoa.mm
      src/platform/darwin/SpellCheckCocoa.mm
      src/platform/darwin/SecurityScopedBookmarkCocoa.mm
      src/platform/darwin/InputSourceCocoa.mm
      src/platform/darwin/SystemSettingsCocoa.mm
      src/platform/darwin/SystemFontsCocoa.mm
      src/platform/darwin/FontPanelCocoa.mm
      src/platform/darwin/ScreenCaptureCocoa.mm
      src/platform/darwin/NotificationCocoa.mm
      src/platform/darwin/ColorPanelCocoa.mm
      src/platform/darwin/DatePickerPanelCocoa.mm
      src/platform/darwin/TrayIconCocoa.mm
      src/platform/darwin/ColorDialogCocoa.mm
      src/platform/darwin/SingleInstanceCocoa.mm
      src/platform/darwin/ProcessStatsCocoa.cpp
      src/platform/darwin/SystemLocaleCocoa.mm
      src/platform/darwin/RecentDocumentsCocoa.mm)
  set_source_files_properties(src/platform/darwin/WindowCocoa.mm
      src/platform/darwin/ClipboardCocoa.mm src/platform/darwin/FileDialogCocoa.mm
      src/platform/darwin/SystemImageCocoa.mm src/platform/darwin/NativeAlertCocoa.mm
      src/platform/darwin/SpellCheckCocoa.mm
      src/platform/darwin/SecurityScopedBookmarkCocoa.mm
      src/platform/darwin/InputSourceCocoa.mm
      src/platform/darwin/SystemSettingsCocoa.mm
      src/platform/darwin/SystemFontsCocoa.mm
      src/platform/darwin/FontPanelCocoa.mm
      src/platform/darwin/ScreenCaptureCocoa.mm
      src/platform/darwin/NotificationCocoa.mm
      src/platform/darwin/ColorPanelCocoa.mm
      src/platform/darwin/DatePickerPanelCocoa.mm
      src/platform/darwin/TrayIconCocoa.mm
      src/platform/darwin/ColorDialogCocoa.mm
      src/platform/darwin/SingleInstanceCocoa.mm
      src/platform/darwin/SystemLocaleCocoa.mm
      src/platform/darwin/RecentDocumentsCocoa.mm

      PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(${TARGET} PRIVATE $<BUILD_INTERFACE:${COCOA_FRAMEWORK}>
      $<BUILD_INTERFACE:${METAL_FRAMEWORK}> $<BUILD_INTERFACE:${QUARTZCORE_FRAMEWORK}>
      $<BUILD_INTERFACE:${UNIFORMTYPEIDENTIFIERS_FRAMEWORK}>
      $<BUILD_INTERFACE:${CARBON_FRAMEWORK}>
      $<BUILD_INTERFACE:${CORETEXT_FRAMEWORK}>
      $<BUILD_INTERFACE:${COREGRAPHICS_FRAMEWORK}>
      $<BUILD_INTERFACE:${USERNOTIFICATIONS_FRAMEWORK}>
      $<BUILD_INTERFACE:${SCREENCAPTUREKIT_FRAMEWORK}>)
  target_compile_definitions(${TARGET} PRIVATE CORAL_UI_COCOA=1)
  set(CLIPBOARD_PLATFORM_SOURCE src/platform/darwin/ClipboardCocoa.mm)
  set(FILEDIALOG_PLATFORM_SOURCE src/platform/darwin/FileDialogCocoa.mm)
endif ()

if (UNIX AND NOT APPLE)
  set(CLIPBOARD_PLATFORM_SOURCE src/platform/linux/ClipboardLinux.cpp)
  set(FILEDIALOG_PLATFORM_SOURCE src/platform/linux/FileDialogLinux.cpp)
  target_sources(${TARGET} PRIVATE src/platform/linux/LinuxAppearance.cpp)
  target_sources(${TARGET} PRIVATE src/platform/linux/FileDialogPortal.cpp)
  option(CORAL_UI_FORCE_WAYLAND "Build the UI window against Wayland only (test/dev)" OFF)
  if (NOT CORAL_UI_FORCE_WAYLAND)
    find_package(X11 QUIET)
    if (X11_FOUND)
      target_link_libraries(${TARGET} PRIVATE $<BUILD_INTERFACE:X11::X11>)
      target_compile_definitions(${TARGET} PRIVATE CORAL_UI_X11=1)
      # XFixes turns the clipboard owner into a subscriber of selection-owner changes, so a copy from
      # another process is a push notification instead of owner polling. Optional: without the
      # extension the backend falls back to polling and the build stays identical.
      if (TARGET X11::Xfixes)
        target_link_libraries(${TARGET} PRIVATE $<BUILD_INTERFACE:X11::Xfixes>)
        target_compile_definitions(${TARGET} PRIVATE CORAL_UI_HAS_XFIXES=1)
      endif ()
      target_sources(${TARGET} PRIVATE src/platform/linux/WindowX11.cpp
          src/platform/linux/ImeBackendXim.cpp
          src/platform/linux/ClipboardX11.cpp
          src/platform/linux/XdndSource.cpp
          src/platform/linux/x11/WindowCaptureX11.cpp)
      find_package(PkgConfig QUIET)
      if (PkgConfig_FOUND)
        pkg_check_modules(IBUS QUIET IMPORTED_TARGET ibus-1.0)
        if (IBUS_FOUND)
          target_sources(${TARGET} PRIVATE src/platform/linux/ImeBackendIBus.cpp)
          target_link_directories(${TARGET} PUBLIC ${IBUS_LIBRARY_DIRS})
          target_link_libraries(${TARGET} PRIVATE $<BUILD_INTERFACE:PkgConfig::IBUS>)
          target_compile_definitions(${TARGET} PRIVATE CORAL_UI_HAS_IBUS=1)
        endif ()
      endif ()
    endif ()
  endif ()

  # Native Wayland: the client library, xkbcommon for key translation and the xdg-shell protocol
  # generated from the system wayland-protocols package.
  find_package(PkgConfig QUIET)
  if (PkgConfig_FOUND)
    pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
    # The UI owns the wl_surface; EGL needs a wl_egl_window wrapping it. Without this a native
    # Wayland window cannot create a GPU surface at all and every run falls back to XWayland.
    pkg_check_modules(WAYLAND_EGL QUIET IMPORTED_TARGET wayland-egl)
    pkg_check_modules(WAYLAND_CURSOR QUIET IMPORTED_TARGET wayland-cursor)
    pkg_check_modules(XKBCOMMON QUIET IMPORTED_TARGET xkbcommon)
    find_program(WAYLAND_SCANNER wayland-scanner)
    # Use the pkg-config executable CMake resolved, not a bare `pkg-config` from PATH: a sysroot or
    # cross build may only have the former.
    execute_process(COMMAND "${PKG_CONFIG_EXECUTABLE}" --variable=pkgdatadir wayland-protocols
        OUTPUT_VARIABLE WAYLAND_PROTOCOLS_DIR OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    # `--variable=pkgdatadir` is not prefixed by pkg-config's sysroot; prepend it when the path only
    # exists inside the sysroot. Without this, a sysroot build silently dropped Wayland entirely.
    if (DEFINED ENV{PKG_CONFIG_SYSROOT_DIR} AND NOT EXISTS
        "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml" AND
        EXISTS "$ENV{PKG_CONFIG_SYSROOT_DIR}${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml")
      set(WAYLAND_PROTOCOLS_DIR "$ENV{PKG_CONFIG_SYSROOT_DIR}${WAYLAND_PROTOCOLS_DIR}")
    endif ()
    if (WAYLAND_CLIENT_FOUND AND WAYLAND_EGL_FOUND AND XKBCOMMON_FOUND AND WAYLAND_SCANNER AND WAYLAND_PROTOCOLS_DIR)
      set(XDG_SHELL_XML "${WAYLAND_PROTOCOLS_DIR}/stable/xdg-shell/xdg-shell.xml")
      if (EXISTS "${XDG_SHELL_XML}")
        set(WAYLAND_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/wayland-generated")
        file(MAKE_DIRECTORY "${WAYLAND_GENERATED_DIR}")
        set(WAYLAND_HEADER "${WAYLAND_GENERATED_DIR}/xdg-shell-client-protocol.h")
        set(WAYLAND_CODE "${WAYLAND_GENERATED_DIR}/xdg-shell-protocol.c")
        add_custom_command(OUTPUT "${WAYLAND_HEADER}"
            COMMAND "${WAYLAND_SCANNER}" client-header "${XDG_SHELL_XML}" "${WAYLAND_HEADER}"
            DEPENDS "${XDG_SHELL_XML}")
        add_custom_command(OUTPUT "${WAYLAND_CODE}"
            COMMAND "${WAYLAND_SCANNER}" private-code "${XDG_SHELL_XML}" "${WAYLAND_CODE}"
            DEPENDS "${XDG_SHELL_XML}")
        set(FRACTIONAL_SCALE_XML
            "${WAYLAND_PROTOCOLS_DIR}/staging/fractional-scale/fractional-scale-v1.xml")
        set(FRACTIONAL_SCALE_HEADER
            "${WAYLAND_GENERATED_DIR}/fractional-scale-v1-client-protocol.h")
        set(FRACTIONAL_SCALE_CODE
            "${WAYLAND_GENERATED_DIR}/fractional-scale-v1-protocol.c")
        if (EXISTS "${FRACTIONAL_SCALE_XML}")
          add_custom_command(OUTPUT "${FRACTIONAL_SCALE_HEADER}"
              COMMAND "${WAYLAND_SCANNER}" client-header "${FRACTIONAL_SCALE_XML}"
              "${FRACTIONAL_SCALE_HEADER}" DEPENDS "${FRACTIONAL_SCALE_XML}")
          add_custom_command(OUTPUT "${FRACTIONAL_SCALE_CODE}"
              COMMAND "${WAYLAND_SCANNER}" private-code "${FRACTIONAL_SCALE_XML}"
              "${FRACTIONAL_SCALE_CODE}" DEPENDS "${FRACTIONAL_SCALE_XML}")
        endif ()
        set(VIEWPORTER_XML "${WAYLAND_PROTOCOLS_DIR}/stable/viewporter/viewporter.xml")
        set(VIEWPORTER_HEADER "${WAYLAND_GENERATED_DIR}/viewporter-client-protocol.h")
        set(VIEWPORTER_CODE "${WAYLAND_GENERATED_DIR}/viewporter-protocol.c")
        if (EXISTS "${VIEWPORTER_XML}")
          add_custom_command(OUTPUT "${VIEWPORTER_HEADER}"
              COMMAND "${WAYLAND_SCANNER}" client-header "${VIEWPORTER_XML}"
              "${VIEWPORTER_HEADER}" DEPENDS "${VIEWPORTER_XML}")
          add_custom_command(OUTPUT "${VIEWPORTER_CODE}"
              COMMAND "${WAYLAND_SCANNER}" private-code "${VIEWPORTER_XML}"
              "${VIEWPORTER_CODE}" DEPENDS "${VIEWPORTER_XML}")
        endif ()
        set(TEXT_INPUT_XML "${WAYLAND_PROTOCOLS_DIR}/unstable/text-input/text-input-unstable-v1.xml")
        set(TEXT_INPUT_HEADER "${WAYLAND_GENERATED_DIR}/text-input-unstable-v1-client-protocol.h")
        set(TEXT_INPUT_CODE "${WAYLAND_GENERATED_DIR}/text-input-unstable-v1-protocol.c")
        if (EXISTS "${TEXT_INPUT_XML}")
          add_custom_command(OUTPUT "${TEXT_INPUT_HEADER}"
              COMMAND "${WAYLAND_SCANNER}" client-header "${TEXT_INPUT_XML}" "${TEXT_INPUT_HEADER}"
              DEPENDS "${TEXT_INPUT_XML}")
          add_custom_command(OUTPUT "${TEXT_INPUT_CODE}"
              COMMAND "${WAYLAND_SCANNER}" private-code "${TEXT_INPUT_XML}" "${TEXT_INPUT_CODE}"
              DEPENDS "${TEXT_INPUT_XML}")
        endif ()
        set(TEXT_INPUT_V3_XML "${WAYLAND_PROTOCOLS_DIR}/unstable/text-input/text-input-unstable-v3.xml")
        set(TEXT_INPUT_V3_HEADER "${WAYLAND_GENERATED_DIR}/text-input-unstable-v3-client-protocol.h")
        set(TEXT_INPUT_V3_CODE "${WAYLAND_GENERATED_DIR}/text-input-unstable-v3-protocol.c")
        if (EXISTS "${TEXT_INPUT_V3_XML}")
          add_custom_command(OUTPUT "${TEXT_INPUT_V3_HEADER}"
              COMMAND "${WAYLAND_SCANNER}" client-header "${TEXT_INPUT_V3_XML}" "${TEXT_INPUT_V3_HEADER}"
              DEPENDS "${TEXT_INPUT_V3_XML}")
          add_custom_command(OUTPUT "${TEXT_INPUT_V3_CODE}"
              COMMAND "${WAYLAND_SCANNER}" private-code "${TEXT_INPUT_V3_XML}" "${TEXT_INPUT_V3_CODE}"
              DEPENDS "${TEXT_INPUT_V3_XML}")
        endif ()
        enable_language(C)
        set_source_files_properties("${WAYLAND_CODE}" PROPERTIES LANGUAGE C)
        if (EXISTS "${FRACTIONAL_SCALE_XML}")
          set_source_files_properties("${FRACTIONAL_SCALE_CODE}" PROPERTIES LANGUAGE C)
          target_sources(${TARGET} PRIVATE "${FRACTIONAL_SCALE_HEADER}"
              "${FRACTIONAL_SCALE_CODE}")
          target_compile_definitions(${TARGET} PRIVATE CORAL_UI_WAYLAND_FRACTIONAL_SCALE=1)
        endif ()
        if (EXISTS "${VIEWPORTER_XML}")
          set_source_files_properties("${VIEWPORTER_CODE}" PROPERTIES LANGUAGE C)
          target_sources(${TARGET} PRIVATE "${VIEWPORTER_HEADER}" "${VIEWPORTER_CODE}")
          target_compile_definitions(${TARGET} PRIVATE CORAL_UI_WAYLAND_VIEWPORTER=1)
        endif ()
        if (EXISTS "${TEXT_INPUT_XML}")
          set_source_files_properties("${TEXT_INPUT_CODE}" PROPERTIES LANGUAGE C)
          target_sources(${TARGET} PRIVATE "${TEXT_INPUT_HEADER}" "${TEXT_INPUT_CODE}")
          target_compile_definitions(${TARGET} PRIVATE CORAL_UI_WAYLAND_TEXT_INPUT=1)
        endif ()
        if (EXISTS "${TEXT_INPUT_V3_XML}")
          set_source_files_properties("${TEXT_INPUT_V3_CODE}" PROPERTIES LANGUAGE C)
          target_sources(${TARGET} PRIVATE "${TEXT_INPUT_V3_HEADER}" "${TEXT_INPUT_V3_CODE}")
          target_compile_definitions(${TARGET} PRIVATE CORAL_UI_WAYLAND_TEXT_INPUT_V3=1)
        endif ()
        # PRIMARY selection ("select to copy"): optional, because not every compositor implements it.
        # Alpha modifier: Wayland's per-surface opacity, used by `Window::setOpacity`.
        set(ALPHA_MODIFIER_XML
            "${WAYLAND_PROTOCOLS_DIR}/staging/alpha-modifier/alpha-modifier-v1.xml")
        set(ALPHA_MODIFIER_HEADER
            "${WAYLAND_GENERATED_DIR}/alpha-modifier-v1-client-protocol.h")
        set(ALPHA_MODIFIER_CODE
            "${WAYLAND_GENERATED_DIR}/alpha-modifier-v1-protocol.c")
        if (EXISTS "${ALPHA_MODIFIER_XML}")
          add_custom_command(OUTPUT "${ALPHA_MODIFIER_HEADER}"
              COMMAND "${WAYLAND_SCANNER}" client-header "${ALPHA_MODIFIER_XML}"
              "${ALPHA_MODIFIER_HEADER}" DEPENDS "${ALPHA_MODIFIER_XML}")
          add_custom_command(OUTPUT "${ALPHA_MODIFIER_CODE}"
              COMMAND "${WAYLAND_SCANNER}" private-code "${ALPHA_MODIFIER_XML}"
              "${ALPHA_MODIFIER_CODE}" DEPENDS "${ALPHA_MODIFIER_XML}")
          set_source_files_properties("${ALPHA_MODIFIER_CODE}" PROPERTIES LANGUAGE C)
          target_sources(${TARGET} PRIVATE "${ALPHA_MODIFIER_HEADER}" "${ALPHA_MODIFIER_CODE}")
          target_compile_definitions(${TARGET} PRIVATE CORAL_UI_WAYLAND_ALPHA_MODIFIER=1)
        endif ()
        # xdg-foreign: exports a toplevel handle a portal file dialog can use as `parent_window`.
        set(XDG_FOREIGN_XML
            "${WAYLAND_PROTOCOLS_DIR}/unstable/xdg-foreign/xdg-foreign-unstable-v2.xml")
        set(XDG_FOREIGN_HEADER
            "${WAYLAND_GENERATED_DIR}/xdg-foreign-unstable-v2-client-protocol.h")
        set(XDG_FOREIGN_CODE
            "${WAYLAND_GENERATED_DIR}/xdg-foreign-unstable-v2-protocol.c")
        if (EXISTS "${XDG_FOREIGN_XML}")
          add_custom_command(OUTPUT "${XDG_FOREIGN_HEADER}"
              COMMAND "${WAYLAND_SCANNER}" client-header "${XDG_FOREIGN_XML}"
              "${XDG_FOREIGN_HEADER}" DEPENDS "${XDG_FOREIGN_XML}")
          add_custom_command(OUTPUT "${XDG_FOREIGN_CODE}"
              COMMAND "${WAYLAND_SCANNER}" private-code "${XDG_FOREIGN_XML}"
              "${XDG_FOREIGN_CODE}" DEPENDS "${XDG_FOREIGN_XML}")
          set_source_files_properties("${XDG_FOREIGN_CODE}" PROPERTIES LANGUAGE C)
          target_sources(${TARGET} PRIVATE "${XDG_FOREIGN_HEADER}" "${XDG_FOREIGN_CODE}")
          target_compile_definitions(${TARGET} PRIVATE CORAL_UI_WAYLAND_XDG_FOREIGN=1)
        endif ()
        # Server-side decorations: KDE and wlroots compositors implement this; GNOME does not, so a
        # client that wants a frame there still draws its own chrome.
        set(XDG_DECORATION_XML
            "${WAYLAND_PROTOCOLS_DIR}/unstable/xdg-decoration/xdg-decoration-unstable-v1.xml")
        set(XDG_DECORATION_HEADER
            "${WAYLAND_GENERATED_DIR}/xdg-decoration-unstable-v1-client-protocol.h")
        set(XDG_DECORATION_CODE
            "${WAYLAND_GENERATED_DIR}/xdg-decoration-unstable-v1-protocol.c")
        if (EXISTS "${XDG_DECORATION_XML}")
          add_custom_command(OUTPUT "${XDG_DECORATION_HEADER}"
              COMMAND "${WAYLAND_SCANNER}" client-header "${XDG_DECORATION_XML}"
              "${XDG_DECORATION_HEADER}" DEPENDS "${XDG_DECORATION_XML}")
          add_custom_command(OUTPUT "${XDG_DECORATION_CODE}"
              COMMAND "${WAYLAND_SCANNER}" private-code "${XDG_DECORATION_XML}"
              "${XDG_DECORATION_CODE}" DEPENDS "${XDG_DECORATION_XML}")
          set_source_files_properties("${XDG_DECORATION_CODE}" PROPERTIES LANGUAGE C)
          target_sources(${TARGET} PRIVATE "${XDG_DECORATION_HEADER}" "${XDG_DECORATION_CODE}")
          target_compile_definitions(${TARGET} PRIVATE CORAL_UI_WAYLAND_XDG_DECORATION=1)
        endif ()
        # Cursor shapes: the compositor draws the theme's cursor, so the app does not need a cursor
        # theme dependency and still gets the right I-beam/resize/move shapes.
        set(CURSOR_SHAPE_XML
            "${WAYLAND_PROTOCOLS_DIR}/staging/cursor-shape/cursor-shape-v1.xml")
        set(CURSOR_SHAPE_HEADER
            "${WAYLAND_GENERATED_DIR}/cursor-shape-v1-client-protocol.h")
        set(CURSOR_SHAPE_CODE
            "${WAYLAND_GENERATED_DIR}/cursor-shape-v1-protocol.c")
        if (EXISTS "${CURSOR_SHAPE_XML}")
          add_custom_command(OUTPUT "${CURSOR_SHAPE_HEADER}"
              COMMAND "${WAYLAND_SCANNER}" client-header "${CURSOR_SHAPE_XML}"
              "${CURSOR_SHAPE_HEADER}" DEPENDS "${CURSOR_SHAPE_XML}")
          add_custom_command(OUTPUT "${CURSOR_SHAPE_CODE}"
              COMMAND "${WAYLAND_SCANNER}" private-code "${CURSOR_SHAPE_XML}"
              "${CURSOR_SHAPE_CODE}" DEPENDS "${CURSOR_SHAPE_XML}")
          set_source_files_properties("${CURSOR_SHAPE_CODE}" PROPERTIES LANGUAGE C)
          target_sources(${TARGET} PRIVATE "${CURSOR_SHAPE_HEADER}" "${CURSOR_SHAPE_CODE}")
          target_compile_definitions(${TARGET} PRIVATE CORAL_UI_WAYLAND_CURSOR_SHAPE=1)
          # cursor-shape-v1 has a get_tablet_tool_v2 request, so its generated protocol table
          # references the tablet interface even when the app never uses a pen. Compile that
          # interface in as well, or the cursor protocol object fails to link.
          set(TABLET_XML "${WAYLAND_PROTOCOLS_DIR}/unstable/tablet/tablet-unstable-v2.xml")
          set(TABLET_HEADER "${WAYLAND_GENERATED_DIR}/tablet-unstable-v2-client-protocol.h")
          set(TABLET_CODE "${WAYLAND_GENERATED_DIR}/tablet-unstable-v2-protocol.c")
          if (EXISTS "${TABLET_XML}")
            add_custom_command(OUTPUT "${TABLET_HEADER}"
                COMMAND "${WAYLAND_SCANNER}" client-header "${TABLET_XML}"
                "${TABLET_HEADER}" DEPENDS "${TABLET_XML}")
            add_custom_command(OUTPUT "${TABLET_CODE}"
                COMMAND "${WAYLAND_SCANNER}" private-code "${TABLET_XML}"
                "${TABLET_CODE}" DEPENDS "${TABLET_XML}")
            set_source_files_properties("${TABLET_CODE}" PROPERTIES LANGUAGE C)
            target_sources(${TARGET} PRIVATE "${TABLET_HEADER}" "${TABLET_CODE}")
          endif ()
        endif ()
        set(PRIMARY_SELECTION_XML
            "${WAYLAND_PROTOCOLS_DIR}/unstable/primary-selection/primary-selection-unstable-v1.xml")
        set(PRIMARY_SELECTION_HEADER
            "${WAYLAND_GENERATED_DIR}/primary-selection-unstable-v1-client-protocol.h")
        set(PRIMARY_SELECTION_CODE
            "${WAYLAND_GENERATED_DIR}/primary-selection-unstable-v1-protocol.c")
        if (EXISTS "${PRIMARY_SELECTION_XML}")
          add_custom_command(OUTPUT "${PRIMARY_SELECTION_HEADER}"
              COMMAND "${WAYLAND_SCANNER}" client-header "${PRIMARY_SELECTION_XML}"
              "${PRIMARY_SELECTION_HEADER}" DEPENDS "${PRIMARY_SELECTION_XML}")
          add_custom_command(OUTPUT "${PRIMARY_SELECTION_CODE}"
              COMMAND "${WAYLAND_SCANNER}" private-code "${PRIMARY_SELECTION_XML}"
              "${PRIMARY_SELECTION_CODE}" DEPENDS "${PRIMARY_SELECTION_XML}")
          set_source_files_properties("${PRIMARY_SELECTION_CODE}" PROPERTIES LANGUAGE C)
          target_sources(${TARGET} PRIVATE "${PRIMARY_SELECTION_HEADER}" "${PRIMARY_SELECTION_CODE}")
          target_compile_definitions(${TARGET} PRIVATE CORAL_UI_WAYLAND_PRIMARY_SELECTION=1)
        endif ()
        target_sources(${TARGET} PRIVATE "${WAYLAND_HEADER}" "${WAYLAND_CODE}")
        target_include_directories(${TARGET} PRIVATE "${WAYLAND_GENERATED_DIR}")
        target_compile_definitions(${TARGET} PRIVATE CORAL_UI_WAYLAND=1)
        target_sources(${TARGET} PRIVATE src/platform/linux/WindowWayland.cpp
            src/platform/linux/ClipboardWayland.cpp)
        target_link_libraries(${TARGET} PRIVATE $<BUILD_INTERFACE:PkgConfig::WAYLAND_CLIENT> $<BUILD_INTERFACE:PkgConfig::WAYLAND_EGL> $<BUILD_INTERFACE:PkgConfig::XKBCOMMON>)
        if (WAYLAND_CURSOR_FOUND)
          target_link_directories(${TARGET} PUBLIC ${WAYLAND_CURSOR_LIBRARY_DIRS})
          target_link_libraries(${TARGET} PRIVATE ${WAYLAND_CURSOR_LIBRARIES})
          target_compile_definitions(${TARGET} PRIVATE CORAL_UI_WAYLAND_CURSOR_THEME=1)
        endif ()
      endif ()
    endif ()
  endif ()

  # The AT-SPI tree is the one D-Bus consumer that is independent of the window system; its source is
  # selected here so a headless build with libdbus still publishes accessibility for a window.
  if (CORAL_DBUS_AVAILABLE)
    target_sources(${TARGET} PRIVATE src/platform/linux/AtspiBridge.cpp)
    target_compile_definitions(${TARGET} PRIVATE CORAL_UI_HAS_ATSPI=1)
  else ()
    # WindowX11/WindowWayland always call createAtspiBridge; without libdbus it has to answer null.
    target_sources(${TARGET} PRIVATE src/platform/linux/AtspiBridgeStub.cpp)
  endif ()
  target_link_libraries(${TARGET} PRIVATE ${CMAKE_DL_LIBS})
endif ()

target_sources(${TARGET} PRIVATE ${CLIPBOARD_PLATFORM_SOURCE} ${FILEDIALOG_PLATFORM_SOURCE})

if (MSVC)
  target_compile_options(${TARGET} PRIVATE /W4 /utf-8)
else ()
  target_compile_options(${TARGET} PRIVATE -Wall -Wextra)
endif ()

coral_ui_install(${TARGET} EXPORT CoralUITargets)

# vendored archives that CoralUI's static libraries need at final link time but whose own third-party
# install options are disabled in this build; install the built file directly.
if (TARGET png)
  # png is static in this build, so its archive is the only artifact: `$<TARGET_FILE>` and
  # `$<TARGET_LINKER_FILE>` are the same file, and installing both put a second copy in `bin`.
  install(FILES $<TARGET_FILE:png> DESTINATION lib)
endif ()
# zlib's own directory registers no install rules in this build (its generated cmake_install.cmake is
# empty), so ship the built archive by path; it is what libpng/FreeType reference at final link time.
# Use the target rather than a configure-time exists() check: on a fresh tree z.lib has not been built
# yet, the rule would be skipped, and the packaged png.lib would fail to link against zlib.
if (TARGET z)
  install(FILES $<TARGET_FILE:z> DESTINATION lib)
endif ()
# The vendored shaderc stack: only shaderc.lib has a working install rule of its own, so ship the
# archives it links against. Ask the targets for their files instead of naming build paths with a
# hard-coded debug postfix: `glslangd.lib`/`SPIRVd.lib` only exist in Debug, and the guard based on
# those names silently dropped the whole chain from a Release install (a Release consumer then failed
# to link `shaderc_*`/`glslang_*` symbols). Guarded per target so a Vulkan-less build still configures.
foreach (_target shaderc_util glslang SPIRV SPIRV-Tools SPIRV-Tools-opt)
  if (TARGET ${_target})
    install(FILES $<TARGET_FILE:${_target}> DESTINATION lib)
  endif ()
endforeach ()

# The portable headers and the platform-capability interfaces under include/coral/ui/platform are the
# public SDK surface. The old per-platform include/coral/ui/macos and include/coral/ui/win32 trees were removed
# with the Native* control wrappers, so there is nothing extra to install for a platform.
install(DIRECTORY ${PUBLIC_HDR_DIR}/coral/ui DESTINATION include/coral)

# Translation catalogues belong to the SDK, not to the demo: `loadCatalogDirectory()` takes a
# directory, so the installed `share/coral/i18n` is the packaging contract (`CoralUI_I18N_DIR` in the
# package config points at it). Only the catalogues ship -- the rest of `resources/` is development
# material.
install(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/resources/i18n/ DESTINATION share/coral/i18n
    FILES_MATCHING PATTERN "*.catalog")

# find_package(CoralUI): the SDK entry point. The first-party targets are installed as an export set
# (`install(EXPORT CoralUITargets)`); the config adds what an export cannot carry -- the vendored
# archives and the platform/imported libraries those targets link in the build tree -- by appending
# them to the exported targets link interfaces. (see docs/P3_6_PACKAGING.md §3.1).
# The SDK package (export set + config) is generated by a standalone CoralUI configure. As a subproject
# the application installs the frameworks' libraries and headers, and the export set is the application's
# business, not this module's.
if (CORAL_INSTALL_CMAKE_PACKAGE)
  include(CMakePackageConfigHelpers)
  set(CORAL_UI_CMAKE_DIR "lib/cmake/CoralUI")
  set(CORAL_UI_LIB_SUBDIR "")
  install(EXPORT CoralUITargets
      FILE CoralUITargets.cmake
      NAMESPACE Coral::
      DESTINATION ${CORAL_UI_CMAKE_DIR}
  )
  configure_package_config_file(
      ${CMAKE_CURRENT_SOURCE_DIR}/../cmake/CoralUIConfig.cmake.in
      ${CMAKE_CURRENT_BINARY_DIR}/CoralUIConfig.cmake
      INSTALL_DESTINATION ${CORAL_UI_CMAKE_DIR}
  )
  write_basic_package_version_file(
      ${CMAKE_CURRENT_BINARY_DIR}/CoralUIConfigVersion.cmake
      VERSION ${CORAL_VERSION}
      COMPATIBILITY SameMajorVersion
  )
  install(FILES
      ${CMAKE_CURRENT_BINARY_DIR}/CoralUIConfig.cmake
      ${CMAKE_CURRENT_BINARY_DIR}/CoralUIConfigVersion.cmake
      DESTINATION ${CORAL_UI_CMAKE_DIR}
  )
endif ()

if (CORAL_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tools)
  add_subdirectory(tests)
  add_subdirectory(benchmarks)
  # The demo and verification programs live in the repository's examples/ project, not here: the
  # framework root adds them only for a standalone configure. An application that embeds this module
  # builds its own products instead.
endif ()
