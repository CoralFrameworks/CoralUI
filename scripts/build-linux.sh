#!/usr/bin/env bash
# ==================================================================================================
# CoralUI Linux build
# ==================================================================================================
# Configures, builds, tests and packages this repository as a standalone project on Linux. It is the
# Linux counterpart of scripts/build-windows.ps1 and scripts/check-macos.sh:
#
#   ./scripts/build-linux.sh                 # Release, all suites and demos
#   ./scripts/build-linux.sh --debug         # Debug
#   ./scripts/build-linux.sh --no-tests      # framework + examples, no GoogleTest
#   ./scripts/build-linux.sh --clean         # remove the build directory first
#   ./scripts/build-linux.sh --package       # also stage and archive the demo applications
#
# Dependencies declared in .gitmodules are fetched automatically through scripts/bootstrap.sh when
# they are missing, so a fresh checkout needs one command.
#
# The Linux native backends need the X11 and Wayland development packages. A normal desktop install
# has them; a container/CI image or a machine without root can point the build at a local sysroot:
#
#   CORAL_LINUX_SYSROOT=$HOME/.local/coral-sysroot/root ./scripts/build-linux.sh
#
# The sysroot's usr/include, usr/lib/<triplet> and pkgconfig directories are then used for the
# configure, build and link. scripts/linux-deps.sh can download and extract a Debian/Ubuntu sysroot
# without root.
#
# Unknown arguments are passed to CMake, which is how a feature switch is set:
#
#   ./scripts/build-linux.sh -- -DCORAL_UI_FORCE_WAYLAND=ON
#
# Options:
#   --debug | --release     build configuration (default Release)
#   --no-tests              configure with -DCORAL_BUILD_TESTS=OFF
#   --no-bootstrap          never fetch dependencies
#   --no-native-check       do not stop on missing X11/Wayland development files
#   --native                also run the desktop-dependent native smokes (needs a controlled session)
#   --clean                 delete the build directory before configuring
#   --build-dir DIR         build directory (default out/linux-<arch>)
#   --jobs N                parallel build jobs (default: number of CPUs)
#   --package               stage the demos and write out/CoralUIDemo-linux-<arch>.tar.gz
#   --install-prefix DIR    run `cmake --install` into DIR after the tests
#   -h | --help             this text
# ==================================================================================================

set -euo pipefail

ROOT_DIR=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
ARCH=$(uname -m 2>/dev/null || printf 'unknown')
BUILD_TYPE=Release
BUILD_DIR="$ROOT_DIR/out/linux-$ARCH"
TESTS=ON
BOOTSTRAP=1
CLEAN=0
PACKAGE=0
NATIVE_CHECK=1
NATIVE_TESTS=0
INSTALL_PREFIX=""
JOBS=""
CMAKE_ARGS=()

say() { printf '%s\n' "$*"; }
die() { printf 'error: %s\n' "$*" >&2; exit 1; }

usage() {
  sed -n '2,42p' "$0" | sed 's/^# \{0,1\}//'
  exit 0
}

default_jobs() {
  if command -v nproc >/dev/null 2>&1; then
    nproc
  else
    getconf _NPROCESSORS_ONLN 2>/dev/null || printf '4\n'
  fi
}

while [ $# -gt 0 ]; do
  case "$1" in
    --debug) BUILD_TYPE=Debug ;;
    --release) BUILD_TYPE=Release ;;
    --no-tests) TESTS=OFF ;;
    --no-bootstrap) BOOTSTRAP=0 ;;
    --no-native-check) NATIVE_CHECK=0 ;;
    --native) NATIVE_TESTS=1 ;;
    --clean) CLEAN=1 ;;
    --package) PACKAGE=1 ;;
    --build-dir)
      [ $# -ge 2 ] || die "--build-dir needs a path"
      BUILD_DIR=$2
      shift
      ;;
    --jobs)
      [ $# -ge 2 ] || die "--jobs needs a count"
      JOBS=$2
      shift
      ;;
    --install-prefix)
      [ $# -ge 2 ] || die "--install-prefix needs a path"
      INSTALL_PREFIX=$2
      shift
      ;;
    -h|--help) usage ;;
    --)
      shift
      while [ $# -gt 0 ]; do
        CMAKE_ARGS+=("$1")
        shift
      done
      break
      ;;
    *)
      CMAKE_ARGS+=("$1")
      ;;
  esac
  shift
