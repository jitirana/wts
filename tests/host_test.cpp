// Host test of WTS.ino: compiles the sketch on a PC with stub Arduino headers
// (tests/stubs) and checks the logic that does not need the hardware.
//   sh tests/run.sh        (must end with "all tests passed")
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "Arduino.h"
#include "SoftwareSerial.h"
#include "JTEncode.h"

// ---- stubs ---------------------------------------------------------------
static uint32_t fake_ms = 1000;
static long fake_random = 0;
static uint32_t last_word = 0xFFFFFFFF;
static uint8_t shifted[5];
static uint8_t shifted_n = 0;
static int pa_state = -1;

void digitalWrite(uint8_t pin, uint8_t v) {
  if (pin == 12) pa_state = v;
  if (pin == 9 && v == 1 && shifted_n == 5) {          // FQ_UD pulse: word latched
    last_word = (uint32_t)shifted[0] | ((uint32_t)shifted[1] << 8) |
                ((uint32_t)shifted[2] << 16) | ((uint32_t)shifted[3] << 24);
    shifted_n = 0;
  }
}
void pinMode(uint8_t, uint8_t) {}
void shiftOut(uint8_t, uint8_t, uint8_t, uint8_t b) { if (shifted_n < 5) shifted[shifted_n++] = b; }
uint32_t millis() { return fake_ms; }
uint32_t micros() { return fake_ms * 1000UL; }
void delay(uint32_t) {}
int analogRead(uint8_t) { return 0; }
long random(long) { return fake_random; }
void randomSeed(unsigned long) {}
void SerialT::begin(long) {}
template <class T> void SerialT::print(T) {}
template <class T> void SerialT::println(T) {}
void SerialT::println() {}
SerialT Serial;
SoftwareSerial::SoftwareSerial(uint8_t, uint8_t) {}
void SoftwareSerial::begin(long) {}
int SoftwareSerial::available() { return 0; }
int SoftwareSerial::read() { return 0; }
bool SoftwareSerial::listen() { return true; }
bool SoftwareSerial::stopListening() { return true; }
void JTEncode::wspr_encode(const char *, const char *, const uint8_t, uint8_t *b) {
  for (int i = 0; i < WSPR_SYMBOL_COUNT; i++) b[i] = i % 4;
}

#include "../WTS/WTS.ino"

// ---- helpers ---------------------------------------------------------------
static void withChecksum(char *s) {
  unsigned char c = 0;
  char *p = s + 1;
  while (*p != '*') c ^= (unsigned char)*p++;
  sprintf(p + 1, "%02X", c);
}

static void feed(const char *sentence) {
  char buf[100];
  strcpy(buf, sentence);
  withChecksum(buf);
  processNmeaLine(buf);
}

#define OK(name) printf("ok   %s\n", name)

