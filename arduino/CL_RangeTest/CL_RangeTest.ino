// ============================================================================
// CRASH LANDING - RANGE TEST (scanner hardware, XIAO ESP32C3)
//
// Flash onto any scanner. The hub runs its normal CL_Hub firmware: its pings
// (10 per second) are what this measures. Walk away from the hub and watch.
//
// Screen: average signal (dBm, big), packets per second, loss over the last
//   5 s, newest / worst / best reading, and the game's signal % for it.
// Haptic: long buzz every 2 s while NO packets arrive (link lost), so you can
//   tell without looking. Hold TRIGGER for the game's hot/cold pulse.
// Hold CENTER 1 s: reset worst/best.
// Serial (115200): one line per second, for logging with a laptop.
//
// Make sure the hub is at full power: dashboard Settings, "Beacon power" 21,
// and not in a game where the power has dropped.
//
// Board XIAO_ESP32C3, USB CDC On Boot: Enabled. Library: U8g2. One file.
// ============================================================================
#include <Arduino.h>
#include <U8g2lib.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_now.h>
#include <esp_wifi.h>

static const uint8_t PIN_SDA = 6, PIN_SCL = 7, PIN_HAPTIC = 10;
static const uint8_t PIN_TRIG = 4, PIN_CENTER = 5;
static const int SIG_MIN = -95, SIG_MAX = -35;  // same as the game's default 0..100 %

struct __attribute__((packed)) Ping {  // hub ping, protocol v1
  uint8_t magic0, magic1, version, type;
  uint32_t seq;
  int8_t txPowerQdbm;
  uint8_t lrMode;
};
struct Sample { uint32_t t, seq; int8_t rssi; };

U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);

static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static const int RING = 64;
static Sample ring[RING];
static volatile int ringHead = 0;
static volatile uint32_t total = 0, lastRxMs = 0;
static volatile int8_t hubTxQdbm = 0;

static float ema = -127;
static int worst = 0, best = -127, newest = -127;
static uint32_t centerDownAt = 0;

static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (len != (int)sizeof(Ping)) return;
  const Ping *p = (const Ping *)data;
  if (p->magic0 != 'C' || p->magic1 != 'L' || p->version != 1 || p->type != 1) return;
  portENTER_CRITICAL(&mux);
  ring[ringHead] = {millis(), p->seq, (int8_t)info->rx_ctrl->rssi};
  ringHead = (ringHead + 1) % RING;
  total = total + 1;
  lastRxMs = millis();
  hubTxQdbm = p->txPowerQdbm;
  portEXIT_CRITICAL(&mux);
}

static int pctOf(float dbm) {
  int p = (int)((dbm - SIG_MIN) * 100 / (SIG_MAX - SIG_MIN));
  return constrain(p, 0, 100) / 5 * 5;
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_TRIG, INPUT_PULLUP);
  pinMode(PIN_CENTER, INPUT_PULLUP);
  pinMode(PIN_HAPTIC, OUTPUT);
  analogWrite(PIN_HAPTIC, 0);
  Wire.begin(PIN_SDA, PIN_SCL);
  oled.setBusClock(400000);
  oled.begin();

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
  if (esp_now_init() == ESP_OK) esp_now_register_recv_cb(onRecv);
  Serial.println("\n=== CRASH LANDING RANGE TEST ===");
  Serial.println("time_s,avg_dbm,newest_dbm,worst,best,pkts_per_s,loss_pct,sig_pct");
}

