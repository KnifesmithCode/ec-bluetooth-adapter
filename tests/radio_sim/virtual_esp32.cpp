#include "virtual_esp32.h"

#include <algorithm>
#include <cstring>
#include <deque>
#include <map>
#include <stdexcept>
#include "Arduino.h"
#include "driver/rmt.h"
#include "esp_timer.h"
#include "freertos/queue.h"
#include "soc/gpio_struct.h"

GpioRegs GPIO;
TestSerial Serial;

namespace {

struct WireEdge {
  bool adapter;
  bool active;
};

constexpr int64_t tickUs = portTICK_PERIOD_MS * 1000;
constexpr int failure = -1;
int64_t clockUs;
std::multimap<int64_t, WireEdge> wire;
bool radioActive;
bool adapterActive;
int64_t lastRelease;
void (*rxInterrupt)(void *);
void *rxContext;
bool rxConfigured;
bool passiveTx;
bool rmtInstalled;
bool injectFailure;
int64_t txEndsAt;
unsigned attempts;
std::vector<sim::Transmission> sent;

std::deque<std::vector<unsigned char>> queue;
unsigned queueCapacity;
unsigned queueItemBytes;
unsigned lost;

void advance(int64_t until) {
  if (until < clockUs) throw std::logic_error("Simulation clock moved backwards");
  while (!wire.empty() && wire.begin()->first <= until) {
    clockUs = wire.begin()->first;
    const WireEdge edge = wire.begin()->second;
    wire.erase(wire.begin());
    const bool previous = radioActive || adapterActive;
    (edge.adapter ? adapterActive : radioActive) = edge.active;
    const bool active = radioActive || adapterActive;
    if (active != previous) {
      GPIO.in = active ? uint32_t(1) << GPIO_NUM_22 : 0;
      if (!active) lastRelease = clockUs;
      if (rxInterrupt) rxInterrupt(rxContext);
    }
  }
  clockUs = until;
}

void scheduleEdge(int64_t at, bool adapter, bool active) {
  if (at < clockUs) throw std::logic_error("Wire edge scheduled in the past");
  wire.emplace(at, WireEdge{adapter, active});
}

std::vector<unsigned char> copyQueueItem(const void *item) {
  const auto *bytes = static_cast<const unsigned char *>(item);
  return {bytes, bytes + queueItemBytes};
}

}  // namespace

namespace sim {

void reset() {
  clockUs = lastRelease = txEndsAt = 0;
  GPIO.in = 0;
  radioActive = adapterActive = rxConfigured = rmtInstalled = passiveTx = injectFailure = false;
  rxInterrupt = nullptr;
  rxContext = nullptr;
  attempts = lost = 0;
  wire.clear();
  queue.clear();
  sent.clear();
}

int64_t now() { return clockUs; }

int64_t radioFrame(int64_t start, const std::string &bits, Timing timing) {
  for (char bit : bits) {
    const int width = bit == '1' ? timing.oneUs : bit == '0' ? timing.zeroUs : 350;
    scheduleEdge(start, false, true);
    scheduleEdge(start + width, false, false);
    start += timing.bitUs;
  }
  return start;
}

void holdRadioLine(int64_t start, int64_t end) {
  scheduleEdge(start, false, true);
  scheduleEdge(end, false, false);
}

void advanceWithoutFirmware(int64_t until) { advance(until); }
void failNextTransmission() { injectFailure = true; }
bool txInactive() { return passiveTx; }
unsigned droppedEdges() { return lost; }
unsigned txAttempts() { return attempts; }
const std::vector<Transmission> &transmissions() { return sent; }

}  // namespace sim

int64_t esp_timer_get_time() { return clockUs; }

