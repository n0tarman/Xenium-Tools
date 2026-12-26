#!/usr/bin/env bash
# Builds Xenium-Tools for the Original Xbox. Outputs bin/default.xbe
#
# The dependencies are fetched at pinned commits into a cache directory, and everything is compiled there. The only
# thing written to the repo is bin/. The first run also builds nxdk, later runs only rebuild what changed.
set -euo pipefail

NXDK_URL=https://github.com/XboxDev/nxdk.git
NXDK_COMMIT=ed21e83da43b8b8da14a9a78cf2528d9b5df86a7
CIMGUI_URL=https://github.com/cimgui/cimgui.git
CIMGUI_COMMIT=eb0649acf3a37d0d072d6b76fa51f9d851a04f33
PBGL_URL=https://github.com/Ryzee119/pbgl.git
PBGL_COMMIT=fb8a978730b55198ba0b81f8b7a43ec767b41d43

REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
CACHE=${XENIUM_BUILD_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/xenium-tools}
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}

usage() {
    cat <<EOF
Usage: ./build.sh [--clean | --clean-all | --help]

  (no option)   Build bin/default.xbe
  --clean       Recompile Xenium-Tools from scratch, keeping the dependencies
  --clean-all   Also download and rebuild the dependencies (nxdk, cimgui, pbgl)

Environment:
  XENIUM_BUILD_DIR  Cache directory, no spaces allowed (now: $CACHE)
  JOBS              Parallel compile jobs (now: $JOBS)
EOF
}

log() { printf '\n==> %s\n' "$*"; }
die() { printf 'error: %s\n' "$*" >&2; exit 1; }

clean=
case "${1:-}" in
    '') ;;
    --clean) clean=app ;;
    --clean-all) clean=all ;;
    -h | --help) usage; exit 0 ;;
    *) usage >&2; exit 1 ;;
esac
[ $# -le 1 ] || { usage >&2; exit 1; }

missing=()
for tool in git make cmake clang lld llvm-ar llvm-lib llvm-ranlib flex bison gcc g++ pkg-config; do
    command -v "$tool" >/dev/null || missing+=("$tool")
done
if [ ${#missing[@]} -gt 0 ]; then
    die "missing tools: ${missing[*]}
On Debian/Ubuntu: sudo apt install build-essential git cmake clang lld llvm flex bison pkg-config"
fi

case "$CACHE" in
    *[[:space:]]*) die "cache path contains spaces, which nxdk can't handle: $CACHE" ;;
    /*) ;;
    *) die "cache path must be absolute: $CACHE" ;;
esac

DEPS=$CACHE/deps
STAGE=$CACHE/stage
BUILD=$CACHE/build

# Only ever delete our own subdirectories, as XENIUM_BUILD_DIR could point anywhere
if [ -n "$clean" ]; then rm -rf "$STAGE" "$BUILD"; fi
if [ "$clean" = all ]; then rm -rf "$DEPS"; fi
mkdir -p "$DEPS"

# fetch <name> <url> <commit>
# The stamp is written last, so an interrupted download starts over on the next run.
fetch() {
    local dir=$DEPS/$1 stamp=$DEPS/$1.fetched
    if [ "$(cat "$stamp" 2>/dev/null)" = "$3" ]; then return; fi
    log "Fetching $1 ($3)"
    rm -rf "$dir" "$stamp" "$DEPS/$1.built"
    git clone --no-checkout "$2" "$dir"
    git -C "$dir" checkout --quiet --detach "$3"
    git -C "$dir" submodule update --init --recursive --jobs 8
    echo "$3" >"$stamp"
}

fetch nxdk "$NXDK_URL" "$NXDK_COMMIT"
fetch cimgui "$CIMGUI_URL" "$CIMGUI_COMMIT"
fetch pbgl "$PBGL_URL" "$PBGL_COMMIT"

# Same as nxdk's bin/activate, without starting a subshell
export NXDK_DIR=$DEPS/nxdk
export PATH=$NXDK_DIR/bin:$PATH

if [ "$(cat "$DEPS/nxdk.built" 2>/dev/null)" != "$NXDK_COMMIT" ]; then
    log "Building nxdk (first run only, log: $CACHE/nxdk.log)"
    if ! { make -C "$NXDK_DIR" -j"$JOBS" NXDK_ONLY=y && make -C "$NXDK_DIR" -j"$JOBS" tools; } >"$CACHE/nxdk.log" 2>&1; then
        tail -n 40 "$CACHE/nxdk.log" >&2
        die "nxdk build failed, full log: $CACHE/nxdk.log"
    fi
    echo "$NXDK_COMMIT" >"$DEPS/nxdk.built"
fi

# Source tree for CMake: links to the repo's sources, with the dependencies where CMakeLists.txt expects them.
# XeniumTools/ is a real directory because the build writes default.xbe there.
rm -rf "$STAGE"
mkdir -p "$STAGE/lib" "$STAGE/XeniumTools"
ln -s "$REPO"/CMakeLists.txt "$REPO"/*.c "$REPO"/*.h "$REPO"/glue "$STAGE/"
for dir in "$REPO"/lib/*/; do
    name=$(basename "$dir")
    case "$name" in nxdk | cimgui | pbgl) ;; *) ln -s "$REPO/lib/$name" "$STAGE/lib/$name" ;; esac
done
ln -s "$DEPS/nxdk" "$DEPS/cimgui" "$DEPS/pbgl" "$STAGE/lib/"

log "Building Xenium-Tools"
cmake -S "$STAGE" -B "$BUILD" -DCMAKE_TOOLCHAIN_FILE="$NXDK_DIR/share/toolchain-nxdk.cmake"
# cxbe_convert builds the exe and converts it to an xbe. The default target would also pack an iso.
cmake --build "$BUILD" --parallel "$JOBS" --target cxbe_convert

[ -s "$STAGE/XeniumTools/default.xbe" ] || die "the build did not produce default.xbe"
mkdir -p "$REPO/bin"
cp "$STAGE/XeniumTools/default.xbe" "$REPO/bin/"

log "Done"
ls -lh "$REPO/bin/default.xbe"
