// ============================================================================
// CRASH LANDING - controller UI hardware test (XIAO ESP32C3)
//
//   Haptic   : 3 short buzzes at start-up, a buzz on every button press,
//              and a steady buzz while the TRIGGER is held (D10)
//   OLED     : scrolling message (blue area), last input in the yellow strip
//   Inputs   : every press / release printed to the Serial Monitor (115200)
//
// Wiring:
//   D0  (GPIO2)  joystick LEFT        D7  (GPIO20) joystick UP
//   D2  (GPIO4)  TRIGGER (scanner)    D9  (GPIO9)  joystick DOWN
//   D3  (GPIO5)  joystick CENTER      D10 (GPIO10) haptic driver signal (or LED -> 330R -> GND)
//   D6  (GPIO21) joystick RIGHT (1k)  D4/D5        OLED SDA/SCL
//   Joystick VCC -> 3V3, GND + COM -> GND
//
// Board: XIAO_ESP32C3, USB CDC On Boot: Enabled
// ============================================================================
#include <Arduino.h>
#include <U8g2lib.h>
#include <Wire.h>

static const uint8_t PIN_SDA = 6;
static const uint8_t PIN_SCL = 7;
static const uint8_t PIN_HAPTIC = 10;

// Haptic strength 0-255. 255 = full. If the motor is fed straight from the
// battery (4.2 V when full) instead of 3V3, use about 180 (~70%).
static const uint8_t HAPTIC_DUTY = 255;
static const uint32_t PRESS_BUZZ_MS = 120;   // buzz length on each press

struct Input {
  const char *name;
  const char *label;  // XIAO pin / GPIO
  uint8_t pin;
  bool stable;        // HIGH = released (pull-up)
  bool lastRead;
  uint32_t changedAt;
  uint32_t pressedAt;
};

static Input inputs[] = {
    {"TRIGGER", "D2/GPIO4", 4, HIGH, HIGH, 0, 0},
    {"CENTER", "D3/GPIO5", 5, HIGH, HIGH, 0, 0},
    {"UP", "D7/GPIO20", 20, HIGH, HIGH, 0, 0},
    {"DOWN", "D9/GPIO9", 9, HIGH, HIGH, 0, 0},
    {"LEFT", "D0/GPIO2", 2, HIGH, HIGH, 0, 0},
    {"RIGHT", "D6/GPIO21", 21, HIGH, HIGH, 0, 0},
};
static const uint8_t NUM_INPUTS = sizeof(inputs) / sizeof(inputs[0]);

U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);

static const char *MESSAGE =
    "MAYDAY... MAYDAY... This is survivor unit 01. Hull integrity: questionable. "
    "Snacks: missing. Beacon signal: faint. Power: low. Trust: lower. "
    "If found, please share. (They won't.)        ";

static int scrollX = 128;
static int msgWidth = 0;
static uint32_t lastScroll = 0;
static char lastEvent[24] = "PRESS SOMETHING";
static uint32_t buzzUntil = 0;

static void printBanner() {
  Serial.println();
  Serial.println("=== CRASH LANDING : UI HARDWARE TEST ===");
  Serial.println("Press each joystick direction, the center, and the trigger. Each press buzzes.");
  Serial.println("Each should print PRESSED and released (with hold time).");
  Serial.println("Idle state of every input (should all be 'up'):");
  for (uint8_t i = 0; i < NUM_INPUTS; i++) {
    Serial.printf("  %-8s %-10s %s\n", inputs[i].name, inputs[i].label,
                  digitalRead(inputs[i].pin) == LOW ? "DOWN  <-- stuck or miswired?" : "up");
  }
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  delay(1500);  // time for the Serial Monitor to connect

  pinMode(PIN_HAPTIC, OUTPUT);
  analogWrite(PIN_HAPTIC, 0);
  for (uint8_t i = 0; i < NUM_INPUTS; i++) {
    pinMode(inputs[i].pin, INPUT_PULLUP);
    inputs[i].stable = inputs[i].lastRead = digitalRead(inputs[i].pin);
  }

  Wire.begin(PIN_SDA, PIN_SCL);
  oled.setBusClock(400000);
  oled.begin();
  oled.setFont(u8g2_font_logisoso16_tr);
  msgWidth = oled.getStrWidth(MESSAGE);

  printBanner();

  // Start-up check: three short buzzes
  for (int i = 0; i < 3; i++) {
    analogWrite(PIN_HAPTIC, HAPTIC_DUTY); delay(80);
    analogWrite(PIN_HAPTIC, 0); delay(120);
  }
  Serial.println("Haptic: you should have felt 3 short buzzes at start-up.");
}

void loop() {
  uint32_t now = millis();

  // ---- Inputs (debounced) ----
  for (uint8_t i = 0; i < NUM_INPUTS; i++) {
    Input &in = inputs[i];
    bool r = digitalRead(in.pin);
    if (r != in.lastRead) { in.lastRead = r; in.changedAt = now; }
    if (now - in.changedAt > 25 && r != in.stable) {
      in.stable = r;
      if (r == LOW) {
        in.pressedAt = now;
        Serial.printf("%-8s PRESSED   (%s)\n", in.name, in.label);
        snprintf(lastEvent, sizeof(lastEvent), "%s", in.name);
        buzzUntil = now + PRESS_BUZZ_MS;  // buzz on every press
      } else {
        Serial.printf("%-8s released  after %lu ms\n", in.name,
                      (unsigned long)(now - in.pressedAt));
      }
    }
  }

  // ---- Haptic: short buzz on any press, steady while TRIGGER is held ----
  bool triggerHeld = inputs[0].stable == LOW;  // inputs[0] = TRIGGER
  analogWrite(PIN_HAPTIC, (triggerHeld || now < buzzUntil) ? HAPTIC_DUTY : 0);

  // ---- OLED ----
  if (now - lastScroll >= 16) {
    lastScroll = now;
    scrollX -= 2;
    if (scrollX < -msgWidth) scrollX = 128;

    oled.clearBuffer();

    // Yellow strip: live input state
    oled.setFont(u8g2_font_7x14B_tr);
    bool anyDown = false;
    for (uint8_t i = 0; i < NUM_INPUTS; i++) {
      if (inputs[i].stable == LOW) {
        oled.drawStr(0, 12, inputs[i].name);
        anyDown = true;
        break;
      }
    }
    if (!anyDown) {
      oled.setFont(u8g2_font_6x10_tr);
      oled.drawStr(0, 11, "last:");
      oled.drawStr(34, 11, lastEvent);
    }

    // Blue area: scrolling message
    oled.setFont(u8g2_font_logisoso16_tr);
    oled.drawStr(scrollX, 46, MESSAGE);

    oled.sendBuffer();
  }

  // 'h' in the Serial Monitor reprints the banner + idle states
  if (Serial.available() && Serial.read() == 'h') printBanner();
}
