// ============================================================================
// CRASH LANDING - hub sounds through a MAX98357A I2S amplifier
//
// Sounds are synthesised on the fly in their own task, so the game never waits
// for them. The amp gets a constant stream (silence between sounds), which
// avoids pops when a sound starts.
// ============================================================================
#pragma once
#include <Arduino.h>
#include <ESP_I2S.h>
#include <math.h>

namespace snd {

enum SoundId : uint8_t { SND_BOOT = 1, SND_CLAIM, SND_FIND, SND_TEST };
enum Voice : uint8_t { V_REST, V_BRASS, V_BEEP, V_ENGINE };

struct Note {
  uint8_t voice;
  uint16_t hz, hz2;  // hz2: end frequency for a sweep (0 = same as hz)
  uint16_t ms;
};

static const uint32_t RATE = 22050;

// Shuttle fanfare, then the launch roar. Played three times.
static const Note CLAIM[] = {
    {V_BRASS, 392, 0, 150}, {V_BRASS, 523, 0, 150}, {V_BRASS, 659, 0, 150},
    {V_BRASS, 784, 0, 420}, {V_REST, 0, 0, 70},     {V_BRASS, 659, 0, 160},
    {V_BRASS, 784, 0, 760}, {V_REST, 0, 0, 250},    {V_ENGINE, 110, 1100, 2000},
    {V_REST, 0, 0, 900},
};
static const Note BOOT[] = {{V_BEEP, 1047, 0, 70}, {V_REST, 0, 0, 40}, {V_BEEP, 1568, 0, 110}};
static const Note FIND[] = {{V_BEEP, 1400, 0, 120}, {V_REST, 0, 0, 60},
                            {V_BEEP, 1400, 0, 120}, {V_REST, 0, 0, 1200}};

static I2SClass i2s;
static QueueHandle_t queue;
static volatile bool stopFlag = false;
static volatile bool busy = false;
static volatile uint8_t volume = 60;  // 0-100
static bool ok = false;

static int16_t buf[256 * 2];  // stereo frames

static float envelope(uint32_t i, uint32_t n, uint32_t attack, uint32_t release) {
  if (i < attack) return (float)i / attack;
  if (i + release > n) return (float)(n - i) / release;
  return 1.0f;
}

// Plays one note; returns false if stopped.
static volatile uint8_t volCap = 100;  // per-sound limit (start-up chirp is quiet)

static bool playNote(const Note &nt) {
  uint32_t n = (uint32_t)nt.ms * RATE / 1000;
  uint8_t v = volume < volCap ? volume : volCap;
  float amp = (v / 100.0f) * (v / 100.0f) * 26000.0f;  // loudness curve
  float ph = 0;
  uint32_t i = 0;
  while (i < n) {
    if (stopFlag) return false;
    uint32_t chunk = n - i > 256 ? 256 : n - i;
    for (uint32_t k = 0; k < chunk; k++, i++) {
      float v = 0;
      if (nt.voice != V_REST) {
        float t = (float)i / n;
        float hz = nt.hz2 ? nt.hz + (nt.hz2 - nt.hz) * t * t : nt.hz;
        ph += 2.0f * PI * hz / RATE;
        if (ph > 2.0f * PI) ph -= 2.0f * PI;
        switch (nt.voice) {
          case V_BRASS:  // bright, a little like a trumpet
            v = (sinf(ph) + 0.5f * sinf(2 * ph) + 0.3f * sinf(3 * ph) + 0.15f * sinf(4 * ph)) /
                1.6f;
            v *= envelope(i, n, RATE / 60, RATE / 25) * (1.0f - 0.2f * t);
            break;
          case V_BEEP:
            v = sinf(ph) * envelope(i, n, RATE / 200, RATE / 100);
            break;
          case V_ENGINE: {  // rising roar with a wobble
            float sq = sinf(ph) + sinf(3 * ph) / 3 + sinf(5 * ph) / 5;
            float wob = 0.75f + 0.25f * sinf(2 * PI * 14.0f * i / RATE);
            v = sq * wob * 0.8f * envelope(i, n, RATE / 2, RATE / 3);
            break;
          }
        }
      }
      int16_t s = (int16_t)(v * amp);
      buf[k * 2] = s;
      buf[k * 2 + 1] = s;
    }
    i2s.write((uint8_t *)buf, chunk * 4);
  }
  return true;
}

static bool playSeq(const Note *seq, size_t count, uint8_t repeats) {
  for (uint8_t r = 0; r < repeats; r++)
    for (size_t k = 0; k < count; k++)
      if (!playNote(seq[k])) return false;
  return true;
}

static void task(void *) {
  memset(buf, 0, sizeof(buf));
  for (;;) {
    uint8_t id;
    if (xQueueReceive(queue, &id, 0) == pdTRUE) {
      stopFlag = false;
      busy = true;
      volCap = (id == SND_BOOT) ? 30 : 100;
      switch (id) {
        case SND_BOOT: playSeq(BOOT, 3, 1); break;
        case SND_CLAIM: playSeq(CLAIM, sizeof(CLAIM) / sizeof(CLAIM[0]), 3); break;
        case SND_TEST: playSeq(CLAIM, sizeof(CLAIM) / sizeof(CLAIM[0]), 1); break;
        case SND_FIND: playSeq(FIND, 4, 15); break;
      }
      busy = false;
    } else {
      memset(buf, 0, sizeof(buf));
      i2s.write((uint8_t *)buf, sizeof(buf));  // silence; blocks ~12 ms
    }
  }
}

inline bool begin(int bclk, int lrc, int din) {
  i2s.setPins(bclk, lrc, din);
  if (!i2s.begin(I2S_MODE_STD, RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO)) {
    Serial.println("[sound] I2S start FAILED");
    return false;
  }
  queue = xQueueCreate(4, 1);
  xTaskCreatePinnedToCore(task, "sound", 4096, nullptr, 2, nullptr, 1);
  ok = true;
  return true;
}

inline void play(uint8_t id) {
  if (!ok) return;
  stopFlag = true;  // interrupt whatever is playing
  xQueueReset(queue);
  xQueueSend(queue, &id, 0);
}
inline void stop() { stopFlag = true; if (ok) xQueueReset(queue); }
inline void setVolume(uint8_t v) { volume = v > 100 ? 100 : v; }
inline bool playing() { return busy; }

}  // namespace snd