int main() {
  setup();
  gpsWarmupMs = 0;                                       // warm-up is tested at the end

  // no carrier at boot: the DDS idles at 0 Hz and the amplifier is off
  assert(last_word == 0 && pa_state == 0);
  OK("no carrier and amplifier off at boot");

  // tone words: 4 tones 375/256 Hz apart, starting at WSPR_TX_HZ
  for (int s = 0; s < 4; s++) {
    double f = (double)toneWord[s] * REF_CLOCK_HZ / 4294967296.0;
    double want = WSPR_TX_HZ + s * 375.0 / 256.0;
    assert(fabs(f - want) < 0.03);
  }
  OK("tone frequencies within 0.03 Hz");

  // band: the whole signal must stay in the WSPR window and in the licence
  // class C segment of 40 m (7.000-7.047 MHz)
  assert(WSPR_TX_HZ - 100 >= 7040000UL && WSPR_TX_HZ + 100 <= 7040200UL);
  assert(WSPR_TX_HZ + 6 < 7047000UL);
  OK("40 m: signal inside 7.0400-7.0402 MHz (class C segment)");

  // NMEA: empty fields keep their place; checksum; RMC 'V' clears the fix
  feed("$GPRMC,123519.00,A,0639.42,S,03859.48,W,0.1,0.0,041226,,,A*00");
  feed("$GPGGA,123519.00,0639.42,S,03859.48,W,1,07,1.2,264.0,M,-10.0,M,,*00");
  assert(rmcValid && rmcSecondsOfDay == 12 * 3600 + 35 * 60 + 19);
  assert(ggaValid && ggaQuality == 1 && satellites == 7 && gpsSynchronized());
  char bad[] = "$GPRMC,123519.00,A,0639.42,S,03859.48,W,0.1,0.0,041226,,,A*00";
  rmcValid = false;
  processNmeaLine(bad);                                  // wrong checksum
  assert(!rmcValid);
  feed("$GNRMC,123519.00,A,0639.42,S,03859.48,W,0.1,0.0,041226,,,A*00");
  assert(rmcValid);                                      // $GN... talker accepted
  feed("$GPRMC,123520.00,V,,,,,,,041226,,,N*00");
  assert(!rmcValid);
  OK("NMEA parsing (empty fields, checksum, GN talker, no fix)");

  // schedule: next even minute + 1 s, counting the NMEA latency
  feed("$GPRMC,123519.00,A,0639.42,S,03859.48,W,0.1,0.0,041226,,,A*00");
  scheduleArmed = false;
  armNextSlot();
  assert(scheduleArmed && scheduledUtcSeconds == 12 * 3600 + 36 * 60 + 1);
  assert(scheduledStartMillis - fake_ms == 42000 - NMEA_LATENCY_MS);
  OK("next slot at the even minute + 1 s");

  // slot skipped by the draw: nothing transmitted, next slot armed
  fake_ms = scheduledStartMillis;
  fake_random = 99;                                      // >= TX_PERCENT
  feed("$GPRMC,123601.00,A,0639.42,S,03859.48,W,0.1,0.0,041226,,,A*00");
  feed("$GPGGA,123601.00,0639.42,S,03859.48,W,1,07,1.2,264.0,M,-10.0,M,,*00");
  loop();                                                // skips the slot
  assert(!txActive && !scheduleArmed);
  loop();                                                // arms the next one
  assert(!txActive && scheduleArmed && scheduledUtcSeconds == 12 * 3600 + 38 * 60 + 1);
  OK("slot skipped by the draw, next one armed");

  // slot drawn: 162 symbols, amplifier on during TX, back to 0 Hz after
  fake_ms = scheduledStartMillis;
  fake_random = 0;
  feed("$GPRMC,123801.00,A,0639.42,S,03859.48,W,0.1,0.0,041226,,,A*00");
  feed("$GPGGA,123801.00,0639.42,S,03859.48,W,1,07,1.2,264.0,M,-10.0,M,,*00");
  loop();
  assert(txActive && pa_state == 1 && last_word == toneWord[0]);
  uint32_t start = fake_ms;
  int sent = 1;
  while (txActive) {
    fake_ms += 1;
    uint32_t before = last_word;
    uint16_t idx = txIndex;
    loop();
    if (txIndex != idx) sent++;
    (void)before;
  }
  uint32_t duration = fake_ms - start;
  assert(sent == WSPR_SYMBOL_COUNT);
  assert(duration >= 110592 - 2 && duration <= 110592 + 2);   // 162 * 8192/12000 s
  assert(last_word == 0 && pa_state == 0);
  OK("transmission: 162 symbols in 110.6 s, amplifier off and 0 Hz after");

  // NMEA jitter right after a skipped slot must not re-arm (and redraw) that slot
  feed("$GPRMC,123955.00,A,0639.42,S,03859.48,W,0.1,0.0,041226,,,A*00");
  feed("$GPGGA,123955.00,0639.42,S,03859.48,W,1,07,1.2,264.0,M,-10.0,M,,*00");
  loop();
  assert(scheduleArmed && scheduledUtcSeconds == 12 * 3600 + 40 * 60 + 1);
  fake_ms = scheduledStartMillis;
  fake_random = 99;
  feed("$GPRMC,123959.00,A,0639.42,S,03859.48,W,0.1,0.0,041226,,,A*00");   // sentence 2 s "old"
  feed("$GPGGA,123959.00,0639.42,S,03859.48,W,1,07,1.2,264.0,M,-10.0,M,,*00");
  loop();                                                // skips 12:40:01
  assert(!txActive && !scheduleArmed);
  loop();                                                // must arm 12:42:01, not 12:40:01 again
  assert(scheduleArmed && scheduledUtcSeconds == 12 * 3600 + 42 * 60 + 1);
  OK("a skipped slot is never drawn twice (NMEA jitter)");

  // warm-up after the first fix: no transmission for gpsWarmupMs, then normal
  firstFixSeen = false;
  gpsWarmupMs = 15UL * 60UL * 1000UL;
  fake_random = 0;                                       // the draw would always say "transmit"
  feed("$GPRMC,124155.00,A,0639.42,S,03859.48,W,0.1,0.0,041226,,,A*00");
  feed("$GPGGA,124155.00,0639.42,S,03859.48,W,1,07,1.2,264.0,M,-10.0,M,,*00");
  loop();                                                // first fix seen, 12:42:01 still armed
  assert(firstFixSeen && gpsWarmingUp());
  uint32_t fixMs = firstFixMs;
  int txDuringWarmup = 0, txAfter = 0;
  for (int slot = 0; slot < 10; slot++) {               // 12:42 ... 13:00
    if (!scheduleArmed) loop();
    fake_ms = scheduledStartMillis;
    char rmc[100], gga[100];
    uint32_t t = scheduledUtcSeconds;
    sprintf(rmc, "$GPRMC,%02u%02u%02u.00,A,0639.42,S,03859.48,W,0.1,0.0,041226,,,A*00",
            (unsigned)(t / 3600), (unsigned)(t % 3600 / 60), (unsigned)(t % 60));
    sprintf(gga, "$GPGGA,%02u%02u%02u.00,0639.42,S,03859.48,W,1,07,1.2,264.0,M,-10.0,M,,*00",
            (unsigned)(t / 3600), (unsigned)(t % 3600 / 60), (unsigned)(t % 60));
    feed(rmc); feed(gga);
    bool warm = (uint32_t)(fake_ms - fixMs) < gpsWarmupMs;
    loop();
    if (txActive) {
      (warm ? txDuringWarmup : txAfter)++;
      while (txActive) { fake_ms += 1; loop(); }
      feed(rmc); feed(gga);                              // fresh fix after TX
    }
    loop();
  }
  assert(txDuringWarmup == 0 && txAfter > 0);
  OK("no transmission in the first 15 min after the first fix");

  printf("all tests passed\n");
  return 0;
}
