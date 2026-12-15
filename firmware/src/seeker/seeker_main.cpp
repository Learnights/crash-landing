// ============================================================================
// SEEKER (XIAO ESP32C3) - range test firmware
//   Listens for beacon pings and shows smoothed RSSI, hot/cold band,
//   packet rate and loss. LED blinks faster as the signal gets stronger
//   (same timing the haptic motor will use later).
//
//   Button A (D2 / GPIO4): MARK - save a log line (avg/min/max over last 3 s)
//   Button B (D3 / GPIO5): cycle smoothing strength (to compare responsiveness)
//   Hold A + B for 3 s:     clear the log
//
//   Serial monitor commands:  d = dump log   C = clear log   h = help
//   OLED SDA D4 (6) / SCL D5 (7), LED D10 (10)
// ============================================================================
#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <U8g2lib.h>
#include <Wire.h>
#include <esp_now.h>

#include "../common/button.h"
#include "../common/config.h"
#include "../common/protocol.h"
#include "../common/radio.h"

// ---- Pins ----
static const uint8_t PIN_SDA = 6;
static const uint8_t PIN_SCL = 7;
static const uint8_t PIN_BTN_A = 4;  // mark
static const uint8_t PIN_BTN_B = 5;  // smoothing
static const uint8_t PIN_LED = 10;

static const char *LOG_PATH = "/rangelog.csv";

// ---- Hot/cold bands (dBm, on the smoothed value). First guesses -
//      the whole point of the test is to replace these with real numbers. ----
struct Band { const char *name; float minRssi; };
static const Band BANDS[] = {
    {"COLD", -200},  // below -85
    {"COOL", -85},
    {"WARM", -75},
    {"HOT", -65},
    {"ON FIRE", -55},
};
static const uint8_t NUM_BANDS = sizeof(BANDS) / sizeof(BANDS[0]);
static const float BAND_HYST_DB = 3.0f;
static const uint32_t SIGNAL_TIMEOUT_MS = 1500;

// Smoothing options (EMA alpha per packet). Lower = smoother but slower.
static const float ALPHAS[] = {0.10f, 0.20f, 0.40f};
static const uint8_t NUM_ALPHAS = 3;
static uint8_t alphaIdx = 1;

// ---- Shared with the receive callback ----
struct Sample { uint32_t ms; int8_t rssi; };
static const uint16_t RING_SIZE = 128;  // ~12.8 s at 10 Hz
static Sample ring[RING_SIZE];
static volatile uint16_t ringHead = 0, ringCount = 0;
static volatile float ema = -100.0f;
static volatile bool emaInit = false;
static volatile int8_t lastRssi = -127;
static volatile uint32_t lastRxMs = 0;
static volatile uint32_t rxTotal = 0, lostTotal = 0;
static volatile uint32_t lastSeq = 0;
static volatile bool haveSeq = false;
static volatile int8_t beaconTxQdbm = 0;
static volatile uint8_t beaconLr = 0;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
Button btnA, btnB;

static uint8_t band = 0;
static bool hasSignal = false;
static uint32_t markCount = 0;
static uint32_t lastDrawMs = 0, lastRateMs = 0, rateRx = 0, rateLost = 0;
static float pktRate = 0, lossPct = 0;
static uint32_t lastBlinkMs = 0, ledOffAt = 0;
static char toast[24] = "";
static uint32_t toastUntil = 0;
static bool clearArmed = true;

// ---------------------------------------------------------------------------
static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (!proto::isValidPing(data, len)) return;
  const proto::Ping *p = reinterpret_cast<const proto::Ping *>(data);
  int8_t rssi = info->rx_ctrl->rssi;
  uint32_t now = millis();

  portENTER_CRITICAL(&mux);
  if (haveSeq && p->seq > lastSeq) lostTotal += (p->seq - lastSeq - 1);
  lastSeq = p->seq;
  haveSeq = true;
  rxTotal++;
  lastRssi = rssi;
  lastRxMs = now;
  beaconTxQdbm = p->txPowerQdbm;
  beaconLr = p->lrMode;
  if (!emaInit) { ema = rssi; emaInit = true; }
  else ema = ema + ALPHAS[alphaIdx] * (rssi - ema);
  ring[ringHead] = {now, rssi};
  ringHead = (ringHead + 1) % RING_SIZE;
  if (ringCount < RING_SIZE) ringCount++;
  portEXIT_CRITICAL(&mux);
}

