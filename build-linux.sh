#!/bin/bash
# Builds the Linux package: dist/RuBi-Linux-<version>.tar.gz (the SteamVR driver, the headset part, install scripts).
#   FRAME_PACKAGE   SteamLinkPyrowave-Frame-<version>.tar.gz with layer v7.39 or newer (the "side by side" layout)
#   VK_INC          Vulkan headers with VK_KHR_video_encode_h265 (default: fetched into build/)
#   CXX             C++ compiler (default: zig, for a driver that runs on every distribution since glibc 2.27: pip install ziglang)
set -euo pipefail
cd "$(dirname "$0")"
VERSION="${VERSION:-$(cat VERSION)}"
: "${FRAME_PACKAGE:?set FRAME_PACKAGE to a SteamLinkPyrowave-Frame-<version>.tar.gz}"
CXX="${CXX:-python3 -m ziglang c++ -target x86_64-linux-gnu.2.27}"
if [ -z "${VK_INC:-}" ]; then
    [ -d build/vulkan-headers ] || git clone -q --depth 1 --branch v1.4.321 https://github.com/KhronosGroup/Vulkan-Headers.git build/vulkan-headers
    VK_INC=build/vulkan-headers/include
fi
N="RuBi-Linux-$VERSION"; OUT="dist/$N"
rm -rf "$OUT" "$OUT.tar.gz"; mkdir -p "$OUT/driver/rubi/bin/linux64" "$OUT/frame"
$CXX -std=c++17 -O2 -shared -fPIC -fvisibility=hidden -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-parameter \
    -DRUBI_VERSION="\"$VERSION\"" -I"$VK_INC" -Ipc/third_party/openvr pc/linux/rubi_linux.cpp \
    -o "$OUT/driver/rubi/bin/linux64/driver_rubi.so" -Wl,-z,nodelete -ldl -lpthread -s
cp pc/driver/driver.vrdrivermanifest "$OUT/driver/rubi/"
cp "$FRAME_PACKAGE" "$OUT/frame/"
cp installer/linux/*.sh installer/linux/README.txt "$OUT/"; cp LICENSE "$OUT/LICENSE.txt"
echo "$VERSION" > "$OUT/VERSION"
chmod +x "$OUT"/*.sh
tar -C dist --owner=0 --group=0 -czf "$OUT.tar.gz" "$N"; rm -rf "$OUT"
echo "built $OUT.tar.gz (headset part: $(basename "$FRAME_PACKAGE"))"
