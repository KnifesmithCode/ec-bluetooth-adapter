#pragma once

#ifndef EC_OBSERVE_WIFI
#define EC_OBSERVE_WIFI 0
#endif

#if EC_OBSERVE_WIFI
#include "packet.h"

namespace ec {
namespace observe_wifi {

void start();
void record(const ReceivedFrame &frame);

}  // namespace observe_wifi
}  // namespace ec
#endif
