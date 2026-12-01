#pragma once

#ifndef EC_OBSERVE_WIFI
#define EC_OBSERVE_WIFI 0
#endif

#if EC_OBSERVE_WIFI
#include "packet.h"

namespace ec {
namespace observe_wifi {

enum class PlaybackStatus : uint8_t { Unavailable, AccessoryOff, Stopped, Starting, Playing, Paused };
using PlaybackRequest = void (*)(bool play);

void start(PlaybackRequest request = nullptr);
void publishPlayback(PlaybackStatus status);
void record(const Packet &packet, int64_t startedAt, bool transmitted);

}  // namespace observe_wifi
}  // namespace ec
#endif
