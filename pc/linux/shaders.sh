#!/bin/bash
# Rebuilds the SPIR-V header the driver embeds (glslangValidator). The header is in the repo, so a build doesn't need this.
set -euo pipefail
cd "$(dirname "$0")"
glslangValidator -V --target-env vulkan1.1 --vn rubi_pack_spv pack.comp -o pack_spv.h | grep -v "^pack.comp$" || true
