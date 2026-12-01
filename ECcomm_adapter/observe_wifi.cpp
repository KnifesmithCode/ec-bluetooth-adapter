#include "observe_wifi.h"

#if EC_OBSERVE_WIFI

#include <Arduino.h>
#include <atomic>
#include <cerrno>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "bootloader_random.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "nvs.h"
#include "observe_history.h"
#include "observe_wifi_page.h"

namespace ec {
namespace observe_wifi {
namespace {

constexpr char hex[] = "0123456789abcdef";
constexpr char credentialNamespace[] = "ec_wifi";
constexpr char passwordKey[] = "password";
constexpr size_t passwordLength = 16;
constexpr BaseType_t networkCore = 0;

FrameHistory history;
portMUX_TYPE historyLock = portMUX_INITIALIZER_UNLOCKED;
uint32_t sessionId = 0;
uint8_t passwordEntropy[passwordLength / 2];
PlaybackRequest playbackRequest = nullptr;
std::atomic<PlaybackStatus> playbackStatus{PlaybackStatus::Unavailable};

void loadPassword(char (&password)[passwordLength + 1]) {
  nvs_handle_t handle;
  const esp_err_t opened = nvs_open(credentialNamespace, NVS_READWRITE, &handle);
  if (opened == ESP_OK) {
    size_t length = sizeof(password);
    if (nvs_get_str(handle, passwordKey, password, &length) == ESP_OK &&
        length == sizeof(password) && strspn(password, hex) == passwordLength) {
      nvs_close(handle);
      return;
    }
  }
  for (size_t i = 0; i < sizeof(passwordEntropy); ++i) {
    password[2 * i] = hex[passwordEntropy[i] >> 4];
    password[2 * i + 1] = hex[passwordEntropy[i] & 15];
  }
  password[passwordLength] = '\0';

  esp_err_t saved = opened;
  if (opened == ESP_OK) {
    saved = nvs_set_str(handle, passwordKey, password);
    if (saved == ESP_OK) {
      saved = nvs_commit(handle);
    }
    nvs_close(handle);
  }
  if (saved != ESP_OK) {
    Serial.printf("Observe Wi-Fi password applies until restart (%s)\n", esp_err_to_name(saved));
  }
}

void stopHotspot(esp_netif_t *netif) {
  esp_wifi_stop();
  esp_wifi_deinit();
  esp_netif_destroy_default_wifi(netif);
}

esp_err_t startHotspot(esp_netif_t *&netif, wifi_config_t &config) {
  esp_err_t result = esp_netif_init();
  if (result != ESP_OK) {
    return result;
  }
  result = esp_event_loop_create_default();
  if (result != ESP_OK && result != ESP_ERR_INVALID_STATE) {
    return result;
  }
  // Attach the default AP explicitly so network allocation errors reach the
  // caller instead of the SDK convenience function's assertion.
  const esp_netif_config_t interfaceConfig = ESP_NETIF_DEFAULT_WIFI_AP();
  netif = esp_netif_new(&interfaceConfig);
  if (netif == nullptr) {
    return ESP_ERR_NO_MEM;
  }
  result = esp_netif_attach_wifi_ap(netif);
  if (result == ESP_OK) {
    result = esp_wifi_set_default_wifi_ap_handlers();
  }
  if (result != ESP_OK) {
    esp_netif_destroy_default_wifi(netif);
    return result;
  }
  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  result = esp_wifi_init(&init);
  if (result != ESP_OK) {
    esp_netif_destroy_default_wifi(netif);
    return result;
  }
  result = esp_wifi_set_storage(WIFI_STORAGE_RAM);
  if (result == ESP_OK) {
    result = esp_wifi_set_mode(WIFI_MODE_AP);
  }
  if (result == ESP_OK) {
    result = esp_wifi_set_config(WIFI_IF_AP, &config);
  }
  if (result == ESP_OK) {
    result = esp_wifi_start();
  }
  if (result != ESP_OK) {
    stopHotspot(netif);
  }
  return result;
}

esp_err_t servePage(httpd_req_t *request) {
  httpd_resp_set_type(request, "text/html; charset=utf-8");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  return httpd_resp_send(request, observePage, sizeof(observePage) - 1);
}

bool readCursor(httpd_req_t *request, uint64_t &after) {
  const size_t length = httpd_req_get_url_query_len(request);
  if (length == 0) {
    after = 0;
    return true;
  }
  char query[32];
  char value[21];
  if (length >= sizeof(query) ||
      httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK ||
      httpd_query_key_value(query, "after", value, sizeof(value)) != ESP_OK ||
      value[0] == '\0' || value[strspn(value, "0123456789")] != '\0') {
    return false;
  }
  errno = 0;
  after = strtoull(value, nullptr, 10);
  return errno == 0;
}

const char *playbackJson() {
  if (!playbackRequest) {
    return "null";
  }
  switch (playbackStatus.load()) {
    case PlaybackStatus::AccessoryOff: return "\"accessory-off\"";
    case PlaybackStatus::Stopped: return "\"stopped\"";
    case PlaybackStatus::Starting: return "\"starting\"";
    case PlaybackStatus::Playing: return "\"playing\"";
    case PlaybackStatus::Paused: return "\"paused\"";
    default: return "\"unavailable\"";
  }
}

esp_err_t controlPlayback(httpd_req_t *request) {
  // The custom header requires a same-origin request and ties it to this boot.
  char boot[9];
  char currentBoot[9];
  snprintf(currentBoot, sizeof(currentBoot), "%08" PRIx32, sessionId);
  if (httpd_req_get_hdr_value_str(request, "X-EC-Boot", boot, sizeof(boot)) != ESP_OK ||
      strcmp(boot, currentBoot) != 0) {
    return httpd_resp_send_err(request, HTTPD_403_FORBIDDEN, "Open the current tone viewer");
  }
  const size_t length = request->content_len;
  if (length != 4 && length != 5) {
    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Expected play or pause");
  }
  char command[5];
  size_t read = 0;
  while (read < length) {
    const int received = httpd_req_recv(request, command + read, length - read);
    if (received <= 0) {
      return ESP_FAIL;
    }
    read += received;
  }
  const bool play = length == 4 && memcmp(command, "play", 4) == 0;
  if (!play && !(length == 5 && memcmp(command, "pause", 5) == 0)) {
    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Expected play or pause");
  }
  const PlaybackStatus status = playbackStatus.load();
  if (status == PlaybackStatus::Unavailable || (play && status == PlaybackStatus::AccessoryOff)) {
    httpd_resp_set_status(request, "409 Conflict");
    return httpd_resp_sendstr(request, "Test tone is unavailable");
  }
  playbackRequest(play);
  httpd_resp_set_status(request, "202 Accepted");
  return httpd_resp_send(request, nullptr, 0);
}

esp_err_t serveFrames(httpd_req_t *request) {
  uint64_t after;
  if (!readCursor(request, after)) {
    return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Invalid frame cursor");
  }

  FrameHistory::Page page;
  portENTER_CRITICAL(&historyLock);
  history.readAfter(after, page);
  portEXIT_CRITICAL(&historyLock);

  char body[224 + FrameHistory::batchSize * 64];
  int used = snprintf(body, sizeof(body),
                      "{\"session\":\"%08" PRIx32 "\",\"oldest\":%" PRIu64
                      ",\"latest\":%" PRIu64 ",\"first\":%" PRIu64
                      ",\"lost\":%" PRIu64 ",\"more\":%s,\"playback\":%s,\"frames\":[",
                      sessionId, page.oldest, page.latest, page.first, page.lost,
                      page.more ? "true" : "false", playbackJson());
  if (used < 0 || static_cast<size_t>(used) > sizeof(body) - 2) {
    return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Log response too large");
  }
  for (size_t i = 0; i < page.count; ++i) {
    const auto &entry = page.entries[i];
    const Packet &packet = entry.packet;
    const size_t available = sizeof(body) - used - 1;
    const int length = snprintf(body + used, available,
                                "%s[%" PRId64 ",%u,%u,%u,%u,%u,%u,%u]",
                                i ? "," : "", entry.startedAt, unsigned(packet.priority()),
                                unsigned(packet.address()), unsigned(packet.payload(0)),
                                unsigned(packet.payload(1)), unsigned(packet.payload(2)),
                                unsigned(packet.bitCount), unsigned(entry.transmitted));
    if (length < 0 || static_cast<size_t>(length) >= available) {
      return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Log response too large");
    }
    used += length;
  }
  body[used++] = ']';
  body[used++] = '}';
  httpd_resp_set_type(request, "application/json");
  httpd_resp_set_hdr(request, "Cache-Control", "no-store");
  return httpd_resp_send(request, body, used);
}

esp_err_t startServer() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.core_id = networkCore;
  config.stack_size = 6144;
  config.lru_purge_enable = true;
  config.recv_wait_timeout = 2;
  config.send_wait_timeout = 2;
  httpd_handle_t server;
  esp_err_t result = httpd_start(&server, &config);
  if (result != ESP_OK) {
    return result;
  }
  httpd_uri_t page = {};
  page.uri = "/";
  page.method = HTTP_GET;
  page.handler = servePage;
  httpd_uri_t frames = {};
  frames.uri = "/api/frames";
  frames.method = HTTP_GET;
  frames.handler = serveFrames;
  result = httpd_register_uri_handler(server, &page);
  if (result == ESP_OK) {
    result = httpd_register_uri_handler(server, &frames);
  }
  if (result == ESP_OK && playbackRequest) {
    httpd_uri_t playback = {};
    playback.uri = "/api/playback";
    playback.method = HTTP_POST;
    playback.handler = controlPlayback;
    result = httpd_register_uri_handler(server, &playback);
  }
  if (result != ESP_OK) {
    httpd_stop(server);
  }
  return result;
}

esp_err_t startViewer() {
  uint8_t mac[6];
  esp_err_t result = esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
  if (result != ESP_OK) {
    return result;
  }
  char network[sizeof("EC-Observe-000000")];
  snprintf(network, sizeof(network), "EC-Observe-%02X%02X%02X",
           unsigned(mac[3]), unsigned(mac[4]), unsigned(mac[5]));
  char password[passwordLength + 1];
  loadPassword(password);

  wifi_config_t config = {};
  config.ap.ssid_len = strlen(network);
  memcpy(config.ap.ssid, network, sizeof(network));
  memcpy(config.ap.password, password, sizeof(password));
  config.ap.channel = 1;
  config.ap.authmode = WIFI_AUTH_WPA2_PSK;
  config.ap.pairwise_cipher = WIFI_CIPHER_TYPE_CCMP;
  config.ap.max_connection = 4;
  config.ap.beacon_interval = 100;

  esp_netif_t *netif;
  result = startHotspot(netif, config);
  if (result != ESP_OK) {
    return result;
  }
  result = startServer();
  if (result != ESP_OK) {
    stopHotspot(netif);
    return result;
  }

  esp_netif_ip_info_t info;
  if (esp_netif_get_ip_info(netif, &info) == ESP_OK && info.ip.addr != 0) {
    Serial.printf("Observe Wi-Fi\n  Network %s\n  Password %s\n  Open http://" IPSTR "/\n",
                  network, password, IP2STR(&info.ip));
  } else {
    Serial.printf("Observe Wi-Fi\n  Network %s\n  Password %s\n  Open http://192.168.4.1/\n",
                  network, password);
  }
  return ESP_OK;
}

void runStartup(void *) {
  const esp_err_t result = startViewer();
  if (result != ESP_OK) {
    Serial.printf("Observe Wi-Fi did not start (%s).\n",
                  esp_err_to_name(result));
  }
  vTaskDelete(nullptr);
}

}  // namespace

void start(PlaybackRequest request) {
  // Collect entropy before the caller starts I²S or this task starts Wi-Fi.
  bootloader_random_enable();
  esp_fill_random(passwordEntropy, sizeof(passwordEntropy));
  sessionId = esp_random();
  bootloader_random_disable();
  playbackRequest = request;
  if (xTaskCreatePinnedToCore(runStartup, "observe_wifi", 4096, nullptr, 2, nullptr,
                              networkCore) != pdPASS) {
    Serial.println("Could not start the observe Wi-Fi task.");
  }
}

void publishPlayback(PlaybackStatus status) {
  playbackStatus.store(status);
}

void record(const Packet &packet, int64_t startedAt, bool transmitted) {
  portENTER_CRITICAL(&historyLock);
  history.append(packet, startedAt, transmitted);
  portEXIT_CRITICAL(&historyLock);
}

}  // namespace observe_wifi
}  // namespace ec

#endif