// Stats over the last windowMs of samples
struct WinStats { int n; float mean; int8_t mn, mx; };
static WinStats windowStats(uint32_t windowMs) {
  WinStats s = {0, 0, 127, -128};
  long sum = 0;
  uint32_t now = millis();
  portENTER_CRITICAL(&mux);
  uint16_t count = ringCount, head = ringHead;
  for (uint16_t i = 0; i < count; i++) {
    const Sample &sm = ring[(head + RING_SIZE - 1 - i) % RING_SIZE];
    if (now - sm.ms > windowMs) break;
    sum += sm.rssi;
    if (sm.rssi < s.mn) s.mn = sm.rssi;
    if (sm.rssi > s.mx) s.mx = sm.rssi;
    s.n++;
  }
  portEXIT_CRITICAL(&mux);
  if (s.n) s.mean = (float)sum / s.n;
  return s;
}

static void showToast(const char *msg) {
  strncpy(toast, msg, sizeof(toast) - 1);
  toast[sizeof(toast) - 1] = 0;
  toastUntil = millis() + 1500;
}

// ---------------------------------------------------------------------------
// Log handling
static void countMarks() {
  markCount = 0;
  File f = LittleFS.open(LOG_PATH, "r");
  if (!f) return;
  while (f.available()) {
    if (f.read() == '\n') markCount++;
  }
  f.close();
  if (markCount) markCount--;  // header line
}

static void ensureHeader() {
  if (LittleFS.exists(LOG_PATH)) return;
  File f = LittleFS.open(LOG_PATH, "w");
  if (!f) return;
  f.println("mark,uptime_s,ema_dbm,mean3s_dbm,min3s,max3s,n3s,pkt_per_s,loss_pct,"
            "beacon_tx_dbm,lr,alpha,band");
  f.close();
}

static void saveMark() {
  ensureHeader();
  WinStats w = windowStats(3000);
  float e;
  int8_t tx;
  uint8_t lr;
  portENTER_CRITICAL(&mux);
  e = ema; tx = beaconTxQdbm; lr = beaconLr;
  portEXIT_CRITICAL(&mux);

  markCount++;
  char line[160];
  snprintf(line, sizeof(line), "%lu,%.1f,%.1f,%.1f,%d,%d,%d,%.1f,%.1f,%.2f,%u,%.2f,%s",
           (unsigned long)markCount, millis() / 1000.0f, hasSignal ? e : -127.0f,
           w.n ? w.mean : -127.0f, w.n ? w.mn : -127, w.n ? w.mx : -127, w.n,
           pktRate, lossPct, tx / 4.0f, lr, ALPHAS[alphaIdx],
           hasSignal ? BANDS[band].name : "NO SIGNAL");
  File f = LittleFS.open(LOG_PATH, "a");
  if (f) { f.println(line); f.close(); }
  Serial.printf("[mark] %s\n", line);

  char t[24];
  snprintf(t, sizeof(t), "MARK %lu SAVED", (unsigned long)markCount);
  showToast(t);
}

static void dumpLog() {
  File f = LittleFS.open(LOG_PATH, "r");
  if (!f) { Serial.println("(log is empty)"); return; }
  Serial.println("----- BEGIN rangelog.csv -----");
  while (f.available()) Serial.write(f.read());
  Serial.println("----- END rangelog.csv -----");
  f.close();
}

static void clearLog() {
  LittleFS.remove(LOG_PATH);
  markCount = 0;
  Serial.println("[log] cleared");
  showToast("LOG CLEARED");
}

// ---------------------------------------------------------------------------
static void updateBand(float e) {
  // Move up only when clearly above the next threshold, down only when
  // clearly below the current one (hysteresis stops flicker).
  while (band + 1 < NUM_BANDS && e >= BANDS[band + 1].minRssi + BAND_HYST_DB) band++;
  while (band > 0 && e < BANDS[band].minRssi - BAND_HYST_DB) band--;
}

// Blink period from smoothed RSSI: 1000 ms at -95 dBm down to 80 ms at -50.
static uint32_t blinkPeriod(float e) {
  float t = (e - (-95.0f)) / ((-50.0f) - (-95.0f));
  if (t < 0) t = 0;
  if (t > 1) t = 1;
  return (uint32_t)(1000.0f - t * (1000.0f - 80.0f));
}

static void updateLed(float e) {
  uint32_t now = millis();
  if (!hasSignal) { digitalWrite(PIN_LED, LOW); return; }
  if (band == NUM_BANDS - 1) { digitalWrite(PIN_LED, HIGH); return; }  // ON FIRE
  if (now - lastBlinkMs >= blinkPeriod(e)) {
    lastBlinkMs = now;
    digitalWrite(PIN_LED, HIGH);
    ledOffAt = now + 40;  // 40 ms pulse = what a coin motor can feel
  }
  if (ledOffAt && (int32_t)(now - ledOffAt) >= 0) {
    digitalWrite(PIN_LED, LOW);
    ledOffAt = 0;
  }
}

