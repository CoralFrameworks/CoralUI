# ==================================================================================================
# CoralUI examples - the UI demos
# ==================================================================================================
# `ui_demo` is the manual smoke test for the window, layout, input and present path: a native window,
# or `--headless` for an offscreen surface, with a sectioned control gallery, a scrollable sidebar and
# a control page on the right. `ui_mvvm_demo` is the reference page for the declarative slice: a
# view model in a `DataContext`, an immutable `Element` tree and the `Reconciler` patching the layer
# tree. `ui_declarative_gallery` is the same kind of sectioned catalogue written entirely in the
# declarative style, with one CTest per page and a `--self-check` model/identity pass.
#
# `ui_demo` is also the visual catalog for the cross-platform control set.
# All examples are clients of the public API only and can write a PNG, which is what the headless
# checks below run: no display, no input, just create -> render -> snapshot -> encode.

# The reference fonts are part of this project: CORAL_ASSETS_DIR is the examples/ directory, which
# contains fonts/. Nothing outside the repository is needed to build or run the checks.
set(CORALUI_EXAMPLE_ASSETS "${CMAKE_CURRENT_LIST_DIR}/..")

add_executable(ui_demo ui_demo.cpp gallery_sections.cpp)
target_link_libraries(ui_demo PRIVATE coral-ui coral-mvvm minilog)
target_compile_definitions(ui_demo PRIVATE CORAL_ASSETS_DIR="${CORALUI_EXAMPLE_ASSETS}")

add_executable(ui_mvvm_demo ui_mvvm_demo.cpp)
target_link_libraries(ui_mvvm_demo PRIVATE coral-ui coral-mvvm minilog)
target_compile_definitions(ui_mvvm_demo PRIVATE CORAL_ASSETS_DIR="${CORALUI_EXAMPLE_ASSETS}")

# The declarative gallery is the counterpart of `ui_demo`: the same kind of sectioned catalogue, but
# every page is an immutable Element tree reconciled into the layer tree, and no page class derives
# from Layer. `--self-check` drives every page and asserts the footer layer identity survives.
add_executable(ui_declarative_gallery ui_declarative_gallery.cpp)
target_link_libraries(ui_declarative_gallery PRIVATE coral-ui minilog)
target_compile_definitions(ui_declarative_gallery PRIVATE CORAL_ASSETS_DIR="${CORALUI_EXAMPLE_ASSETS}")

# The DSL gallery is the full declarative catalogue ported to the variadic/theme façade over the
# same Element/Reconciler pipeline. It adds Waveform and DSL pages after the Escape hatch, including
# a retained custom control hosted through `dsl::Canvas`.
add_executable(ui_dsl_gallery ui_dsl_gallery.cpp)
target_link_libraries(ui_dsl_gallery PRIVATE coral-ui minilog)
target_compile_definitions(ui_dsl_gallery PRIVATE CORAL_ASSETS_DIR="${CORALUI_EXAMPLE_ASSETS}")

# The DSL benchmark is a baseline, not a timing gate: it reports the cost of a rebuild/layout/paint
# cycle and an Element-content popup. The CTest invocation keeps the path exercised in CI without
# turning a shared-runner scheduling hiccup into a failure.
# The editor shell: a client-decorated window whose caption is drawn by the application. It is the
# reference for `Window::Decorations::Client` + `WindowChromeMetrics` + `TitleBar` behaviour (drag,
# resize, the three window controls and the maximize/restore state), and it writes a PNG headless.
add_executable(ui_editor_header ui_editor_header.cpp)
target_link_libraries(ui_editor_header PRIVATE coral-ui minilog)
target_compile_definitions(ui_editor_header PRIVATE CORAL_ASSETS_DIR="${CORALUI_EXAMPLE_ASSETS}")

add_executable(ui_dsl_bench ui_dsl_bench.cpp)
target_link_libraries(ui_dsl_bench PRIVATE coral-ui minilog)