esp_err_t gpio_config(const gpio_config_t *config) {
  if (config->pin_bit_mask == (1ULL << GPIO_NUM_23)) {
    passiveTx = config->mode == GPIO_MODE_INPUT && config->pull_down_en == GPIO_PULLDOWN_ENABLE;
  } else if (config->pin_bit_mask == (1ULL << GPIO_NUM_22)) {
    rxConfigured = config->mode == GPIO_MODE_INPUT && config->intr_type == GPIO_INTR_ANYEDGE;
  }
  return ESP_OK;
}
esp_err_t gpio_install_isr_service(int) { return ESP_OK; }
esp_err_t gpio_isr_handler_add(gpio_num_t pin, void (*handler)(void *), void *context) {
  if (pin != GPIO_NUM_22 || !rxConfigured) return failure;
  rxInterrupt = handler;
  rxContext = context;
  return ESP_OK;
}
int gpio_get_level(gpio_num_t pin) { return (GPIO.in >> pin) & 1u; }
esp_err_t gpio_set_level(gpio_num_t pin, int level) {
  if (pin == GPIO_NUM_23) passiveTx = level == 0;
  return ESP_OK;
}
esp_err_t gpio_set_direction(gpio_num_t, int) { return ESP_OK; }
esp_err_t gpio_reset_pin(gpio_num_t) { return ESP_OK; }

esp_err_t rmt_config(const rmt_config_t *config) {
  if (config->pin != GPIO_NUM_23 || config->clk_div != 80) return failure;
  passiveTx = false;
  return ESP_OK;
}
esp_err_t rmt_driver_install(rmt_channel_t, unsigned, int) {
  rmtInstalled = true;
  return ESP_OK;
}
esp_err_t rmt_write_items(rmt_channel_t, const rmt_item32_t *items, int count, bool wait) {
  ++attempts;
  if (!rmtInstalled || wait) throw std::logic_error("Unexpected RMT use");
  if (injectFailure) {
    injectFailure = false;
    return failure;
  }
  int64_t at = clockUs;
  std::string bits;
  for (int i = 0; i < count; ++i) {
    const auto &item = items[i];
    if (item.level0 != 1 || item.level1 != 0 || item.duration0 + item.duration1 != 1000 ||
        (item.duration0 != 111 && item.duration0 != 667)) {
      throw std::runtime_error("Firmware emitted an invalid E&C symbol");
    }
    bits += item.duration0 == 667 ? '1' : '0';
    scheduleEdge(at, true, true);
    scheduleEdge(at + item.duration0, true, false);
    at += 1000;
  }
  sent.push_back({clockUs, at, clockUs - lastRelease, bits});
  txEndsAt = at;
  return ESP_OK;
}
esp_err_t rmt_wait_tx_done(rmt_channel_t, unsigned ticks) {
  const int64_t deadline = (clockUs / tickUs + ticks) * tickUs;
  advance(std::min(deadline, txEndsAt));
  return clockUs == txEndsAt ? ESP_OK : failure;
}
esp_err_t rmt_tx_stop(rmt_channel_t) { return ESP_OK; }

QueueHandle_t xQueueCreateStatic(unsigned capacity, unsigned itemBytes, unsigned char *, StaticQueue_t *) {
  queueCapacity = capacity;
  queueItemBytes = itemBytes;
  queue.clear();
  return &queue;
}
int xQueueSendFromISR(QueueHandle_t, const void *item, BaseType_t *woken) {
  if (queue.size() == queueCapacity) {
    ++lost;
    return pdFALSE;
  }
  queue.push_back(copyQueueItem(item));
  *woken = pdTRUE;
  return pdTRUE;
}
int xQueueSendToFront(QueueHandle_t, const void *item, TickType_t) {
  if (queue.size() == queueCapacity) return pdFALSE;
  queue.push_front(copyQueueItem(item));
  return pdTRUE;
}
int xQueueReceive(QueueHandle_t, void *item, TickType_t timeout) {
  const int64_t until = timeout == portMAX_DELAY ? INT64_MAX
    : timeout == 0 ? clockUs : (clockUs / tickUs + timeout) * tickUs;
  while (queue.empty() && !wire.empty() && wire.begin()->first <= until) {
    advance(wire.begin()->first);
  }
  if (queue.empty()) {
    if (until == INT64_MAX) throw std::logic_error("Firmware waited with no future bus activity");
    advance(until);
    return pdFALSE;
  }
  std::memcpy(item, queue.front().data(), queueItemBytes);
  queue.pop_front();
  return pdTRUE;
}
void xQueueReset(QueueHandle_t) { queue.clear(); }
unsigned uxQueueMessagesWaiting(QueueHandle_t) { return queue.size(); }
