#pragma once

#include "observe_wifi.h"

#if EC_OBSERVE_WIFI
#include "driver/i2s.h"

namespace ec {
namespace test_tone {

esp_err_t start(i2s_port_t port, const i2s_pin_config_t &pins, void (*wakeBus)());
bool ready();
void setPlaying(bool play);

}  // namespace test_tone
}  // namespace ec
#endif
