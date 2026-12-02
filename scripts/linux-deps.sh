#!/usr/bin/env bash
# ==================================================================================================
# CoralUI Linux development sysroot
# ==================================================================================================
# Download the Linux development packages CoralUI's native backends need and extract them into a
# project-local sysroot. This is the rootless alternative to `sudo apt install` on Debian/Ubuntu:
# the build links against the extracted headers and libraries, and the host runtime libraries remain
# available in the dynamic loader path.
#
#   ./scripts/linux-deps.sh                       # into .deps/linux-sysroot
#   ./scripts/linux-deps.sh --sysroot /tmp/sys    # into an explicit directory
#   ./scripts/linux-deps.sh --check               # only validate an existing sysroot
#
# A normal desktop already has these packages; use it only on a minimal container, a CI image or a
# machine where installing system packages is not possible. On a non-Debian distribution install the
# equivalent -dev packages with the distribution's package manager instead.
#
# Usage:
#   ./scripts/linux-deps.sh [--sysroot DIR] [--check] [--jobs N]
# ==================================================================================================

set -euo pipefail

ROOT_DIR=$(CDPATH= cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
SYSROOT="$ROOT_DIR/.deps/linux-sysroot"
CHECK=0
CACHE_DIR=""

say() { printf '%s\n' "$*"; }
die() { printf 'error: %s\n' "$*" >&2; exit 1; }

while [ $# -gt 0 ]; do
  case "$1" in
    --sysroot)
      [ $# -ge 2 ] || die "--sysroot needs a path"
      SYSROOT=$2
      shift
      ;;
    --check) CHECK=1 ;;
    --jobs)
      [ $# -ge 2 ] || die "--jobs needs a count"
      shift
      ;;
    -h|--help)
      sed -n '2,20p' "$0" | sed 's/^# \{0,1\}//'
      exit 0
      ;;
    *) die "unknown argument: $1" ;;
  esac
  shift
done
SYSROOT=${SYSROOT%/}
CACHE_DIR="$(dirname -- "$SYSROOT")/debs"

# The packages are deliberately explicit instead of resolved through apt: `apt-get download` does not
# install dependencies, and naming them keeps the sysroot small and the result reproducible.
PACKAGES=(
  # pkg-config itself; the host may not have it even when the .pc files are present.
  pkgconf pkgconf-bin libpkgconf3
  # X11 core, XFixes and their protocol headers.
  libx11-6 libx11-dev x11proto-dev libxau6 libxau-dev libxdmcp6 libxdmcp-dev xtrans-dev
  libxcb1 libxcb1-dev libxfixes3 libxfixes-dev
  # Xrandr supplies the refresh rate used when X11 PresentNotifyMSC is unavailable.
  libxext6 libxext-dev libxrender1 libxrender-dev libxrandr2 libxrandr-dev
  # Wayland client, EGL frontend, protocol compiler and protocol XML.
  libwayland-client0 libwayland-cursor0 libwayland-egl1 libwayland-server0 libwayland-dev
  libwayland-bin wayland-protocols
  # Keyboard translation, D-Bus and the EGL/GL development files.
  libxkbcommon0 libxkbcommon-dev libdbus-1-3 libdbus-1-dev
  libsystemd0 libsystemd-dev
  libegl1 libegl-dev libgl1 libgl-dev libglx0 libglx-dev
  # wayland-client.pc lists libffi as a private dependency.
  libffi8 libffi-dev
)

is_debian() {
  [ -r /etc/os-release ] && grep -qiE '^(ID|ID_LIKE)=.*(debian|ubuntu)' /etc/os-release
}

check_sysroot() {
  local missing=0
  for probe in \
      usr/include/X11/Xlib.h \
      usr/include/X11/extensions/Xfixes.h \
      usr/include/wayland-client.h \
      usr/include/xkbcommon/xkbcommon.h \
      usr/include/dbus-1.0/dbus/dbus.h \
      usr/bin/pkg-config \
      usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml; do
    if [ ! -e "$SYSROOT/$probe" ]; then
      say "missing $SYSROOT/$probe"
      missing=1
    fi
  done
  local triplet libdir
  triplet=$(uname -m)-linux-gnu
  libdir="$SYSROOT/usr/lib/$triplet"
  [ -d "$libdir" ] || libdir="$SYSROOT/usr/lib"
  for probe in libX11.so libXfixes.so libwayland-client.so libwayland-egl.so \
      libxkbcommon.so libdbus-1.so libEGL.so libGL.so; do
    if [ ! -e "$libdir/$probe" ]; then
      say "missing $libdir/$probe"
      missing=1
    fi
  done
  return "$missing"
}

if [ "$CHECK" = 1 ]; then
  if check_sysroot; then
    say "Linux sysroot is ready: $SYSROOT"
    exit 0
  fi
  exit 1
fi

[ -d "$SYSROOT/usr" ] || mkdir -p "$SYSROOT"
[ -d "$CACHE_DIR" ] || mkdir -p "$CACHE_DIR"

if ! command -v apt-get >/dev/null 2>&1 || ! command -v dpkg-deb >/dev/null 2>&1; then
  say "error: this helper needs apt-get and dpkg-deb (Debian/Ubuntu)." >&2
  say "Install the equivalent packages with your distribution's package manager, then point" >&2
  say "CORAL_LINUX_SYSROOT at a prefix that contains them." >&2
  exit 1
fi

# apt-get download does not need root, but it does need the package index. A container that has never
# run apt update still has the image's lists, which is usually enough; tell the user what to do when it
# is not.
say "Downloading ${#PACKAGES[@]} packages into $CACHE_DIR"
cd "$CACHE_DIR"
failed=()
for package in "${PACKAGES[@]}"; do
  # A cached .deb for the current candidate is reused. `apt-get download` is quiet about overwriting,
  # so remove the old candidate first.
  if ! apt-get download "$package" >/dev/null 2>&1; then
    failed+=("$package")
  fi
done

if [ ${#failed[@]} -gt 0 ]; then
  say "warning: these packages could not be downloaded: ${failed[*]}" >&2
  say "         Run 'sudo apt update' (or check the network) and rerun." >&2
fi

say "Extracting into $SYSROOT"
for archive in "$CACHE_DIR"/*.deb; do
  [ -e "$archive" ] || continue
  dpkg-deb -x "$archive" "$SYSROOT"
done

if ! check_sysroot; then
  die "the sysroot is incomplete; see the missing files above"
fi

cat > "$SYSROOT/coral-sysroot.env" <<EOF
# Source this file (or pass CORAL_LINUX_SYSROOT) before configuring CoralUI.
CORAL_LINUX_SYSROOT=$SYSROOT
PKG_CONFIG_LIBDIR=$SYSROOT/usr/lib/$(uname -m)-linux-gnu/pkgconfig:$SYSROOT/usr/lib/pkgconfig:$SYSROOT/usr/share/pkgconfig
PKG_CONFIG_SYSROOT_DIR=$SYSROOT
PATH=$SYSROOT/usr/bin:\$PATH
EOF

say ""
say "Linux sysroot is ready: $SYSROOT"
say "  CORAL_LINUX_SYSROOT=$SYSROOT ./scripts/build-linux.sh"
