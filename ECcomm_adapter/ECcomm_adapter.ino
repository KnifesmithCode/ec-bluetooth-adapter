/* GM Entertainment & Comfort Bluetooth adapter. Based on Stuart V. Schmitt's
   E&C interface (copyright 2016). Distributed under GPLv3 or later. See COPYING. */

#include <Arduino.h>
#include <atomic>
#include "changer.h"
#include "esp_timer.h"
#include "observe_wifi.h"
#include "operating_mode.h"
#include "src/ESP32-A2DP/BluetoothA2DPSink.h"

namespace {
constexpr i2s_port_t audioPort = I2S_NUM_0;

// Serialize standby changes with the sink's connection callbacks.
class AdapterSink : public BluetoothA2DPSink {
public:
  bool requestStandby(bool standby) {
    return app_work_dispatch(applyStandby, standby, nullptr, 0);
  }

private:
  static void applyStandby(uint16_t standby, void *);

  void set_scan_mode_connectable(bool connectable) override {
    BluetoothA2DPSink::set_scan_mode_connectable(connectable && !standby_);
  }

  void handle_audio_state(uint16_t event, void *params) override {
    BluetoothA2DPSink::handle_audio_state(event, params);
    // On IDF 4.4, STOPPED is distinct from the suspend event handled upstream.
    if (audio_state == ESP_A2D_AUDIO_STATE_STOPPED && is_i2s_active) {
      set_i2s_active(false);
      i2s_zero_dma_buffer(audioPort);
    }
  }

  void handle_connection_state(uint16_t event, void *params) override {
    BluetoothA2DPSink::handle_connection_state(event, params);
    if (connection_state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
      const bool resume = standbyDisconnect_ && !standby_;
      standbyDisconnect_ = false;
      if (resume) {
        reconnect();
      }
    } else if (standby_ && connection_state == ESP_A2D_CONNECTION_STATE_CONNECTED) {
      disconnectPeer();
    }
  }

  void disconnectPeer() {
    const esp_err_t result = esp_a2d_sink_disconnect(peer_bd_addr);
    standbyDisconnect_ = result == ESP_OK;
    if (!standbyDisconnect_) {
      Serial.printf("Bluetooth standby disconnect failed (%s)\n", esp_err_to_name(result));
    }
  }

  bool standby_ = false;
  bool standbyDisconnect_ = false;
};

ec::Bus bus;
ec::Changer changer(bus);
BluetoothA2DPOutputLegacy audioOutput;
AdapterSink sink;
ec::OperatingMode operatingMode;
std::atomic<bool> restarting{false};
bool busReady = false;
bool audioTarget = true;
uint32_t activeCpuMhz = 0;
int64_t startupGraceEnds = 0;
int64_t audioRetryAt = ec::noDeadline;
uint8_t audioAttempts = 0;
constexpr int64_t startupGraceUs = 30000000;
constexpr int64_t audioRetryUs = 25000;

void requestModeRestart() {
  // Restart from the bus task after its current transmission completes.
  restarting.store(true);
  bus.wake();
}

void observeBus() {
  ec::ReceivedFrame frame;
  if (bus.waitForEvent(ec::noDeadline, frame)) {
#if EC_OBSERVE_WIFI
    ec::observe_wifi::record(frame);
#endif
    const ec::Packet &packet = frame.packet;
    Serial.printf("%lld us %u-%u-%u-%u-%u (%u bits)\n",
                  static_cast<long long>(frame.startedAt), unsigned(packet.priority()),
                  unsigned(packet.address()), unsigned(packet.payload(0)),
                  unsigned(packet.payload(1)), unsigned(packet.payload(2)),
                  unsigned(packet.bitCount));
  }
}

void AdapterSink::applyStandby(uint16_t standby, void *) {
  sink.standby_ = standby;
  sink.set_auto_reconnect(!standby);
  sink.is_autoreconnect_allowed = !standby;
  if (standby) {
    sink.set_scan_mode_connectable(false);
    if (sink.connection_state == ESP_A2D_CONNECTION_STATE_CONNECTED ||
        sink.connection_state == ESP_A2D_CONNECTION_STATE_CONNECTING) {
      sink.disconnectPeer();
    }
  } else if (sink.connection_state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
    if (!sink.reconnect()) {
      sink.set_scan_mode_connectable(true);
    }
  }
}
}

void setup() {
  Serial.begin(115200);
  operatingMode = ec::loadOperatingMode();
  const bool emulate = operatingMode == ec::OperatingMode::Emulate;

  // Start capturing before initializing Bluetooth.
  const esp_err_t result = bus.begin(emulate);
  busReady = result == ESP_OK;
  if (!busReady) {
    Serial.printf("E&C initialization failed (%s)\n", esp_err_to_name(result));
  }
  ec::startModeConsole(operatingMode, requestModeRestart);
  if (!emulate) {
#if EC_OBSERVE_WIFI
    ec::observe_wifi::start();
#endif
    return;
  }

  activeCpuMhz = getCpuFrequencyMhz();
  i2s_pin_config_t pins = {};
  pins.mck_io_num = I2S_PIN_NO_CHANGE;
  pins.bck_io_num = 27;
  pins.ws_io_num = 12;
  pins.data_out_num = 14;
  pins.data_in_num = I2S_PIN_NO_CHANGE;
  sink.set_task_core(0);
  sink.set_auto_reconnect(true);
  sink.set_reconnect_delay(0);
  audioOutput.set_i2s_port(audioPort);
  audioOutput.set_pin_config(pins);
  sink.set_output(audioOutput);
  sink.set_output_active_by_state(true);
  sink.start("Buick Regal");
  startupGraceEnds = esp_timer_get_time() + startupGraceUs;
}

void loop() {
  if (restarting.load()) {
    Serial.flush();
    ESP.restart();
    return;
  }
  if (operatingMode == ec::OperatingMode::Observe) {
    observeBus();
    return;
  }

  const int64_t now = esp_timer_get_time();
  const bool startupGrace = now < startupGraceEnds;
  const bool wantAudio = changer.audioWanted(startupGrace);
  int64_t deadline = startupGrace ? startupGraceEnds : ec::noDeadline;
  if (audioTarget != wantAudio) {
    audioTarget = wantAudio;
    audioRetryAt = now;
    audioAttempts = 0;
    // 80 MHz CPU mode keeps APB at 80 MHz for the RMT and edge timestamps.
    if (!setCpuFrequencyMhz(wantAudio ? activeCpuMhz : 80)) {
      Serial.println("Could not change the standby CPU clock");
    }
  }
  if (now >= audioRetryAt) {
    if (sink.requestStandby(!wantAudio)) {
      audioRetryAt = ec::noDeadline;
    } else if (++audioAttempts == 3) {
      audioRetryAt = ec::noDeadline;
      Serial.println("Could not queue the Bluetooth power change");
    } else {
      audioRetryAt = now + audioRetryUs;
    }
  }
  if (audioRetryAt < deadline) {
    deadline = audioRetryAt;
  }
  if (busReady) {
    changer.runOnce(deadline);
  } else {
    ec::ReceivedFrame ignored;
    bus.waitForEvent(deadline, ignored);
  }
}
