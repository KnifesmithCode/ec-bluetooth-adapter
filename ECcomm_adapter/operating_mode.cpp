#include "operating_mode.h"

#include <Arduino.h>
#include <string.h>
#include "nvs.h"
#include "observe_wifi.h"

namespace ec {
namespace {

constexpr char nvsNamespace[] = "ec_adapter";
constexpr char modeKey[] = "mode";
OperatingMode bootMode = OperatingMode::Emulate;
void (*restartAdapter)() = nullptr;

const char *modeName(OperatingMode mode) {
  switch (mode) {
    case OperatingMode::Observe: return "observe only";
    case OperatingMode::Tone: return "emulate CD changer + test tone and Wi-Fi log";
    default: return "emulate CD changer + Bluetooth";
  }
}

esp_err_t saveMode(OperatingMode mode) {
  nvs_handle_t handle;
  esp_err_t result = nvs_open(nvsNamespace, NVS_READWRITE, &handle);
  if (result == ESP_OK) {
    result = nvs_set_u8(handle, modeKey, static_cast<uint8_t>(mode));
    if (result == ESP_OK) {
      result = nvs_commit(handle);
    }
    nvs_close(handle);
  }
  return result;
}

void printMode() {
#if EC_OBSERVE_WIFI
  Serial.printf("E&C mode: %s. Commands: mode, observe, emulate, tone.\n", modeName(bootMode));
#else
  Serial.printf("E&C mode: %s. Commands: mode, observe, emulate.\n", modeName(bootMode));
#endif
}

bool handleCommand(const char *command) {
  OperatingMode requested;
  if (strcmp(command, "observe") == 0) {
    requested = OperatingMode::Observe;
  } else if (strcmp(command, "emulate") == 0) {
    requested = OperatingMode::Emulate;
#if EC_OBSERVE_WIFI
  } else if (strcmp(command, "tone") == 0) {
    requested = OperatingMode::Tone;
#endif
  } else {
    printMode();
    return false;
  }
  if (requested == bootMode) {
    printMode();
    return false;
  }

  const esp_err_t result = saveMode(requested);
  if (result != ESP_OK) {
    Serial.printf("E&C mode was not saved (%s).\n", esp_err_to_name(result));
    return false;
  }
  Serial.printf("Saved E&C mode: %s. Restarting.\n", modeName(requested));
  restartAdapter();
  return true;
}

void receiveCommands() {
  static char line[sizeof("observe")];
  static size_t length = 0;
  static bool discard = false;
  static bool restarting = false;
  if (restarting) {
    return;
  }
  for (int ch = Serial.read(); ch >= 0; ch = Serial.read()) {
    if (ch == '\r' || ch == '\n') {
      if (discard) {
        printMode();
      } else if (length != 0) {
        line[length] = '\0';
        restarting = handleCommand(line);
        if (restarting) {
          return;
        }
      }
      length = 0;
      discard = false;
    } else if (length == sizeof(line) - 1 || ch < ' ' || ch > '~') {
      discard = true;
    } else if (!discard) {
      line[length++] = static_cast<char>(ch);
    }
  }
}

}  // namespace

OperatingMode loadOperatingMode() {
  nvs_handle_t handle;
  uint8_t saved = 0;
  esp_err_t result = nvs_open(nvsNamespace, NVS_READONLY, &handle);
  if (result == ESP_OK) {
    result = nvs_get_u8(handle, modeKey, &saved);
    nvs_close(handle);
  }
  if (result == ESP_ERR_NVS_NOT_FOUND) {
    return OperatingMode::Emulate;
  }
  if (result == ESP_OK && saved <= static_cast<uint8_t>(OperatingMode::Observe)) {
    return static_cast<OperatingMode>(saved);
  }
  if (result == ESP_OK && saved == static_cast<uint8_t>(OperatingMode::Tone)) {
#if EC_OBSERVE_WIFI
    return OperatingMode::Tone;
#else
    Serial.println("Saved tone mode needs the Wi-Fi build. Starting in observe-only mode.");
    return OperatingMode::Observe;
#endif
  }
  Serial.println("Could not read the saved E&C mode. Starting in observe-only mode.");
  return OperatingMode::Observe;
}

void startModeConsole(OperatingMode mode, void (*requestRestart)()) {
  bootMode = mode;
  restartAdapter = requestRestart;
  printMode();
  Serial.onReceive(receiveCommands);
}

}  // namespace ec