# On macOS the interactive demo is a real application bundle: Finder launch, Dock identity, a bundle
# id and version. The headless checks still invoke the executable inside the bundle, so `ctest` needs
# no separate target.
if (APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
  if (NOT DEFINED CORAL_MACOS_MINIMUM_SYSTEM_VERSION)
    if (CMAKE_OSX_DEPLOYMENT_TARGET)
      set(CORAL_MACOS_MINIMUM_SYSTEM_VERSION "${CMAKE_OSX_DEPLOYMENT_TARGET}")
    else ()
      set(CORAL_MACOS_MINIMUM_SYSTEM_VERSION "13.0")
    endif ()
  endif ()
  set(_coral_demo_version "0.0.0")
  if (EXISTS "${CORALUI_EXAMPLE_ASSETS}/../VERSION")
    file(STRINGS "${CORALUI_EXAMPLE_ASSETS}/../VERSION" _coral_demo_version LIMIT_COUNT 1)
    string(STRIP "${_coral_demo_version}" _coral_demo_version)
  endif ()
  set_target_properties(ui_demo PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
    MACOSX_BUNDLE_BUNDLE_NAME "Coral UI Demo"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.coral.ui.demo"
    MACOSX_BUNDLE_BUNDLE_VERSION "${_coral_demo_version}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${_coral_demo_version}"
  )

  # The sandboxed app must read its reference font from inside the bundle.
  add_custom_command(TARGET ui_demo POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_BUNDLE_CONTENT_DIR:ui_demo>/Resources/fonts"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CORALUI_EXAMPLE_ASSETS}/fonts/NotoSansSC-Regular.otf"
        "$<TARGET_BUNDLE_CONTENT_DIR:ui_demo>/Resources/fonts/NotoSansSC-Regular.otf"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/AppIcon.icns"
        "$<TARGET_BUNDLE_CONTENT_DIR:ui_demo>/Resources/AppIcon.icns"
      COMMENT "Bundling the reference font and app icon into ui_demo.app"
      VERBATIM)

  # Distribution hook: an identity from the login keychain or a Developer ID certificate signs the
  # bundle after it is built. An empty identity keeps the default unsigned development build.
  set(CORAL_MACOS_CODE_SIGN_IDENTITY "" CACHE STRING
      "macOS code-signing identity for ui_demo ('-' for ad-hoc); empty leaves it unsigned")
  option(CORAL_MACOS_HARDENED_RUNTIME "Sign ui_demo with the hardened runtime" ON)
  set(CORAL_MACOS_ENTITLEMENTS "" CACHE FILEPATH
      "Optional entitlements plist used when signing ui_demo")
  if (CORAL_MACOS_CODE_SIGN_IDENTITY)
    set(_coral_sign_args --force --sign "${CORAL_MACOS_CODE_SIGN_IDENTITY}")
    if (CORAL_MACOS_CODE_SIGN_IDENTITY STREQUAL "-")
      list(APPEND _coral_sign_args --timestamp=none)
    else ()
      list(APPEND _coral_sign_args --timestamp)
    endif ()
    if (CORAL_MACOS_HARDENED_RUNTIME)
      list(APPEND _coral_sign_args --options runtime)
    endif ()
    if (CORAL_MACOS_ENTITLEMENTS)
      list(APPEND _coral_sign_args --entitlements "${CORAL_MACOS_ENTITLEMENTS}")
    endif ()
    add_custom_command(TARGET ui_demo POST_BUILD
        COMMAND codesign ${_coral_sign_args} "$<TARGET_BUNDLE_DIR:ui_demo>"
        COMMENT "Signing ui_demo.app with ${CORAL_MACOS_CODE_SIGN_IDENTITY}"
        VERBATIM)
  endif ()
endif ()

foreach (example ui_demo ui_mvvm_demo ui_declarative_gallery)
  if (MSVC)
    target_compile_options(${example} PRIVATE /W4 /utf-8)
  else ()
    target_compile_options(${example} PRIVATE -Wall -Wextra)
  endif ()
  set_target_properties(${example} PROPERTIES FOLDER Examples)
endforeach ()

# The target file, not the bare name: with a multi-config generator the test has to run the executable
# this build produced.
add_test(NAME example_ui_demo_headless
    COMMAND $<TARGET_FILE:ui_demo> --headless --frames 2 --width 960 --height 700
        --out "${CMAKE_CURRENT_BINARY_DIR}/ui_demo.png")
set_tests_properties(example_ui_demo_headless PROPERTIES LABELS examples)

add_test(NAME example_ui_demo_light_headless
    COMMAND $<TARGET_FILE:ui_demo> --headless --frames 2 --width 960 --height 700
        --theme light --out "${CMAKE_CURRENT_BINARY_DIR}/ui_demo_light.png")
set_tests_properties(example_ui_demo_light_headless PROPERTIES LABELS examples)

# One synthetic click on the sidebar skin button: the gallery must replace the window theme,
# rebuild the current page against it, and still render a valid frame.
add_test(NAME example_ui_demo_theme_toggle_headless
    COMMAND $<TARGET_FILE:ui_demo> --headless --frames 2 --width 960 --height 700
        --click-x 100 --click-y 79 --out "${CMAKE_CURRENT_BINARY_DIR}/ui_demo_theme_toggle.png")
set_tests_properties(example_ui_demo_theme_toggle_headless PROPERTIES LABELS examples)

add_test(NAME example_ui_demo_lists_headless
    COMMAND $<TARGET_FILE:ui_demo> --headless --frames 2 --width 960 --height 700 --section 6)
set_tests_properties(example_ui_demo_lists_headless PROPERTIES LABELS examples)

add_test(NAME example_ui_demo_control_headless
    COMMAND $<TARGET_FILE:ui_demo> --headless --frames 2 --width 960 --height 700 --control Banner)
set_tests_properties(example_ui_demo_control_headless PROPERTIES LABELS examples)

add_test(NAME example_ui_demo_more_headless
    COMMAND $<TARGET_FILE:ui_demo> --headless --frames 2 --width 960 --height 700 --section 8)
set_tests_properties(example_ui_demo_more_headless PROPERTIES LABELS examples)

add_test(NAME example_ui_demo_native_headless
    COMMAND $<TARGET_FILE:ui_demo> --headless --frames 2 --width 960 --height 700 --section 7)
set_tests_properties(example_ui_demo_native_headless PROPERTIES LABELS examples)

# The MVVM page measures and shapes real text, so it needs the reference font bundled under
# examples/fonts/. The executable still builds if the font is missing; only the check is left out.
if (EXISTS "${CORALUI_EXAMPLE_ASSETS}/fonts/NotoSansSC-Regular.otf")
  add_test(NAME example_ui_mvvm_headless
      COMMAND $<TARGET_FILE:ui_mvvm_demo> --frames 1
          --out "${CMAKE_CURRENT_BINARY_DIR}/ui_mvvm_demo.png")
  set_tests_properties(example_ui_mvvm_headless PROPERTIES LABELS examples)
  # The editor shell draws a client-decorated caption, so its headless check also proves that the
  # chrome-metrics-based header lays out (the three controls at `buttonWidth`, the header at
  # `titleBarHeight`) without a display.
  add_test(NAME example_ui_editor_header_headless
      COMMAND $<TARGET_FILE:ui_editor_header>
          --out "${CMAKE_CURRENT_BINARY_DIR}/ui_editor_header.png")
  set_tests_properties(example_ui_editor_header_headless PROPERTIES LABELS examples)

  # One check per declarative gallery page: each page is an independent Element tree, so a broken
  # page fails only its own test. The self-check additionally drives every page and asserts that the
  # footer layer identity survives a rebuild.
  foreach (section RANGE 0 6)

add_test(NAME example_ui_declarative_gallery_section${section}_headless
        COMMAND $<TARGET_FILE:ui_declarative_gallery> --headless --frames 2
            --section ${section}
            --out "${CMAKE_CURRENT_BINARY_DIR}/ui_declarative_gallery_${section}.png")
    set_tests_properties(example_ui_declarative_gallery_section${section}_headless
        PROPERTIES LABELS examples)
  endforeach ()
  foreach (section RANGE 0 8)
    add_test(NAME example_ui_dsl_gallery_section${section}_headless
        COMMAND $<TARGET_FILE:ui_dsl_gallery> --headless --frames 2 --section ${section}
            --out "${CMAKE_CURRENT_BINARY_DIR}/ui_dsl_gallery_${section}.png")
    set_tests_properties(example_ui_dsl_gallery_section${section}_headless PROPERTIES LABELS examples)
  endforeach ()
  # Rendering regression gate: the pages rendered above are compared against committed baselines.
  # Glyph rasterisation differs a little between drivers, so the comparison allows a per-channel
  # tolerance and a mismatch budget (see modules/ui/tools/snapshot_check.cpp); a layout or paint
  # regression is far larger than either. Regenerate a baseline with
  #   ui_snapshot_check --actual <page.png> --expected <golden.png> --update
  # and review the image before committing it.
  # The baselines were rasterised on Windows, and the comparison is against those exact pixels; a
  # different platform needs its own set (generate it with --update on that machine and keep it in a
  # per-platform directory) before the gate means anything there. Windows CI builds the tool and
  # runs these; the other jobs do not.
  if (WIN32)
  set(CORAL_EXAMPLE_GOLDEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/golden")
  foreach (section 0 1 2)
    add_test(NAME example_ui_dsl_gallery_golden_${section}
        COMMAND $<TARGET_FILE:ui_snapshot_check>
            --actual "${CMAKE_CURRENT_BINARY_DIR}/ui_dsl_gallery_${section}.png"
            --expected "${CORAL_EXAMPLE_GOLDEN_DIR}/dsl_gallery_${section}.png"
            --tolerance 16 --max-mismatch-ratio 0.02)
    set_tests_properties(example_ui_dsl_gallery_golden_${section} PROPERTIES
        LABELS examples
        DEPENDS example_ui_dsl_gallery_section${section}_headless)
  endforeach ()
  add_test(NAME example_ui_demo_golden
      COMMAND $<TARGET_FILE:ui_snapshot_check>
          --actual "${CMAKE_CURRENT_BINARY_DIR}/ui_demo.png"
          --expected "${CORAL_EXAMPLE_GOLDEN_DIR}/control_gallery.png"
          --tolerance 16 --max-mismatch-ratio 0.02)
  set_tests_properties(example_ui_demo_golden PROPERTIES
      LABELS examples
      DEPENDS example_ui_demo_headless)
  endif ()
  add_test(NAME example_ui_dsl_bench
      COMMAND $<TARGET_FILE:ui_dsl_bench> --iterations 20 --rows 120)
  set_tests_properties(example_ui_dsl_bench PROPERTIES LABELS examples TIMEOUT 120)

  add_test(NAME example_ui_dsl_gallery_self_check
      COMMAND $<TARGET_FILE:ui_dsl_gallery> --headless --self-check
          --out "${CMAKE_CURRENT_BINARY_DIR}/ui_dsl_gallery_self_check.png")
  set_tests_properties(example_ui_dsl_gallery_self_check PROPERTIES LABELS examples)  # Fractional-DPI smoke: these exercise the same Layout and custom Waveform pages at the scales
  # where composed masks and layer bounds have historically diverged from the 1.0 case.
  foreach (scale 1.25 1.5 2.0)
    string(REPLACE "." "_" scale_tag "${scale}")
    add_test(NAME example_ui_dsl_gallery_dpi_${scale_tag}_layout
        COMMAND $<TARGET_FILE:ui_dsl_gallery> --headless --frames 2 --section 1
            --scale ${scale}
            --out "${CMAKE_CURRENT_BINARY_DIR}/ui_dsl_gallery_dpi_${scale_tag}_layout.png")
    set_tests_properties(example_ui_dsl_gallery_dpi_${scale_tag}_layout PROPERTIES LABELS examples)
  endforeach ()
  add_test(NAME example_ui_dsl_gallery_dpi_1_5_waveform
      COMMAND $<TARGET_FILE:ui_dsl_gallery> --headless --frames 2 --section 7 --scale 1.5
          --out "${CMAKE_CURRENT_BINARY_DIR}/ui_dsl_gallery_dpi_1_5_waveform.png")
  set_tests_properties(example_ui_dsl_gallery_dpi_1_5_waveform PROPERTIES LABELS examples)
  add_test(NAME example_ui_declarative_gallery_light_headless
      COMMAND $<TARGET_FILE:ui_declarative_gallery> --headless --frames 2 --theme light
          --out "${CMAKE_CURRENT_BINARY_DIR}/ui_declarative_gallery_light.png")
  set_tests_properties(example_ui_declarative_gallery_light_headless PROPERTIES LABELS examples)

  add_test(NAME example_ui_declarative_gallery_self_check
      COMMAND $<TARGET_FILE:ui_declarative_gallery> --headless --self-check
          --out "${CMAKE_CURRENT_BINARY_DIR}/ui_declarative_gallery_self_check.png")
  set_tests_properties(example_ui_declarative_gallery_self_check PROPERTIES LABELS examples)
else ()
  message(STATUS
      "CoralUI examples: the bundled reference font examples/fonts/NotoSansSC-Regular.otf is missing; "
      "the ui_mvvm_demo and ui_declarative_gallery checks are not registered")
endif ()
