/* GM Entertainment & Comfort Bluetooth adapter. Based on Stuart V. Schmitt's
   E&C interface (copyright 2016). Distributed under GPLv3 or later. See COPYING. */

#include <Arduino.h>
#include <atomic>
#include "changer.h"
#include "esp_timer.h"
#include "observe_wifi.h"
#include "operating_mode.h"
#include "src/ESP32-A2DP/BluetoothA2DPSink.h"
#include "test_tone.h"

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

#if EC_OBSERVE_WIFI
enum class ToneCommand : uint8_t { None, Play, Pause };
std::atomic<ToneCommand> toneCommand{ToneCommand::None};

void wakeBus() {
  bus.wake();
}

void requestTonePlayback(bool play) {
  toneCommand.store(play ? ToneCommand::Play : ToneCommand::Pause);
  wakeBus();
}

void runToneMode() {
  using Status = ec::observe_wifi::PlaybackStatus;
  using Playback = ec::Changer::Playback;
  const auto command = toneCommand.exchange(ToneCommand::None);
  const bool ready = ec::test_tone::ready();
  if (ready && command != ToneCommand::None) {
    changer.setTestPlayback(command == ToneCommand::Play, esp_timer_get_time());
  } else if (!ready && (changer.playback() == Playback::Playing ||
                        changer.playback() == Playback::Starting)) {
    changer.setTestPlayback(false, esp_timer_get_time());
  }
  Status status = Status::Unavailable;
  if (ready) {
    if (!changer.testPlaybackAllowed()) {
      status = Status::AccessoryOff;
    } else {
      switch (changer.playback()) {
        case Playback::Stopped: status = Status::Stopped; break;
        case Playback::Starting: status = Status::Starting; break;
        case Playback::Playing: status = Status::Playing; break;
        case Playback::Paused: status = Status::Paused; break;
      }
    }
  }
  ec::test_tone::setPlaying(status == Status::Playing);
  ec::observe_wifi::publishPlayback(status);
  if (busReady) {
    changer.runOnce();
  } else {
    ec::ReceivedFrame ignored;
    bus.waitForEvent(ec::noDeadline, ignored);
  }
}
#endif

void requestModeRestart() {
  // Restart from the bus task after its current transmission completes.
  restarting.store(true);
  bus.wake();
}

void observeBus() {
  ec::ReceivedFrame frame;
  if (bus.waitForEvent(ec::noDeadline, frame)) {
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
  const bool bluetooth = operatingMode == ec::OperatingMode::Emulate;

  // Start capturing before initializing the radios and audio output.
  const esp_err_t result = bus.begin(operatingMode != ec::OperatingMode::Observe);
  busReady = result == ESP_OK;
  if (!busReady) {
    Serial.printf("E&C initialization failed (%s)\n", esp_err_to_name(result));
  }
  ec::startModeConsole(operatingMode, requestModeRestart);
  i2s_pin_config_t pins = {};
  pins.mck_io_num = I2S_PIN_NO_CHANGE;
  pins.bck_io_num = 27;
  pins.ws_io_num = 12;
  pins.data_out_num = 14;
  pins.data_in_num = I2S_PIN_NO_CHANGE;
  if (!bluetooth) {
#if EC_OBSERVE_WIFI
    bus.setFrameObserver(ec::observe_wifi::record);
    if (operatingMode == ec::OperatingMode::Tone) {
      changer.enableTestPlayback();
      ec::observe_wifi::start(requestTonePlayback);
      if (busReady) {
        const esp_err_t audioResult = ec::test_tone::start(audioPort, pins, wakeBus);
        if (audioResult != ESP_OK) {
          Serial.printf("Test tone initialization failed (%s)\n", esp_err_to_name(audioResult));
        }
      }
    } else {
      ec::observe_wifi::start();
    }
#endif
    return;
  }

  activeCpuMhz = getCpuFrequencyMhz();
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
#if EC_OBSERVE_WIFI
  if (operatingMode == ec::OperatingMode::Tone) {
    runToneMode();
    return;
  }
#endif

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
