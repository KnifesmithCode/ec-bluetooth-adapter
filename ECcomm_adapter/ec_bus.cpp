#include "ec_bus.h"

#include "esp_intr_alloc.h"
#include "esp_timer.h"
#include "soc/gpio_struct.h"

namespace ec {
namespace {

constexpr int64_t wakeEvent = -1;  // A task wakeup has no GPIO timestamp.

}  // namespace

esp_err_t Bus::begin(bool enableTx) {
  edges_ = xQueueCreateStatic(queueLength, sizeof(Edge), queueStorage_, &queueControl_);

  // The transceiver's transmit input is active high. Keep it inactive while
  // starting the bus and leave the pin in this state for observe-only mode.
  gpio_config_t idleTx = {};
  idleTx.pin_bit_mask = uint64_t(1) << txPin;
  idleTx.mode = GPIO_MODE_INPUT;
  idleTx.pull_down_en = GPIO_PULLDOWN_ENABLE;
  esp_err_t result = gpio_config(&idleTx);
  if (result != ESP_OK) {
    return result;
  }
  if (enableTx) {
    gpio_set_level(txPin, 0);
    rmt_config_t tx = RMT_DEFAULT_CONFIG_TX(txPin, txChannel);
    tx.clk_div = 80;  // 80 MHz APB clock to one microsecond per RMT tick.
    result = rmt_config(&tx);
    if (result == ESP_OK) {
      result = rmt_driver_install(txChannel, 0, ESP_INTR_FLAG_IRAM);
    }
    if (result != ESP_OK) {
      return result;
    }
    transmitterEnabled_ = true;
  }

  gpio_config_t rx = {};
  rx.pin_bit_mask = uint64_t(1) << rxPin;
  rx.mode = GPIO_MODE_INPUT;
  rx.intr_type = GPIO_INTR_ANYEDGE;
  result = gpio_config(&rx);
  if (result == ESP_OK) {
    result = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
  }
  if (result != ESP_OK) {
    return result;
  }
  decoder_.reset({esp_timer_get_time(), gpio_get_level(rxPin) != 0});
  return gpio_isr_handler_add(rxPin, captureEdge, this);
}

void IRAM_ATTR Bus::captureEdge(void *context) {
  auto &bus = *static_cast<Bus *>(context);
  // GPIO22 lives in the low register. Keep the whole capture path in IRAM.
  const Edge edge = {esp_timer_get_time(), bool(GPIO.in & (uint32_t(1) << rxPin))};
  BaseType_t taskWoken = pdFALSE;
  if (xQueueSendFromISR(bus.edges_, &edge, &taskWoken) != pdTRUE) {
    portENTER_CRITICAL_ISR(&bus.overflowLock_);
    bus.overflow_ = true;
    portEXIT_CRITICAL_ISR(&bus.overflowLock_);
  }
  if (taskWoken) {
    portYIELD_FROM_ISR();
  }
}

bool Bus::recoverOverflow() {
  portENTER_CRITICAL(&overflowLock_);
  const bool lost = overflow_;
  overflow_ = false;
  portEXIT_CRITICAL(&overflowLock_);
  if (lost) {
    xQueueReset(edges_);
    decoder_.reset({esp_timer_get_time(), gpio_get_level(rxPin) != 0});
  }
  return lost;
}

void Bus::wake() {
  const Edge wake = {wakeEvent, false};
  // If the queue is full, the consumer is already awake.
  xQueueSendToFront(edges_, &wake, 0);
}

bool Bus::waitForEvent(int64_t deadline, ReceivedFrame &frame) {
  if (decoder_.deadline() < deadline) {
    deadline = decoder_.deadline();
  }
  const int64_t remaining = deadline - esp_timer_get_time();
  TickType_t timeout = portMAX_DELAY;
  if (deadline != noDeadline) {
    timeout = remaining > 0 ? (remaining + portTICK_PERIOD_MS * 1000 - 1) /
                                   (portTICK_PERIOD_MS * 1000) : 0;
  }

  Edge edge;
  bool receivedEdge = xQueueReceive(edges_, &edge, timeout) == pdTRUE;
  const int64_t now = esp_timer_get_time();
  if (!receivedEdge) {
    // An edge may have woken the task just as the deadline expired.
    receivedEdge = xQueueReceive(edges_, &edge, 0) == pdTRUE;
  }
  if (recoverOverflow()) {
    return false;
  }
  if (receivedEdge && edge.at == wakeEvent) {
    return false;
  }
  const bool complete = receivedEdge ? decoder_.accept(edge, frame)
                                     : decoder_.finishIfIdle(now, frame);
  // RX stays armed during TX. Ignore frames that began during our own
  // waveform, including its echo through the single-wire transceiver.
  if (!complete || (lastTxStartedAt_ != 0 && frame.startedAt >= lastTxStartedAt_ &&
                    frame.startedAt < lastTxCompletedAt_)) {
    return false;
  }
  if (frameObserver_) {
    frameObserver_(frame.packet, frame.startedAt, false);
  }
  return true;
}

int64_t Bus::transmitAt() const {
  if (!transmitterEnabled_ || decoder_.lineHigh() || gpio_get_level(rxPin)) {
    return noDeadline;
  }
  const int64_t lastActivity = decoder_.lastEdgeAt() > lastTxCompletedAt_
                                   ? decoder_.lastEdgeAt() : lastTxCompletedAt_;
  return lastActivity + quietUs;
}

Bus::SendResult Bus::send(const Packet &packet) {
  if (!transmitterEnabled_) {
    return SendResult::Failed;
  }
  rmt_item32_t waveform[maxFrameBits] = {};
  const uint8_t count = packet.bitCount + 2;
  for (uint8_t i = 0; i < count; ++i) {
    const uint16_t pulse = packet.wireBit(i) ? onePulseUs : zeroPulseUs;
    waveform[i].level0 = 1;
    waveform[i].duration0 = pulse;
    waveform[i].level1 = 0;
    waveform[i].duration1 = bitPeriodUs - pulse;
  }

  const int64_t now = esp_timer_get_time();
  if (uxQueueMessagesWaiting(edges_) || now < transmitAt()) {
    return SendResult::Deferred;
  }

  lastTxStartedAt_ = now;
  // The entire waveform fits in one RMT block. Its completion interrupt
  // releases the task, while the GPIO ISR continues to queue edges.
  if (rmt_write_items(txChannel, waveform, count, false) != ESP_OK ||
      rmt_wait_tx_done(txChannel, pdMS_TO_TICKS(50)) != ESP_OK) {
    rmt_tx_stop(txChannel);
    gpio_reset_pin(txPin);
    gpio_set_level(txPin, 0);
    gpio_set_direction(txPin, GPIO_MODE_OUTPUT);
    transmitterEnabled_ = false;
    lastTxCompletedAt_ = esp_timer_get_time();
    return SendResult::Failed;
  }
  lastTxCompletedAt_ = esp_timer_get_time();
  if (frameObserver_) {
    frameObserver_(packet, lastTxStartedAt_, true);
  }
  return SendResult::Sent;
}

}  // namespace ec