done

case "$BUILD_DIR" in
  /*) ;;
  *) BUILD_DIR="$ROOT_DIR/$BUILD_DIR" ;;
esac
[ -n "$JOBS" ] || JOBS=$(default_jobs)

# --------------------------------------------------------------------------------------------------
# Toolchain and native development files
# --------------------------------------------------------------------------------------------------
command -v cmake >/dev/null 2>&1 || die "cmake is required"
command -v c++ >/dev/null 2>&1 || command -v g++ >/dev/null 2>&1 ||
  die "a C++20 compiler is required (install build-essential or clang)"

# A sysroot created by scripts/linux-deps.sh is picked up automatically, so a fresh checkout needs
# one command even on a machine without system -dev packages.
if [ -z "${CORAL_LINUX_SYSROOT:-}" ] && [ -d "$ROOT_DIR/.deps/linux-sysroot/usr" ]; then
  CORAL_LINUX_SYSROOT="$ROOT_DIR/.deps/linux-sysroot"
  export CORAL_LINUX_SYSROOT
fi

# Prefer pkgconf from the sysroot when one was requested. It is a self-contained binary; the system
# may not have pkg-config even though it has the .pc files.
if [ -n "${CORAL_LINUX_SYSROOT:-}" ]; then
  SYSROOT=${CORAL_LINUX_SYSROOT%/}
  [ -d "$SYSROOT/usr" ] || die "CORAL_LINUX_SYSROOT=$SYSROOT has no usr/ directory"
  SYSROOT_TRIPLET="$ARCH-linux-gnu"
  SYSROOT_LIB="$SYSROOT/usr/lib/$SYSROOT_TRIPLET"
  [ -d "$SYSROOT_LIB" ] || SYSROOT_LIB="$SYSROOT/usr/lib"
  SYSROOT_PC="$SYSROOT/usr/lib/$SYSROOT_TRIPLET/pkgconfig:$SYSROOT/usr/lib/pkgconfig:$SYSROOT/usr/share/pkgconfig"
  if [ -x "$SYSROOT/usr/bin/pkg-config" ]; then
    export PATH="$SYSROOT/usr/bin:$PATH"
    export LD_LIBRARY_PATH="$SYSROOT_LIB${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
  fi
  # Keep the host packages visible too: the sysroot usually carries only the libraries the build
  # needs, while the base toolchain and X11 core come from the host.
  export PKG_CONFIG_LIBDIR="$SYSROOT_PC:/usr/lib/$SYSROOT_TRIPLET/pkgconfig:/usr/lib/pkgconfig:/usr/share/pkgconfig"
  export PKG_CONFIG_SYSROOT_DIR="$SYSROOT"
  export CMAKE_PREFIX_PATH="$SYSROOT/usr${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
  SYSROOT_INCLUDE="-I$SYSROOT/usr/include -I$SYSROOT/usr/include/$SYSROOT_TRIPLET"
  SYSROOT_LINK="-L$SYSROOT_LIB -Wl,-rpath,$SYSROOT_LIB"
else
  if ! command -v pkg-config >/dev/null 2>&1; then
    say "warning: pkg-config is not installed; Wayland, D-Bus and fontconfig backends will be disabled."
    say "         Install pkg-config, or set CORAL_LINUX_SYSROOT to a sysroot that carries it."
  fi
fi

if [ "$NATIVE_CHECK" = 1 ]; then
  missing_native=()
  if [ ! -f /usr/include/X11/Xlib.h ] && { [ -z "${CORAL_LINUX_SYSROOT:-}" ] ||
      [ ! -f "${CORAL_LINUX_SYSROOT%/}/usr/include/X11/Xlib.h" ]; }; then
    missing_native+=("libx11-dev")
  fi
  if [ -z "${CORAL_LINUX_SYSROOT:-}" ]; then
    if ! command -v pkg-config >/dev/null 2>&1; then
      missing_native+=("pkg-config")
    else
      for module in xkbcommon wayland-client wayland-egl dbus-1; do
        pkg-config --exists "$module" || missing_native+=("$module")
      done
    fi
  fi
  if [ ${#missing_native[@]} -gt 0 ]; then
    say "error: missing Linux development files: ${missing_native[*]}" >&2
    say "  Debian/Ubuntu:" >&2
    say "    sudo apt install build-essential cmake pkg-config libx11-dev libxfixes-dev \\" >&2
    say "      libxkbcommon-dev libwayland-dev wayland-protocols libegl1-mesa-dev \\" >&2
    say "      libgl1-mesa-dev libdbus-1-dev" >&2
    say "  Or create a rootless local sysroot:" >&2
    say "    ./scripts/linux-deps.sh --sysroot .deps/linux-sysroot" >&2
    say "    CORAL_LINUX_SYSROOT=.deps/linux-sysroot ./scripts/build-linux.sh" >&2
    say "  Pass --no-native-check to configure anyway (native window backends may be disabled)." >&2
    exit 1
  fi
fi

# --------------------------------------------------------------------------------------------------
# Dependencies declared in .gitmodules
# --------------------------------------------------------------------------------------------------
dependencies_missing() {
  [ -f "$ROOT_DIR/external/CoralCore/CMakeLists.txt" ] || return 0
  [ -f "$ROOT_DIR/external/CoralGraphics/CMakeLists.txt" ] || return 0
  [ -f "$ROOT_DIR/third_party/libz/coral/CMakeLists.txt" ] || return 0
  [ -f "$ROOT_DIR/third_party/libyuv/CMakeLists.txt" ] || return 0
  if [ "$TESTS" = ON ]; then
    [ -f "$ROOT_DIR/third_party/libgtest/coral/CMakeLists.txt" ] || return 0
  fi
  return 1
}

if dependencies_missing && [ "$BOOTSTRAP" = 1 ]; then
  say "Some dependencies declared in .gitmodules are missing; fetching them first."
  "$ROOT_DIR/scripts/bootstrap.sh"
elif dependencies_missing; then
  die "dependencies are missing and --no-bootstrap was given; run ./scripts/bootstrap.sh"
fi

# --------------------------------------------------------------------------------------------------
# Configure, build, test
# --------------------------------------------------------------------------------------------------
if [ "$CLEAN" = 1 ] && [ -d "$BUILD_DIR" ]; then
  say "Removing $BUILD_DIR"
  rm -rf "$BUILD_DIR"
fi

GENERATOR_ARGS=()
if command -v ninja >/dev/null 2>&1; then
  GENERATOR_ARGS=(-G Ninja)
fi

CONFIGURE_ARGS=(
  -S "$ROOT_DIR" -B "$BUILD_DIR"
  "${GENERATOR_ARGS[@]}"
  "-DCMAKE_BUILD_TYPE=$BUILD_TYPE"
  "-DCORAL_BUILD_TESTS=$TESTS"
)
if [ -n "${CORAL_LINUX_SYSROOT:-}" ]; then
  CONFIGURE_ARGS+=(
    "-DCMAKE_C_FLAGS=$SYSROOT_INCLUDE"
    "-DCMAKE_CXX_FLAGS=$SYSROOT_INCLUDE"
    "-DCMAKE_EXE_LINKER_FLAGS=$SYSROOT_LINK"
    "-DCMAKE_SHARED_LINKER_FLAGS=$SYSROOT_LINK"
  )
fi
CONFIGURE_ARGS+=("${CMAKE_ARGS[@]}")

say "Configuring CoralUI ($BUILD_TYPE, tests=$TESTS)"
cmake "${CONFIGURE_ARGS[@]}"

# Resolve the targets this repository actually defines on Linux. ui_native_ax_smoke is Cocoa-only and
# ui_multimonitor_smoke/crash_windows_smoke are Win32-only; the X11 smokes are absent when CMake did
# not find X11.
mapfile -t KNOWN_TARGETS < <(cmake --build "$BUILD_DIR" --target help 2>/dev/null |
  sed -n -e 's/^[. ]*\([A-Za-z0-9_.+-]*\):.*/\1/p' \
         -e 's/^\.\.\. \([A-Za-z0-9_.+-]*\)$/\1/p')
