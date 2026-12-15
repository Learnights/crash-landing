# Hardware

## Controller (final layout): Seeed XIAO ESP32C3

| Pin | GPIO | Connects to | Notes |
|---|---|---|---|
| D0 | 2 | Joystick LEFT | Strapping pin; don't hold at power-on |
| D1 | 3 | Battery sense | BAT+ → 220 kΩ → D1 → 220 kΩ → GND, 0.1 µF to GND; ADC1, unaffected by the radio |
| **D2** | **4** | **Trigger (scanner)** | Safe to hold at power-on (player select), wakes from deep sleep |
| D3 | 5 | Joystick CENTER | Wakes from deep sleep |
| D4 / D5 | 6 / 7 | OLED SDA / SCL | I2C, OLED at 0x3C |
| D6 | 21 | Joystick RIGHT via 1 kΩ | Pin outputs boot log at power-on, so the series resistor protects it |
| D7 | 20 | Joystick UP | |
| D8 | 8 | free | Strapping pin |
| D9 | 9 | Joystick DOWN | BOOT pin; holding DOWN at power-on enters flash mode (harmless) |
| D10 | 10 | Haptic driver | PN2222 base via 1 kΩ (or AO3400 gate); 1N4148 across motor; 100 µF + 0.1 µF on 3V3 |

Only GPIO 0–5 can wake the C3 from deep sleep.

**5-way joystick module:** VCC → 3V3 (must be powered: its pull-ups link all lines together if VCC
floats), GND and COM → GND. The always-on PWR LED draws 1–3 mA; desolder it for the final build, or use
the bare switch. A/B/C/D silkscreen labels don't map reliably to directions; check with the test sketch.

**Haptic:** 10×3 mm coin ERM, powered from the 3V3 rail so strength stays constant as the battery drains.

**Battery:** LiPo on the XIAO BAT+/BAT− pads through the rocker switch; charges over USB-C. Use cells
with protection circuits. 1000 mAh fits but is bulky; 400–600 mAh lasts days with deep sleep.

**Antenna:** keep the U.FL antenna attached and mounted the same way in every unit, or signal readings
will differ between controllers. Per-unit calibration offset planned anyway.

## Range-test seeker (current breadboard): XIAO ESP32C3

OLED D4/D5, Button A (mark) D2, Button B (smoothing) D3, LED D10 → 330 Ω → GND. The UI mockup moves to
the controller layout above.

## Beacon / hub: ESP32-S3 DevKitC-1 clone (YD-ESP32-S3, N8R2)

| Pin | Use |
|---|---|
| GPIO 8 / 9 | OLED SDA / SCL |
| GPIO 4 | Button B (TX power) |
| GPIO 5 | Button A (pause) |
| GPIO 6 | Ping LED → 330 Ω → GND |
| GPIO 15 / 16 / 17 / 18 | Reserved: MAX98357A BCLK / LRC / DIN / SD |

Avoid: 0, 3, 45, 46 (strapping), 19/20 (native USB), 43/44 (UART), 35–37 (PSRAM), 48 (onboard RGB).

**Lessons learned with this board:**
- The right-hand (CH343 "COM") USB-C port never enumerated: likely a bad joint. Use the **left (native
  USB) port**: shows as `VID_303A&PID_1001`. Arduino IDE: ESP32S3 Dev Module, Flash 8MB,
  **USB CDC On Boot: Enabled**.
- Uploads failed from the Mac, worked from the Windows PC.
- **Power it from a USB power bank.** The AMS1117 regulator can't run from a LiPo, and 5Vin needs 5 V.
  A weak USB source made it freeze about 1 s after boot (TX current spikes).
- The beacon firmware also builds for a spare XIAO C3 (same wiring as the seeker) as a fallback.

## Beacon speaker

MAX98357A I2S amp straight from battery/3V3 rail; 3 W 8 Ω JST-PH speaker. GAIN → VIN (6 dB) or
100 kΩ to VIN (3 dB). SD pin on a GPIO so the amp can be shut down.

## Parts on hand / to order

- 7× XIAO ESP32C3 (6 controllers + spare), 1× ESP32-S3 N8R2
- 0.96" SSD1306 two-colour OLEDs (ordered 2× 5-pack)
- 5-way navigation modules (on hand)
- 10×3 mm coin ERM motors (on hand)
- 4× 3 W 8 Ω speakers JST-PH2.0 (on hand)
- To get: lever microswitches (triggers), rocker switches, PN2222 / 1N4148, MAX98357A (beacon),
  protected LiPos, optional ESP32-C3 Super Minis for bonus boxes
