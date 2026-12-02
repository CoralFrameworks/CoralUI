#!/usr/bin/env sh
# ==================================================================================================
# CoralUI dependency bootstrap
# ==================================================================================================
# Materialize every repository declared in .gitmodules. A standalone CoralUI checkout does not carry
# CoralCore, CoralGraphics or the shared third-party tree; this tool reads the URLs from .gitmodules
# and:
#
#   * clones a missing repository from its default remote branch into external/ or third_party/,
#   * updates an existing clone with a fast-forward pull, switching a detached submodule checkout
#     back to the remote default branch,
#   * initializes the nested repositories a dependency records as gitlinks (Minilog for CoralCore,
#     zlib for libz, and GoogleTest for libgtest).
#
# The script is idempotent: rerunning it updates what is already there and stops instead of
# discarding local changes. scripts/build-linux.sh calls it automatically when a dependency is missing.
#
# Usage:
#   ./scripts/bootstrap.sh            # clone or update everything
#   ./scripts/bootstrap.sh --check    # report what is missing without touching the network
#   ./scripts/bootstrap.sh --offline  # only clone what is absent; never fetch/pull
# ==================================================================================================

set -eu

ROOT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
GITMODULES="$ROOT_DIR/.gitmodules"

MODE=update
case "${1:-}" in
  --check) MODE=check ;;
  --offline) MODE=offline ;;
  -h|--help)
    sed -n '2,22p' "$0" | sed 's/^# \{0,1\}//'
    exit 0
    ;;
  "")
    ;;
  *)
    printf 'error: unknown argument: %s\n' "$1" >&2
    exit 2
    ;;
esac

say() { printf '%s\n' "$*"; }
die() { printf 'error: %s\n' "$*" >&2; exit 1; }

[ -f "$GITMODULES" ] || die "no .gitmodules in $ROOT_DIR"
command -v git >/dev/null 2>&1 || die "git is required"

cd "$ROOT_DIR"

# A checked-out submodule stores .git as a file rather than a directory, so test for any entry.
is_git_checkout() {
  [ -e "$1/.git" ]
}

# The paths and a sentinel file that proves a checkout is usable, not merely an empty directory left
# behind by an interrupted clone.
dependency_ready() {
  case "$1" in
    external/CoralCore) [ -f "external/CoralCore/CMakeLists.txt" ] ;;
    external/CoralGraphics) [ -f "external/CoralGraphics/CMakeLists.txt" ] ;;
    third_party/libz) [ -f "third_party/libz/coral/CMakeLists.txt" ] ;;
    third_party/libyuv) [ -f "third_party/libyuv/CMakeLists.txt" ] ;;
    third_party/libgtest) [ -f "third_party/libgtest/coral/CMakeLists.txt" ] ;;
    *) [ -e "$1" ] ;;
  esac
}

read_submodules() {
  git config -f "$GITMODULES" --get-regexp '^submodule\..*\.path$' ||
    die "no submodules are declared in $GITMODULES"
}

if [ "$MODE" = check ]; then
  missing=0
  printf '%s\n' "$(read_submodules)" | while IFS=' ' read -r key path; do
    [ -n "$key" ] || continue
    if dependency_ready "$path"; then
      say "ok      $path"
    else
      say "missing $path"
      missing=1
    fi
    # `missing` is set in this subshell; the final check below uses the command not the variable.
  done
  if printf '%s\n' "$(read_submodules)" | while IFS=' ' read -r key path; do
      [ -n "$key" ] || continue
      dependency_ready "$path" || exit 1
    done; then
    say "Dependencies are ready."
    exit 0
  fi
  say ""
  say "Run ./scripts/bootstrap.sh to fetch the missing repositories."
  exit 1
fi

clone_repo() {
  path=$1
  url=$2
  say "Cloning $url"
  say "     -> $path"
  mkdir -p "$(dirname -- "$path")"
  # A failed clone (or an interrupted one) must not be mistaken for a usable checkout on the next
  # run, so the partial directory is removed instead of being left behind.
  if ! git clone "$url" "$path"; then
    rm -rf "$path"
    die "cloning $url failed; check the network and rerun"
  fi
}

update_repo() {
  path=$1
  url=$2

  if is_git_checkout "$path"; then
    if [ "$MODE" = update ]; then
      say "Updating $path"
      git -C "$path" fetch --prune origin

      branch=$(git -C "$path" symbolic-ref --quiet --short HEAD 2>/dev/null || true)
      if [ -z "$branch" ]; then
        # A plain `git submodule update` leaves the submodule on a detached commit. Follow the
        # remote default branch instead, which is what this tool is for.
        git -C "$path" remote set-head origin --auto >/dev/null 2>&1 || true
        default_ref=$(git -C "$path" symbolic-ref --quiet --short refs/remotes/origin/HEAD 2>/dev/null || true)
        [ -n "$default_ref" ] || die "cannot determine the default branch of $url for $path"
        branch=${default_ref#origin/}
        say "  detached HEAD; switching to the remote default branch $branch"
        git -C "$path" checkout "$branch"
      fi

      git -C "$path" pull --ff-only origin "$branch"
    else
      say "Keeping existing $path"
    fi
  elif [ -d "$path" ] && [ -z "$(ls -A "$path" 2>/dev/null || true)" ]; then
    # An interrupted checkout can leave the directory behind but empty; cloning into it is safe.
    clone_repo "$path" "$url"
  elif [ -e "$path" ]; then
    die "$path exists but is not a Git checkout; move it away and rerun"
  else
    clone_repo "$path" "$url"
  fi

  # Nested repositories: Minilog for CoralCore, zlib for libz and GoogleTest for libgtest. The
  # dependency repositories mark the copies the parent project provides with `update = none`, so this
  # recursive update fetches only what has to be there. CoralGraphics records its vendored tree as
  # plain files rather than gitlinks; this repository's third_party/ is the shared copy its build uses,
  # so there is nothing nested to fetch there.
  if ! git -C "$path" submodule update --init --recursive; then
    die "initializing the nested repositories of $path failed; check the network and rerun"
  fi
}

printf '%s\n' "$(read_submodules)" | while IFS=' ' read -r key path; do
  [ -n "$key" ] || continue

  # key is `submodule.<name>.path`; the matching URL uses the same name.
  name=${key#submodule.}
  name=${name%.path}
  url=$(git config -f "$GITMODULES" --get "submodule.$name.url") ||
    die "no URL for submodule $name"

  update_repo "$path" "$url"
done

# The clone loop runs in a subshell, so validate the result in this process where possible.
failed=0
printf '%s\n' "$(read_submodules)" | while IFS=' ' read -r key path; do
  [ -n "$key" ] || continue
  dependency_ready "$path" || exit 1
done || failed=1
[ "$failed" -eq 0 ] || die "a dependency is still incomplete; inspect the output above"

say ""
say "Dependencies are ready."
say "  ./scripts/build-linux.sh             # configure, build, test and package on Linux"
say "  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release"
say "  cmake --build build -j$(getconf _NPROCESSORS_ONLN 2>/dev/null || printf 4)"
say "  ctest --test-dir build --output-on-failure"