target_exists() {
  local candidate=$1 known
  for known in "${KNOWN_TARGETS[@]}"; do
    [ "$known" = "$candidate" ] && return 0
  done
  return 1
}

BUILD_TARGETS=()
for target in test_ui ui_native_smoke crash_posix_smoke \
    ui_demo ui_mvvm_demo ui_editor_header ui_declarative_gallery ui_dsl_gallery ui_dsl_bench \
    x11_clipboard_smoke x11_drag_smoke; do
  target_exists "$target" && BUILD_TARGETS+=("$target")
done
[ ${#BUILD_TARGETS[@]} -gt 0 ] || die "the configure produced none of the expected targets"

say "Building with $JOBS job(s): ${BUILD_TARGETS[*]}"
cmake --build "$BUILD_DIR" --parallel "$JOBS" --target "${BUILD_TARGETS[@]}"

if [ "$TESTS" = ON ]; then
  say "Running the CoralUI suites"
  # Only this repository's own tests and headless example checks. A standalone configure also adds
  # CoralCore/CoralGraphics' suites, which their own repositories already gate.
  TEST_FILTER='^(test_ui|test_ui_shared_device|crash_posix_smoke|example_)'
  if [ "$NATIVE_TESTS" = 1 ]; then
    # These open real windows or selection owners. They are meaningful on a desktop or under Xvfb,
    # but an arbitrary session can refuse a WM resize, deny an XEmbed dock or occlude the surface.
    TEST_FILTER='^(test_ui|test_ui_shared_device|ui_native_smoke|crash_posix_smoke|x11_clipboard_smoke|x11_drag_smoke|example_)'
  fi
  ctest --test-dir "$BUILD_DIR" -R "$TEST_FILTER" --output-on-failure
fi

if [ -n "$INSTALL_PREFIX" ]; then
  say "Installing the SDK into $INSTALL_PREFIX"
  cmake --install "$BUILD_DIR" --prefix "$INSTALL_PREFIX"
fi

if [ "$PACKAGE" = 1 ]; then
  PACKAGE_DIR="$BUILD_DIR/package"
  APP_DIR="$PACKAGE_DIR/CoralUIDemo"
  ARCHIVE="$ROOT_DIR/out/CoralUIDemo-linux-$ARCH.tar.gz"
  say "Staging the demo applications in $APP_DIR"
  mkdir -p "$ROOT_DIR/out"
  rm -rf "$APP_DIR"
  mkdir -p "$APP_DIR/bin" "$APP_DIR/share/coral"
  # The examples live below their generator-specific subdirectory. Ask CMake for the exact paths so
  # this works with both single- and multi-config generators.
  while IFS= read -r executable; do
    [ -n "$executable" ] || continue
    cp "$executable" "$APP_DIR/bin/"
  done < <(find "$BUILD_DIR" -type f \
      \( -name ui_demo -o -name ui_mvvm_demo -o -name ui_declarative_gallery -o -name ui_dsl_gallery \) \
      -perm -u+x 2>/dev/null)
  cp -R "$ROOT_DIR/examples/fonts" "$APP_DIR/share/coral/fonts"
  cp "$ROOT_DIR/VERSION" "$APP_DIR/share/coral/VERSION"
  cp "$ROOT_DIR/LICENSE" "$APP_DIR/share/coral/LICENSE"
  tar -C "$PACKAGE_DIR" -czf "$ARCHIVE" CoralUIDemo
  say "Wrote $ARCHIVE"
fi

say ""
say "Done. The build is in $BUILD_DIR"
