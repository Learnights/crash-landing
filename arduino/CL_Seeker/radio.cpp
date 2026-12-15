#include "radio.h"
#include "config.h"

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>

const uint8_t BROADCAST_ADDR[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

bool radioBegin() {
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();

#if USE_LR_MODE
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_LR);
#else
  esp_wifi_set_protocol(WIFI_IF_STA,
                        WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);
#endif

  // Lock the channel (promiscuous toggle makes set_channel reliable when not
  // associated with an access point).
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);

  if (esp_now_init() != ESP_OK) {
    Serial.println("[radio] esp_now_init FAILED");
    return false;
  }
  Serial.printf("[radio] ESP-NOW up, channel %d, LR mode %s\n", ESPNOW_CHANNEL,
                USE_LR_MODE ? "ON" : "off");
  return true;
}

bool radioAddBroadcastPeer() {
  esp_now_peer_info_t peer;
  memset(&peer, 0, sizeof(peer));
  memcpy(peer.peer_addr, BROADCAST_ADDR, 6);
  peer.channel = 0;  // 0 = use current channel
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = false;
  esp_err_t err = esp_now_add_peer(&peer);
  if (err != ESP_OK && err != ESP_ERR_ESPNOW_EXIST) {
    Serial.printf("[radio] add broadcast peer FAILED (%d)\n", err);
    return false;
  }
  return true;
}
