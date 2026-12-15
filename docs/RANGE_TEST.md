# Crash Landing: outdoor range test

One PlatformIO project, two builds:

| Env | Board | Upload port |
|---|---|---|
| `beacon_s3` | ESP32-S3 DevKitC-1 clone (N8R2) | **COM** USB-C port |
| `seeker_c3` | Seeed XIAO ESP32C3 | its USB-C port |

In VS Code, pick the env with the **env:** selector in the bottom status bar, then **Upload**.
Flash the beacon first, then the seeker.

## Wiring

**Beacon (S3):** OLED SDA 8 / SCL 9, Button B (TX power) GPIO 4, Button A (pause) GPIO 5,
LED GPIO 6 → 330 Ω → GND. Power from a USB power bank. Let the antenna end hang off the breadboard.

**Seeker (XIAO C3):** OLED SDA D4 / SCL D5, Button A (mark) D2, Button B (smoothing) D3,
LED D10 → 330 Ω → GND. LiPo on the BAT pads through a switch. Antenna attached.

## Controls

**Beacon**
- B: cycle TX power (2 → 21 dBm). Remembered across reboots.
- A: pause / resume pings. The seeker should show NO SIGNAL within 1.5 s.

**Seeker**
- A: **MARK**. Saves one log line with the average, min and max signal over the last 3 s.
- B: cycle smoothing (a = 0.10 / 0.20 / 0.40). Lower is steadier but slower to react.
- Hold A + B for 3 s: clear the log.
- Serial monitor: `d` dumps the log as CSV, `C` clears it.

The LED blinks faster as the signal gets stronger and stays solid at ON FIRE.
That is the same timing the haptic motor will use.

## Field procedure

1. Hang the beacon about 1 m up, antenna end clear. Note the TX power it shows.
2. Hold the seeker at chest height, antenna up. Clear the log.
3. Walk straight out from the beacon. Every 5 paces (or 5 m), stand still for 3 s and press **A**.
   Keep the mark numbers in step with distance: mark 1 = 5 m, mark 2 = 10 m, and so on.
4. Keep going until NO SIGNAL, and press A there too.
5. Walk back and repeat at another TX power (beacon B), or another direction
   (dense trees vs open). Jot down which marks belong to which run.
6. Back home, open the serial monitor, press `d`, and paste the CSV back to me.

Useful extra runs:
- **Body block:** at one fixed distance, press A facing the beacon, then again with your back to it.
- **Long Range mode:** set `USE_LR_MODE 1` in `src/common/config.h`, reflash **both** boards, repeat one run.

The band thresholds in `seeker_main.cpp` (COLD / COOL / WARM / HOT / ON FIRE) are placeholders.
The test data is what replaces them.
