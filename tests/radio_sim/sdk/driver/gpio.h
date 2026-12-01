#pragma once
#include <stdint.h>
using esp_err_t = int;
enum { ESP_OK };
enum gpio_num_t { GPIO_NUM_22 = 22, GPIO_NUM_23 = 23 };
enum { GPIO_MODE_INPUT = 1, GPIO_MODE_OUTPUT = 2, GPIO_INTR_ANYEDGE = 3, GPIO_PULLDOWN_ENABLE = 1 };
struct gpio_config_t {
  uint64_t pin_bit_mask;
  int mode, pull_down_en, intr_type;
};
esp_err_t gpio_config(const gpio_config_t *);
esp_err_t gpio_install_isr_service(int);
esp_err_t gpio_isr_handler_add(gpio_num_t, void (*)(void *), void *);
int gpio_get_level(gpio_num_t);
esp_err_t gpio_set_level(gpio_num_t, int);
esp_err_t gpio_set_direction(gpio_num_t, int);
esp_err_t gpio_reset_pin(gpio_num_t);
