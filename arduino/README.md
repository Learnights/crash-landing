CRASH LANDING - Arduino IDE version
===================================

Three sketches (four with the C3 beacon option). Open each one's .ino file in the Arduino IDE.

  CL_HardwareTest  - run this FIRST on each board. No radio; checks the OLED,
                     LED and buttons. Same sketch works on both boards.
  CL_Beacon        - beacon firmware for the ESP32-S3
  CL_Seeker        - seeker firmware for the XIAO ESP32C3
  CL_Hub           - PRODUCTION beacon/hub for the ESP32-S3: runs the game,
                     plays the claim fanfare (MAX98357A + speakers) and serves
                     the phone dashboard. Board ESP32S3 Dev Module, USB CDC On
                     Boot ENABLED, upload through the LEFT (native USB) port.
                     Keep all its files (game.h, protocol.h, sound.h,
                     dashboard.h) in the CL_Hub folder next to CL_Hub.ino.
                     Dashboard: join the hidden Wi-Fi "CrashLanding-Hub"
                     (password tx9escape), open http://192.168.4.1
  CL_Scanner       - PRODUCTION scanner firmware for every XIAO ESP32C3.
                     Board XIAO_ESP32C3, USB CDC On Boot Enabled. Keep
                     protocol.h next to CL_Scanner.ino (same file as the hub's).
                     Power on holding the trigger to pick a name.
                     Replaces CL_UIMockup / CL_UIMockupLive.
  CL_RangeTest     - range test on scanner hardware against the running hub:
                     signal, packets/s, loss, worst/best; buzzes when lost.

One-time setup
--------------
1. Boards Manager: install "esp32 by Espressif Systems", version 3.0 or newer.
2. Library Manager: install "U8g2" by olikraus.

Board settings (Tools menu)
---------------------------
ESP32-S3 (beacon):
  Board:             ESP32S3 Dev Module
  USB CDC On Boot:   Disabled
  Flash Size:        8MB
  PSRAM:             Disabled (not needed)
  Port:              the COM port (the right-hand USB-C, next to the CH343 chip)

XIAO ESP32C3 (seeker):
  Board:             XIAO_ESP32C3
  USB CDC On Boot:   Enabled
  Partition Scheme:  Default (leave as is - the log needs its storage area)
  Port:              the XIAO's port

Serial Monitor: 115200 baud for both.

If the XIAO won't upload: hold its B (boot) button, tap R (reset), release B,
then upload again.

C3 beacon option
----------------
CL_Beacon now also builds for a XIAO ESP32C3. Wire the second XIAO exactly like
the seeker (OLED D4/D5, A = D2 pause, B = D3 TX power, LED = D10), select board
XIAO_ESP32C3 with USB CDC On Boot = Enabled, and upload CL_Beacon. Pins are
picked automatically from the board you select.

Windows notes
-------------
Ports show as COM3, COM4, ... Plug one board in at a time to see which is which.
The CH343 (S3 "COM" port) driver usually installs itself through Windows Update.
