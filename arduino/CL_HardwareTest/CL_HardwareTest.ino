// ============================================================================
// CRASH LANDING - breadboard hardware test (no radio)
// Works on both boards: picks pins automatically for ESP32-S3 or ESP32-C3.
//
// What it checks:
//   1. I2C scan -> prints every device found (OLED should be 0x3C or 0x3D)
//   2. OLED     -> shows live button states
//   3. LED      -> blinks once per second
//   4. Buttons  -> "A: DOWN" / "B: DOWN" on screen and serial when pressed
// ============================================================================
#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>

#if defined(CONFIG_IDF_TARGET_ESP32S3)
  #define BOARD_NAME "S3 BEACON"
  static const uint8_t PIN_SDA = 8, PIN_SCL = 9;
  static const uint8_t PIN_BTN_A = 5, PIN_BTN_B = 4, PIN_LED = 6;
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
  #define BOARD_NAME "C3 SEEKER"
  static const uint8_t PIN_SDA = 6, PIN_SCL = 7;     // D4 / D5
  static const uint8_t PIN_BTN_A = 4, PIN_BTN_B = 5; // D2 / D3
  static const uint8_t PIN_LED = 10;                 // D10
#else
  #error "This test is for the ESP32-S3 or ESP32-C3"
#endif

U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
static uint8_t oledAddr = 0;
static bool lastA = HIGH, lastB = HIGH;

static void scanI2C() {
  Serial.printf("I2C scan on SDA=%d SCL=%d ...\n", PIN_SDA, PIN_SCL);
  int found = 0;
  for (uint8_t a = 1; a < 127; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) {
      Serial.printf("  found device at 0x%02X\n", a);
      if (a == 0x3C || a == 0x3D) oledAddr = a;
      found++;
    }
  }
  if (!found) Serial.println("  NOTHING found - check OLED power, GND, SDA/SCL (try swapping)");
  else if (!oledAddr) Serial.println("  devices found, but none at 0x3C/0x3D");
}

void setup() {
  Serial.begin(115200);
  delay(1500);  // time to open the serial monitor (XIAO native USB)
  Serial.printf("\n=== HARDWARE TEST: %s ===\n", BOARD_NAME);

  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_BTN_A, INPUT_PULLUP);
  pinMode(PIN_BTN_B, INPUT_PULLUP);

  Wire.begin(PIN_SDA, PIN_SCL);
  scanI2C();

  if (oledAddr) {
    oled.setI2CAddress(oledAddr * 2);  // U8g2 wants the 8-bit address
    oled.begin();
    Serial.printf("OLED started at 0x%02X\n", oledAddr);
  }
  Serial.println("LED should blink 1x per second. Press the buttons.");
}

void loop() {
  uint32_t now = millis();
  digitalWrite(PIN_LED, (now / 500) % 2);

  bool a = digitalRead(PIN_BTN_A), b = digitalRead(PIN_BTN_B);
  if (a != lastA) { Serial.printf("Button A %s\n", a == LOW ? "PRESSED" : "released"); lastA = a; }
  if (b != lastB) { Serial.printf("Button B %s\n", b == LOW ? "PRESSED" : "released"); lastB = b; }

  if (oledAddr) {
    char buf[24];
    oled.clearBuffer();
    oled.setFont(u8g2_font_7x14B_tr);
    oled.drawStr(0, 12, BOARD_NAME);
    oled.setFont(u8g2_font_6x10_tr);
    snprintf(buf, sizeof(buf), "OLED @ 0x%02X", oledAddr);
    oled.drawStr(0, 28, buf);
    oled.drawStr(0, 40, a == LOW ? "A: DOWN" : "A: up");
    oled.drawStr(64, 40, b == LOW ? "B: DOWN" : "B: up");
    oled.drawStr(0, 52, (now / 500) % 2 ? "LED: ON" : "LED: off");
    snprintf(buf, sizeof(buf), "up %lus", (unsigned long)(now / 1000));
    oled.drawStr(0, 63, buf);
    oled.sendBuffer();
  }
  delay(20);
}