static void draw(float e) {
  char buf[32];
  oled.clearBuffer();

  // Yellow strip: band name or toast
  oled.setFont(u8g2_font_7x14B_tr);
  if (millis() < toastUntil) oled.drawStr(0, 12, toast);
  else oled.drawStr(0, 12, hasSignal ? BANDS[band].name : "NO SIGNAL");

  // Big smoothed RSSI
  oled.setFont(u8g2_font_logisoso16_tr);
  if (hasSignal) snprintf(buf, sizeof(buf), "%.0f dBm", e);
  else snprintf(buf, sizeof(buf), "-- dBm");
  oled.drawStr(0, 36, buf);

  // Raw last value
  oled.setFont(u8g2_font_6x10_tr);
  snprintf(buf, sizeof(buf), "raw %d", hasSignal ? lastRssi : 0);
  oled.drawStr(84, 26, buf);
  snprintf(buf, sizeof(buf), "a=%.2f", ALPHAS[alphaIdx]);
  oled.drawStr(84, 36, buf);

  // Strength bar: -100 .. -40 dBm
  int w = hasSignal ? (int)((e + 100.0f) / 60.0f * 128.0f) : 0;
  if (w < 0) w = 0;
  if (w > 128) w = 128;
  oled.drawFrame(0, 40, 128, 6);
  oled.drawBox(0, 40, w, 6);

  snprintf(buf, sizeof(buf), "%.0f/s loss %.0f%% tx %.1f", pktRate, lossPct,
           beaconTxQdbm / 4.0f);
  oled.drawStr(0, 55, buf);
  snprintf(buf, sizeof(buf), "marks %lu %s", (unsigned long)markCount,
           beaconLr ? "LR" : "");
  oled.drawStr(0, 64, buf);

  oled.sendBuffer();
}

static void printHelp() {
  Serial.println("Commands: d = dump log, C = clear log, h = help");
}

// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n=== CRASH LANDING SEEKER (range test) ===");

  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);
  btnA.begin(PIN_BTN_A);
  btnB.begin(PIN_BTN_B);

  Wire.begin(PIN_SDA, PIN_SCL);
  oled.setBusClock(400000);
  oled.begin();

  if (!LittleFS.begin(true)) Serial.println("[log] LittleFS mount FAILED");
  countMarks();
  Serial.printf("[log] %lu marks already stored\n", (unsigned long)markCount);

  if (radioBegin()) esp_now_register_recv_cb(onRecv);
  printHelp();
}

void loop() {
  uint32_t now = millis();
  btnA.update();
  btnB.update();

  // Hold A+B 3 s -> clear log (once per hold)
  if (btnA.isDown() && btnB.isDown()) {
    if (clearArmed && btnA.heldMs() > 3000 && btnB.heldMs() > 3000) {
      clearLog();
      clearArmed = false;
    }
    btnA.shortReleased();  // swallow events from the combo
    btnB.shortReleased();
  } else {
    if (!btnA.isDown() && !btnB.isDown()) clearArmed = true;
    if (btnA.shortReleased() && clearArmed) saveMark();
    if (btnB.shortReleased() && clearArmed) {
      alphaIdx = (alphaIdx + 1) % NUM_ALPHAS;
      char t[24];
      snprintf(t, sizeof(t), "SMOOTH a=%.2f", ALPHAS[alphaIdx]);
      showToast(t);
    }
  }

  // Signal state
  float e;
  uint32_t lastRx;
  portENTER_CRITICAL(&mux);
  e = ema;
  lastRx = lastRxMs;
  portEXIT_CRITICAL(&mux);
  hasSignal = lastRx && (now - lastRx < SIGNAL_TIMEOUT_MS);
  if (hasSignal) updateBand(e);
  else band = 0;

  // Packet rate / loss, once per second
  if (now - lastRateMs >= 1000) {
    uint32_t rx, lost;
    portENTER_CRITICAL(&mux);
    rx = rxTotal; lost = lostTotal;
    portEXIT_CRITICAL(&mux);
    uint32_t dRx = rx - rateRx, dLost = lost - rateLost;
    float dt = (now - lastRateMs) / 1000.0f;
    pktRate = dRx / dt;
    lossPct = (dRx + dLost) ? 100.0f * dLost / (dRx + dLost) : (hasSignal ? 0 : 100);
    rateRx = rx; rateLost = lost; lastRateMs = now;
  }

  updateLed(e);

  if (now - lastDrawMs >= 150) {
    lastDrawMs = now;
    draw(e);
  }

  // Serial commands
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'd') dumpLog();
    else if (c == 'C') clearLog();
    else if (c == 'h') printHelp();
  }
}
