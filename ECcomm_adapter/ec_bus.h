#pragma once

#include "driver/gpio.h"
#include "driver/rmt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "packet.h"

namespace ec {

class Bus {
public:
  enum class SendResult { Deferred, Sent, Failed };
  using FrameObserver = void (*)(const Packet &packet, int64_t startedAt, bool transmitted);

  static constexpr gpio_num_t rxPin = GPIO_NUM_22;
  static constexpr gpio_num_t txPin = GPIO_NUM_23;

  esp_err_t begin(bool enableTx);
  void setFrameObserver(FrameObserver observer) { frameObserver_ = observer; }
  void wake();
  bool waitForEvent(int64_t deadline, ReceivedFrame &frame);
  int64_t transmitAt() const;
  SendResult send(const Packet &packet);

private:
  static void captureEdge(void *context);
  bool recoverOverflow();

  static constexpr size_t queueLength = 128;
  static constexpr rmt_channel_t txChannel = RMT_CHANNEL_0;
  static constexpr int64_t quietUs = 15000;

  StaticQueue_t queueControl_;
  alignas(Edge) uint8_t queueStorage_[queueLength * sizeof(Edge)];
  QueueHandle_t edges_ = nullptr;
  FrameDecoder decoder_;
  portMUX_TYPE overflowLock_ = portMUX_INITIALIZER_UNLOCKED;
  bool overflow_ = false;
  bool transmitterEnabled_ = false;
  FrameObserver frameObserver_ = nullptr;
  int64_t lastTxStartedAt_ = 0;
  int64_t lastTxCompletedAt_ = 0;
};

}  // namespace ec