void loop() {
  uint32_t now = millis();

  // copy the last 5 s of samples
  static Sample s[RING];
  int n = 0;
  uint32_t last;
  portENTER_CRITICAL(&mux);
  last = lastRxMs;
  for (int i = 0; i < RING; i++) {
    const Sample &x = ring[(ringHead + RING - 1 - i) % RING];
    if (x.t == 0 || now - x.t > 5000) break;
    s[n++] = x;
  }
  portEXIT_CRITICAL(&mux);
  bool link = last && now - last < 1500;

  // stats: s[0] is newest
  int pps = 0;
  float loss = 100;
  if (n > 0) {
    for (int i = 0; i < n; i++) if (now - s[i].t <= 1000) pps++;
    uint32_t span = s[0].seq - s[n - 1].seq + 1;  // pings sent in the window
    loss = span ? 100.0f * (1.0f - (float)n / span) : 0;
    if (loss < 0) loss = 0;
    static uint32_t usedSeq = 0;
    if (s[0].seq != usedSeq) {  // new packet(s)
      usedSeq = s[0].seq;
      newest = s[0].rssi;
      ema = (ema <= -126) ? newest : ema + 0.25f * (newest - ema);
      if (newest < worst || worst == 0) worst = newest;
      if (newest > best) best = newest;
    }
  }
  if (!link) { ema = -127; loss = 100; }

  // reset worst/best: hold center 1 s
  if (digitalRead(PIN_CENTER) == LOW) {
    if (!centerDownAt) centerDownAt = now;
    if (now - centerDownAt > 1000) { worst = 0; best = -127; analogWrite(PIN_HAPTIC, 255); delay(80); analogWrite(PIN_HAPTIC, 0); centerDownAt = now + 600000; }
  } else centerDownAt = 0;

  // haptic
  int pct = link ? pctOf(ema) : 0;
  uint8_t m = 0;
  if (!link) m = (now % 2000) < 400 ? 255 : 0;               // lost: long buzz every 2 s
  else if (digitalRead(PIN_TRIG) == LOW) {                   // game's hot/cold pulse
    if (pct >= 90) m = 255;
    else {
      uint32_t period = 1400 - (uint32_t)(pct * (1400 - 260) / 100), b = now % period;
      m = (b < 45 || (b >= 115 && b < 160)) ? 255 : 0;
    }
  }
  analogWrite(PIN_HAPTIC, m);

  // screen
  static uint32_t lastDraw = 0;
  if (now - lastDraw >= 100) {
    lastDraw = now;
    char b[32];
    oled.clearBuffer();
    oled.setFont(u8g2_font_7x14B_tr);
    oled.drawStr(0, 12, link ? "RANGE TEST" : "NO SIGNAL");
    oled.setFont(u8g2_font_6x10_tr);
    snprintf(b, sizeof b, "%d/s", pps);
    oled.drawStr(128 - oled.getStrWidth(b), 11, b);

    oled.setFont(u8g2_font_logisoso22_tr);
    if (link) snprintf(b, sizeof b, "%.0f", ema); else snprintf(b, sizeof b, "--");
    oled.drawStr(0, 42, b);
    oled.setFont(u8g2_font_6x10_tr);
    oled.drawStr(oled.getStrWidth(b) > 50 ? 56 : 50, 42, "dBm");
    snprintf(b, sizeof b, "%d%%", pct);
    oled.drawStr(128 - oled.getStrWidth(b), 28, b);
    snprintf(b, sizeof b, "loss %.0f%%", loss);
    oled.drawStr(128 - oled.getStrWidth(b), 42, b);

    oled.setFont(u8g2_font_5x7_tr);
    snprintf(b, sizeof b, "now %d  worst %d  best %d", link ? newest : 0, worst, best == -127 ? 0 : best);
    oled.drawStr(0, 54, b);
    snprintf(b, sizeof b, "hub tx %.0f dBm  CENTER=reset", hubTxQdbm / 4.0f);
    oled.drawStr(0, 63, b);
    oled.sendBuffer();
  }

  static uint32_t lastLog = 0;
  if (now - lastLog >= 1000) {
    lastLog = now;
    Serial.printf("%lu,%.1f,%d,%d,%d,%d,%.0f,%d\n", (unsigned long)(now / 1000), link ? ema : -127.0f,
                  link ? newest : -127, worst, best, pps, loss, pct);
  }
  delay(5);
}
