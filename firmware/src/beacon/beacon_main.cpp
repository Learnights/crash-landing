// ============================================================================
// BEACON (ESP32-S3 or XIAO ESP32C3) - range test firmware
//   Broadcasts a ping every PING_INTERVAL_MS.
//   Button B: short press cycles TX power (saved across reboots)
//   Button A: pause / resume pings (check the seeker shows NO SIGNAL)
//   LED     : blinks on every ping
//   Pins are chosen per board below.
// ============================================================================
#include <Arduino.h>
#include <Preferences.h>
#include <U8g2lib.h>
#include <Wire.h>
#include <esp_now.h>
#include <esp_wifi.h>

#include "../common/button.h"
#include "../common/config.h"
#include "../common/protocol.h"
#include "../common/radio.h"

// ---- Pins (picked automatically for the board you compile for) ----
#if defined(CONFIG_IDF_TARGET_ESP32S3)
static const uint8_t PIN_SDA = 8;
static const uint8_t PIN_SCL = 9;
static const uint8_t PIN_BTN_B = 4;  // TX power
static const uint8_t PIN_BTN_A = 5;  // pause
static const uint8_t PIN_LED = 6;
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
// XIAO ESP32C3 - same wiring as the seeker
static const uint8_t PIN_SDA = 6;    // D4
static const uint8_t PIN_SCL = 7;    // D5
static const uint8_t PIN_BTN_A = 4;  // D2  pause
static const uint8_t PIN_BTN_B = 5;  // D3  TX power
static const uint8_t PIN_LED = 10;   // D10
#else
#error "Beacon supports ESP32-S3 or ESP32-C3"
#endif

// TX power steps in 0.25 dBm units (valid range 8..84 = 2..21 dBm)
static const int8_t TX_LEVELS[] = {8, 20, 34, 44, 52, 60, 68, 78, 84};
static const uint8_t NUM_LEVELS = sizeof(TX_LEVELS) / sizeof(TX_LEVELS[0]);

U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
Preferences prefs;
Button btnA, btnB;

static uint8_t levelIdx = NUM_LEVELS - 1;  // default: max power
static int8_t actualTxQdbm = 0;
static uint32_t seq = 0;
static uint32_t sendFails = 0;
static bool paused = false;
static uint32_t lastPingMs = 0, ledOffAt = 0, lastDrawMs = 0;
static bool radioOk = false;

static void applyTxPower() {
  esp_wifi_set_max_tx_power(TX_LEVELS[levelIdx]);
  esp_wifi_get_max_tx_power(&actualTxQdbm);  // driver may round the value
  prefs.putUChar("txidx", levelIdx);
  Serial.printf("[beacon] TX power set to %.2f dBm (requested %.2f)\n",
                actualTxQdbm / 4.0f, TX_LEVELS[levelIdx] / 4.0f);
}

static void sendPing() {
  proto::Ping p;
  p.magic0 = proto::MAGIC0;
  p.magic1 = proto::MAGIC1;
  p.version = proto::VERSION;
  p.type = proto::MSG_PING;
  p.seq = seq++;
  p.txPowerQdbm = actualTxQdbm;
  p.lrMode = USE_LR_MODE;
  if (esp_now_send(BROADCAST_ADDR, (const uint8_t *)&p, sizeof(p)) != ESP_OK) {
    sendFails++;
  }
  digitalWrite(PIN_LED, HIGH);
  ledOffAt = millis() + 15;
}

static void draw() {
  oled.clearBuffer();

  // Yellow strip (top 16 rows)
  oled.setFont(u8g2_font_7x14B_tr);
  oled.drawStr(0, 12, "BEACON");
  oled.setFont(u8g2_font_6x10_tr);
  oled.drawStr(80, 11, USE_LR_MODE ? "LR" : "STD");
  oled.drawStr(100, 11, radioOk ? "OK" : "ERR");

  // Blue area
  char buf[32];
  oled.setFont(u8g2_font_logisoso16_tr);
  snprintf(buf, sizeof(buf), "%.1f dBm", actualTxQdbm / 4.0f);
  oled.drawStr(0, 37, buf);

  oled.setFont(u8g2_font_6x10_tr);
  if (paused) {
    oled.drawStr(0, 50, "** PINGS PAUSED **");
  } else {
    snprintf(buf, sizeof(buf), "Pings %lu  fail %lu", (unsigned long)seq,
             (unsigned long)sendFails);
    oled.drawStr(0, 50, buf);
  }
  uint32_t s = millis() / 1000;
  snprintf(buf, sizeof(buf), "Up %02lu:%02lu  B=pwr A=pause", (unsigned long)(s / 60),
           (unsigned long)(s % 60));
  oled.drawStr(0, 62, buf);

  oled.sendBuffer();
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== CRASH LANDING BEACON (range test) ===");

  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);
  btnA.begin(PIN_BTN_A);
  btnB.begin(PIN_BTN_B);

  Wire.begin(PIN_SDA, PIN_SCL);
  oled.setBusClock(400000);
  oled.begin();

  prefs.begin("beacon", false);
  levelIdx = prefs.getUChar("txidx", NUM_LEVELS - 1);
  if (levelIdx >= NUM_LEVELS) levelIdx = NUM_LEVELS - 1;

  radioOk = radioBegin() && radioAddBroadcastPeer();
  applyTxPower();
  draw();
}

void loop() {
  uint32_t now = millis();
  btnA.update();
  btnB.update();

  if (btnB.shortReleased()) {
    levelIdx = (levelIdx + 1) % NUM_LEVELS;
    applyTxPower();
  }
  if (btnA.shortReleased()) {
    paused = !paused;
    Serial.printf("[beacon] pings %s\n", paused ? "PAUSED" : "resumed");
  }

  if (radioOk && !paused && now - lastPingMs >= PING_INTERVAL_MS) {
    lastPingMs = now;
    sendPing();
  }

  if (ledOffAt && (int32_t)(now - ledOffAt) >= 0) {
    digitalWrite(PIN_LED, LOW);
    ledOffAt = 0;
  }

  if (now - lastDrawMs >= 250) {
    lastDrawMs = now;
    draw();
  }
}
