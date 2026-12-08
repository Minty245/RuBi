#!/bin/bash
# Steam Link Full Colour - build the app's dependencies (FreeType + RmlUi with MinGW) into one folder. Used by the
# GitHub workflow; works the same locally on Ubuntu 24.04 with mingw-w64, cmake and ninja installed.
#
#   scripts/ci-deps.sh ~/deps   ->  ~/deps/win, for RMLUI_PREFIX
#
# Versions are pinned so builds are repeatable (the same ones Steam Link Pyrowave's app uses); the workflow's cache
# key is this file's hash.
set -euo pipefail
D="${1:?usage: ci-deps.sh <folder>}"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FREETYPE_TAG=VER-2-13-3
RMLUI_TAG=6.1
mkdir -p "$D"
D="$(cd "$D" && pwd)"
TC="$ROOT/cmake/x86_64-w64-mingw32.cmake"

echo "== FreeType $FREETYPE_TAG (MinGW)"
rm -rf "$D/src-freetype" "$D/b-freetype"
git clone -q --depth 1 --branch "$FREETYPE_TAG" https://gitlab.freedesktop.org/freetype/freetype.git "$D/src-freetype"
cmake -S "$D/src-freetype" -B "$D/b-freetype" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$TC" \
  -DCMAKE_INSTALL_PREFIX="$D/win" -DBUILD_SHARED_LIBS=OFF -DFT_DISABLE_ZLIB=ON -DFT_DISABLE_BZIP2=ON \
  -DFT_DISABLE_PNG=ON -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BROTLI=ON >/dev/null
ninja -C "$D/b-freetype" install >/dev/null

echo "== RmlUi $RMLUI_TAG (MinGW)"
rm -rf "$D/src-rmlui" "$D/b-rmlui"
git clone -q --depth 1 --branch "$RMLUI_TAG" https://github.com/mikke89/RmlUi.git "$D/src-rmlui"
cmake -S "$D/src-rmlui" -B "$D/b-rmlui" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$TC" \
  -DCMAKE_INSTALL_PREFIX="$D/win" -DCMAKE_FIND_ROOT_PATH="$D/win" -DBUILD_SHARED_LIBS=OFF -DRMLUI_SAMPLES=OFF \
  -DBUILD_TESTING=OFF >/dev/null
ninja -C "$D/b-rmlui" install >/dev/null

rm -rf "$D/src-freetype" "$D/b-freetype" "$D/src-rmlui" "$D/b-rmlui"
echo "dependencies ready in $D"
