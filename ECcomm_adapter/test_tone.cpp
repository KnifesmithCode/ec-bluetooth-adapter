#include "test_tone.h"

#if EC_OBSERVE_WIFI

#include <Arduino.h>
#include <atomic>
#include <cmath>

namespace ec {
namespace test_tone {
namespace {

constexpr int sampleRate = 48000;
constexpr int frequency = 400;
constexpr size_t periodFrames = sampleRate / frequency;
constexpr size_t blockFrames = 2 * periodFrames;
constexpr int amplitude = 2048;
i2s_port_t port;
TaskHandle_t audioTask = nullptr;
void (*notifyBus)() = nullptr;
std::atomic<bool> healthy{false};
bool requested = false;

void generateAudio(void *) {
  int16_t samples[blockFrames * 2];
  for (size_t i = 0; i < blockFrames; ++i) {
    const auto sample = static_cast<int16_t>(amplitude * std::sin(6.2831853f *
                                         (i % periodFrames) / periodFrames));
    samples[2 * i] = sample;
    samples[2 * i + 1] = sample;
  }
  for (;;) {
    uint32_t play = 0;
    xTaskNotifyWait(0, 0, &play, portMAX_DELAY);
    if (!play) {
      continue;
    }
    esp_err_t result = i2s_start(port);
    while (result == ESP_OK && play) {
      size_t written = 0;
      result = i2s_write(port, samples, sizeof(samples), &written, pdMS_TO_TICKS(30));
      if (result == ESP_OK && written != sizeof(samples)) {
        result = ESP_ERR_TIMEOUT;
      }
      uint32_t next;
      if (xTaskNotifyWait(0, 0, &next, 0) == pdTRUE) {
        play = next;
      }
    }
    const esp_err_t stopped = i2s_stop(port);
    if (result == ESP_OK) {
      result = stopped;
    }
    if (result == ESP_OK) {
      result = i2s_zero_dma_buffer(port);
    }
    if (result != ESP_OK) {
      healthy.store(false);
      notifyBus();
      Serial.printf("Test tone stopped (%s)\n", esp_err_to_name(result));
      vTaskSuspend(nullptr);
      return;
    }
  }
}

}  // namespace

esp_err_t start(i2s_port_t selectedPort, const i2s_pin_config_t &pins, void (*wakeBus)()) {
  i2s_config_t config = {};
  config.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX);
  config.sample_rate = sampleRate;
  config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  config.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
  config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  config.dma_buf_count = 4;
  config.dma_buf_len = blockFrames;
  config.tx_desc_auto_clear = true;
  esp_err_t result = i2s_driver_install(selectedPort, &config, 0, nullptr);
  if (result != ESP_OK) {
    return result;
  }
  result = i2s_set_pin(selectedPort, &pins);
  if (result == ESP_OK) {
    result = i2s_stop(selectedPort);
  }
  if (result == ESP_OK) {
    port = selectedPort;
    notifyBus = wakeBus;
    if (xTaskCreatePinnedToCore(generateAudio, "test_tone", 3072, nullptr, 4, &audioTask, 0) == pdPASS) {
      healthy.store(true);
      return ESP_OK;
    }
    result = ESP_ERR_NO_MEM;
  }
  i2s_driver_uninstall(selectedPort);
  return result;
}

bool ready() {
  return healthy.load();
}

void setPlaying(bool play) {
  if (ready() && play != requested) {
    requested = play;
    xTaskNotify(audioTask, play, eSetValueWithOverwrite);
  }
}

}  // namespace test_tone
}  // namespace ec
#endif
