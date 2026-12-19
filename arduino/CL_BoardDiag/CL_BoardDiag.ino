// ============================================================================
// CRASH LANDING - bare XIAO ESP32C3 board diagnostic
//
// Run with NOTHING connected to the XIAO except USB.
// Board: XIAO_ESP32C3, USB CDC On Boot: Enabled. Serial Monitor 115200.
// Type 'r' in the Serial Monitor to run the tests again.
//
// Checks:
//   1. Chip info, flash, memory, last reset reason
//   2. Each pin D0-D10 can be pulled HIGH and LOW (stuck/shorted pin test)
//   3. No two pins are shorted together
//   4. Each pin can drive an output
//   5. Radio: Wi-Fi starts, scans for networks, ESP-NOW initialises
// ============================================================================
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_system.h>
#include <driver/gpio.h>

struct PinDef { const char *label; uint8_t gpio; };
static const PinDef PINS[] = {
    {"D0", 2}, {"D1", 3}, {"D2", 4}, {"D3", 5}, {"D4", 6}, {"D5", 7},
    {"D6", 21}, {"D7", 20}, {"D8", 8}, {"D9", 9}, {"D10", 10},
};
static const int NP = sizeof(PINS) / sizeof(PINS[0]);
static int failures = 0;

static const char *resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_SW: return "software reset";
    case ESP_RST_PANIC: return "CRASH (panic)";
    case ESP_RST_INT_WDT: return "interrupt watchdog";
    case ESP_RST_TASK_WDT: return "task watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "BROWNOUT (power dipped)";
    case ESP_RST_DEEPSLEEP: return "deep sleep wake";
    case ESP_RST_USB: return "USB reset";
    default: return "other";
  }
}

static void fail(const char *msg) { failures++; Serial.printf("   FAIL  %s\n", msg); }

static void testChip() {
  Serial.println("\n[1] CHIP");
  Serial.printf("   Model      %s rev %d, %d core(s), %lu MHz\n", ESP.getChipModel(),
                ESP.getChipRevision(), ESP.getChipCores(), (unsigned long)ESP.getCpuFreqMHz());
  Serial.printf("   Flash      %lu KB\n", (unsigned long)(ESP.getFlashChipSize() / 1024));
  Serial.printf("   Free heap  %lu KB\n", (unsigned long)(ESP.getFreeHeap() / 1024));
  Serial.printf("   Last reset %s\n", resetReason());
  Serial.printf("   Temp       %.1f C (rough, internal sensor)\n", temperatureRead());
}

static void testPulls() {
  Serial.println("\n[2] PULL-UP / PULL-DOWN  (each pin should read HIGH then LOW)");
  char buf[80];
  for (int i = 0; i < NP; i++) {
    uint8_t g = PINS[i].gpio;
    pinMode(g, INPUT_PULLUP); delay(5);
    int up = digitalRead(g);
    pinMode(g, INPUT_PULLDOWN); delay(5);
    int dn = digitalRead(g);
    pinMode(g, INPUT);
    if (g == 9 && up == HIGH && dn == HIGH) {
      // D9 is the BOOT pin: the XIAO has its own pull-up resistor on it, which the weak
      // internal pull-down can't overcome. Reading HIGH both ways is normal.
      Serial.printf("   ok    %-3s (GPIO%d) HIGH both ways = normal (board's BOOT pull-up)\n", PINS[i].label, g);
    } else if (up == HIGH && dn == LOW) {
      Serial.printf("   ok    %-3s (GPIO%d)\n", PINS[i].label, g);
    } else {
      snprintf(buf, sizeof(buf), "%-3s (GPIO%d) pullup=%d pulldown=%d -> %s", PINS[i].label, g, up, dn,
               (up == LOW && dn == LOW) ? "stuck LOW / shorted to GND?" :
               (up == HIGH && dn == HIGH) ? "stuck HIGH / shorted to 3V3?" : "odd");
      fail(buf);
    }
  }
}

static void testShorts() {
  Serial.println("\n[3] PIN-TO-PIN SHORTS  (drive one pin LOW, others must stay HIGH)");
  char buf[80];
  int found = 0;
  for (int i = 0; i < NP; i++) {
    for (int k = 0; k < NP; k++) pinMode(PINS[k].gpio, INPUT_PULLUP);
    pinMode(PINS[i].gpio, OUTPUT);
    digitalWrite(PINS[i].gpio, LOW);
    delay(3);
    for (int k = 0; k < NP; k++) {
      if (k == i) continue;
      if (digitalRead(PINS[k].gpio) == LOW && k > i) {
        snprintf(buf, sizeof(buf), "%s and %s appear shorted together", PINS[i].label, PINS[k].label);
        fail(buf);
        found++;
      }
    }
    pinMode(PINS[i].gpio, INPUT);
  }
  if (!found) Serial.println("   ok    no shorts between pins");
}

static void testOutputs() {
  Serial.println("\n[4] OUTPUT DRIVE  (pin drives HIGH/LOW against the opposite pull)");
  char buf[80];
  for (int i = 0; i < NP; i++) {
    uint8_t g = PINS[i].gpio;
    // Drive HIGH, read back via input buffer while output is active
    pinMode(g, OUTPUT);
    gpio_set_direction((gpio_num_t)g, GPIO_MODE_INPUT_OUTPUT);  // keep input buffer on for read-back
    digitalWrite(g, HIGH); delay(2);
    int h = digitalRead(g);
    digitalWrite(g, LOW); delay(2);
    int l = digitalRead(g);
    pinMode(g, INPUT);
    if (h == HIGH && l == LOW) Serial.printf("   ok    %-3s drives HIGH and LOW\n", PINS[i].label);
    else {
      snprintf(buf, sizeof(buf), "%s output stuck (high=%d low=%d)", PINS[i].label, h, l);
      fail(buf);
    }
  }
}

static void testRadio() {
  Serial.println("\n[5] RADIO");
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
  Serial.printf("   MAC        %s\n", WiFi.macAddress().c_str());
  int n = WiFi.scanNetworks();
  if (n < 0) fail("Wi-Fi scan failed");
  else {
    Serial.printf("   ok    Wi-Fi scan found %d network(s)\n", n);
    for (int i = 0; i < n && i < 5; i++)
      Serial.printf("         %-24s %4d dBm  ch %d\n", WiFi.SSID(i).c_str(), WiFi.RSSI(i), WiFi.channel(i));
    if (n == 0) Serial.println("         (0 found: is the antenna attached? any Wi-Fi nearby?)");
  }
  WiFi.scanDelete();
  if (esp_now_init() == ESP_OK) { Serial.println("   ok    ESP-NOW initialised"); esp_now_deinit(); }
  else fail("ESP-NOW init failed");
}

static void runAll() {
  failures = 0;
  Serial.println("\n================ XIAO ESP32C3 BOARD DIAGNOSTIC ================");
  Serial.println("Nothing should be connected except USB.");
  testChip();
  testPulls();
  testShorts();
  testOutputs();
  testRadio();
  Serial.println("\n===============================================================");
  if (failures == 0) Serial.println("RESULT: ALL TESTS PASSED - board looks healthy.");
  else Serial.printf("RESULT: %d FAILURE(S) - see FAIL lines above.\n", failures);
  Serial.println("Type 'r' to run again.");
}

void setup() {
  Serial.begin(115200);
  delay(2000);  // time for the Serial Monitor to connect
  runAll();
}

void loop() {
  if (Serial.available() && Serial.read() == 'r') runAll();
  delay(20);
}
