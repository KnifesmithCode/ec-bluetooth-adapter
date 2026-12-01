#pragma once
#include "gpio.h"
enum rmt_channel_t { RMT_CHANNEL_0 };
struct rmt_config_t { gpio_num_t pin; rmt_channel_t channel; int clk_div; };
struct rmt_item32_t { int level0, duration0, level1, duration1; };
#define RMT_DEFAULT_CONFIG_TX(pin, channel) {pin, channel, 80}
esp_err_t rmt_config(const rmt_config_t *);
esp_err_t rmt_driver_install(rmt_channel_t, unsigned, int);
esp_err_t rmt_write_items(rmt_channel_t, const rmt_item32_t *, int, bool);
esp_err_t rmt_wait_tx_done(rmt_channel_t, unsigned);
esp_err_t rmt_tx_stop(rmt_channel_t);
