#pragma once

#include <stdint.h>

namespace ec {

enum class OperatingMode : uint8_t { Emulate = 0, Observe = 1, Tone = 2 };

OperatingMode loadOperatingMode();
void startModeConsole(OperatingMode mode, void (*requestRestart)());

}  // namespace ec
