#!/bin/sh
# Steam Link Full Colour: build the PC package (cross-compiled with MinGW-w64) into dist/.
#
#   RMLUI_PREFIX=~/deps/win ./build.sh
#
#   RMLUI_PREFIX    RmlUi + FreeType built for MinGW (scripts/ci-deps.sh), for the app
#   VERSION         package version (default: the VERSION file; the workflow sets it from the release tag)
#   FRAME_PACKAGE   a SteamLinkPyrowave-Frame-*.tar.gz to ship as the headset part (default: the Steam Link Pyrowave
#                   release named in HEADSET_VERSION, downloaded once into build/frame/)
# Needs: x86_64-w64-mingw32 g++ (posix threads for the app), cmake, ninja, zip, curl.
set -e
cd "$(dirname "$0")"
ROOT=$(pwd)
VERSION=${VERSION:-$(cat VERSION)}
: "${RMLUI_PREFIX:?set RMLUI_PREFIX to the MinGW RmlUi install (scripts/ci-deps.sh)}"
OUT=dist/SteamLinkFullColour-PC-$VERSION
rm -rf "$OUT" "$OUT.zip"

# SteamVR driver
mkdir -p "$OUT/driver/slfc/bin/win64"
x86_64-w64-mingw32-g++ -std=c++17 -O2 -shared -static -static-libgcc -static-libstdc++ \
    -Ipc/third_party/nvenc -Ipc/third_party/openvr -Wall -Wno-unknown-pragmas \
    -DSLFC_VERSION=\"$VERSION\" pc/driver/slfc.cpp -o "$OUT/driver/slfc/bin/win64/driver_slfc.dll" -luuid -lpsapi
cp pc/driver/driver.vrdrivermanifest "$OUT/driver/slfc/"

# App
cmake -S app -B build/app -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/x86_64-w64-mingw32.cmake" \
    -DCMAKE_FIND_ROOT_PATH="$RMLUI_PREFIX" -DRmlUi_DIR="$RMLUI_PREFIX/lib/cmake/RmlUi" >/dev/null
ninja -C build/app >/dev/null
A="$OUT/app/SteamLinkFullColour"
mkdir -p "$A/assets/fonts" "$A/licenses"
cp build/app/SteamLinkFullColour.exe "$A/"
x86_64-w64-mingw32-strip "$A/SteamLinkFullColour.exe"
cp app/assets/main.rml app/assets/app.rcss app/assets/logo.tga "$A/assets/"
cp app/assets/fonts/*.ttf app/assets/fonts/*.txt "$A/assets/fonts/"
cp app/third_party/rmlui_backends/LICENSE-RmlUi.txt app/third_party/licenses/*.txt "$A/licenses/"

# Headset part: Steam Link Pyrowave's Frame package, shipped unchanged
HV=$(cat HEADSET_VERSION)
if [ -z "$FRAME_PACKAGE" ]; then
    FRAME_PACKAGE=build/frame/SteamLinkPyrowave-Frame-$HV.tar.gz
    if [ ! -s "$FRAME_PACKAGE" ]; then
        mkdir -p build/frame
        curl -fsSL -o "$FRAME_PACKAGE.part" \
            "https://github.com/Minty245/Pyrowave-Steam-Link/releases/download/v$HV/SteamLinkPyrowave-Frame-$HV.tar.gz"
        mv "$FRAME_PACKAGE.part" "$FRAME_PACKAGE"
    fi
fi
case "$(basename "$FRAME_PACKAGE")" in
    SteamLinkPyrowave-Frame-*.tar.gz) ;;
    *) echo "FRAME_PACKAGE must be a SteamLinkPyrowave-Frame-<version>.tar.gz" >&2; exit 1 ;;
esac
tar -tzf "$FRAME_PACKAGE" | grep -q '/install.sh$' || { echo "$FRAME_PACKAGE has no install.sh" >&2; exit 1; }
mkdir -p "$OUT/frame"
cp "$FRAME_PACKAGE" "$OUT/frame/"
cp "$FRAME_PACKAGE" dist/   # also attached to the release on its own, for installing from the headset

# Scripts and texts
for f in Install.ps1 Uninstall.ps1 Install.cmd Uninstall.cmd Install-Frame.ps1 Install-Frame.cmd README.txt \
         settings.example.txt THIRD_PARTY_NOTICES.txt; do
    sed 's/\r*$/\r/' "installer/$f" > "$OUT/$f"   # CRLF for Windows
done
sed 's/\r*$/\r/' LICENSE > "$OUT/LICENSE.txt"
echo "$VERSION" > "$OUT/VERSION"
cp pc/third_party/openvr/OPENVR_LICENSE.txt "$OUT/"
(cd dist && zip -qr "SteamLinkFullColour-PC-$VERSION.zip" "SteamLinkFullColour-PC-$VERSION")
echo "built dist/SteamLinkFullColour-PC-$VERSION.zip (headset part: $(basename "$FRAME_PACKAGE"))"
