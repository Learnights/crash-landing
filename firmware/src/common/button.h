#pragma once
#include <Arduino.h>

// Debounced active-low button (wired from pin to GND, internal pull-up).
class Button {
 public:
  void begin(uint8_t pin) {
    pin_ = pin;
    pinMode(pin_, INPUT_PULLUP);
    stable_ = lastRead_ = digitalRead(pin_);
  }

  void update() {
    bool r = digitalRead(pin_);
    uint32_t now = millis();
    if (r != lastRead_) {
      lastRead_ = r;
      changedAt_ = now;
    }
    if (now - changedAt_ > 25 && r != stable_) {
      stable_ = r;
      if (stable_ == LOW) {
        pressedAt_ = now;
        pressEvt_ = true;
      } else {
        lastHeld_ = now - pressedAt_;
        releaseEvt_ = true;
      }
    }
  }

  bool isDown() const { return stable_ == LOW; }
  uint32_t heldMs() const { return isDown() ? millis() - pressedAt_ : 0; }

  // One-shot events
  bool pressed() { bool e = pressEvt_; pressEvt_ = false; return e; }
  // Released after a short press (< 800 ms)
  bool shortReleased() {
    if (!releaseEvt_) return false;
    releaseEvt_ = false;
    return lastHeld_ < 800;
  }

 private:
  uint8_t pin_ = 0;
  bool stable_ = HIGH, lastRead_ = HIGH;
  uint32_t changedAt_ = 0, pressedAt_ = 0, lastHeld_ = 0;
  bool pressEvt_ = false, releaseEvt_ = false;
};
