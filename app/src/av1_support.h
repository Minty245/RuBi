// RuBi app - can this PC's graphics card encode AV1? Asks NVIDIA's encoder itself, the same way the driver does.
// SPDX-License-Identifier: MIT
#pragma once

namespace rubi {
enum class Av1 { Unknown = -1, No = 0, Yes = 1, OldDriver = 2 };   // Unknown: not asked yet, or no clear answer

// Takes a moment and may wake a laptop's graphics card: call it once, on its own thread. Windows only.
Av1 av1_support();
}
