// =====================================================
// WTS - WSPR Transmitter System
// v0.5.0
// Arduino Nano + AD9850 (HC-SR08) + GPS NEO-6M (sem PPS)
//
// Changes from v0.3.2:
// - no carrier at boot: the DDS idles at 0 Hz (warm, no RF)
// - transmits in a random share of the 2-minute slots (TX_PERCENT)
// - starts at second 1 of the even minute, with NMEA_LATENCY_MS to
//   compensate the delay of the NMEA sentences (no PPS pin)
// - REF_CLOCK_HZ is the calibration constant of the 125 MHz oscillator
// - PA_ENABLE_PIN switches an amplifier on only while transmitting
// - the four tone words are computed once at start
// - POWER_DBM is checked at compile time (WSPR accepts 0, 3, 7, 10, 13...)
// v0.4.1: one draw per slot (NMEA jitter re-armed a skipped slot and drew it
//         again, so far more than TX_PERCENT of the slots were transmitted)
// v0.4.2: no transmission in the first GPS_WARMUP_MS after the first fix: a
//         cold NEO-6M reports UTC with its firmware's old leap-second count
//         (about 3 s off) until it has received the UTC parameters (up to
//         12.5 min); the first spot after power-on showed DT -2.8 s
// v0.5.0: 40 m (7.0401 MHz). The licence class C allows 7.000-7.047 MHz but
//         not 20 m (Anatel Ato 926/2024). REF_CLOCK_HZ is per oscillator, so
//         the 20 m calibration still applies.
// =====================================================

#include <Arduino.h>
#include <SoftwareSerial.h>
#include <JTEncode.h>
#include <stdlib.h>
#include <string.h>

// =====================================================
// CONFIGURATION (edit here)
// =====================================================

// Station
#define CALLSIGN        "PU2TKN"
#define LOCATOR         "HI03"
#define POWER_DBM       0        // real output power: 0 = 1 mW, 10 = 10 mW, 20 = 100 mW, 23 = 200 mW, 27 = 500 mW

// Transmit frequency = centre of the 200 Hz WSPR window (Hz)
//   80 m:  3570100    40 m:  7040100    30 m: 10140200
//   20 m: 14097100    17 m: 18106100    15 m: 21096100
#define WSPR_TX_HZ      7040100UL    // 40 m (class C: 7.000-7.047 MHz)

// Oscillator calibration. Nominal 125000000.
// After a test: REF_CLOCK_HZ_new = REF_CLOCK_HZ * (received Hz / WSPR_TX_HZ)
// using the frequency your own receiver (WSJT-X / WSM) shows for PU2TKN.
#define REF_CLOCK_HZ    124999300UL   // calibrated 2026-12-04: spot at 14.097023 MHz (-79 Hz) with 125000000

// Share of the 2-minute slots used to transmit (WSPR custom: 20-33 %)
#define TX_PERCENT      25

// Delay of the NMEA time behind the real second (ms). Adjust with the
// "DT" column of your spots: DT > 0 -> increase; DT < 0 -> decrease.
#define NMEA_LATENCY_MS 300UL

// Start of the transmission after the even UTC minute (WSPR standard: 1 s)
#define TX_START_OFFSET_MS 1000UL

// No transmission until this long after the first GPS fix since power-on
// (the GPS needs up to 12.5 min to learn the current leap seconds). 0 = off.
#define GPS_WARMUP_MS   (15UL * 60UL * 1000UL)

// Amplifier enable (HIGH only while transmitting). -1 = not used.
#define PA_ENABLE_PIN   12

// =====================================================
// PINS - DO NOT CHANGE (wiring of v0.3.2)
// =====================================================

// AD9850
#define DDS_W_CLK      8
#define DDS_FQ_UD      9
#define DDS_DATA       10
#define DDS_RESET      11

// GPS NEO-6M: GPS TX -> Nano D4; GPS RX not connected
#define GPS_RX_PIN     4
#define GPS_TX_PIN     5
#define GPS_BAUD       9600

#define GPS_MAX_AGE_MS 3000UL

#define WSPR_PERIOD_MS 120000UL
#define DAY_MS         86400000UL

// WSPR accepts only powers ending in 0, 3 or 7 dBm, from 0 to 60
static_assert(POWER_DBM >= 0 && POWER_DBM <= 60 &&
              (POWER_DBM % 10 == 0 || POWER_DBM % 10 == 3 || POWER_DBM % 10 == 7),
              "POWER_DBM must be 0, 3, 7, 10, 13, 17, 20, 23, 27, 30 ...");
static_assert(TX_PERCENT >= 1 && TX_PERCENT <= 100, "TX_PERCENT must be 1..100");

// =====================================================
// OBJECTS
// =====================================================

SoftwareSerial gpsSerial(GPS_RX_PIN, GPS_TX_PIN);
JTEncode jtencode;

uint8_t tx_buffer[WSPR_SYMBOL_COUNT];
uint32_t toneWord[4];

char nmeaLine[100];
uint8_t nmeaIndex = 0;

// =====================================================
// GPS STATE
// =====================================================

bool rmcValid = false;
bool ggaValid = false;

uint32_t rmcSecondsOfDay = 0;
uint32_t lastRmcMs = 0;
uint32_t lastGgaMs = 0;

uint8_t ggaQuality = 0;
uint8_t satellites = 0;

// =====================================================
// SCHEDULE
// =====================================================

bool scheduleArmed = false;

uint32_t gpsWarmupMs = GPS_WARMUP_MS;   // a variable so the host test can change it
bool firstFixSeen = false;
uint32_t firstFixMs = 0;
uint32_t scheduledStartMillis = 0;
uint32_t scheduledUtcSeconds = 0;
// last slot already decided (transmitted or skipped), so it is never drawn twice
uint32_t lastDecidedUtcSeconds = 0xFFFFFFFFUL;

uint32_t lastStatusMs = 0;

// =====================================================
// TRANSMISSION
// =====================================================

bool txActive = false;
uint16_t txIndex = 0;
uint32_t nextSymbolMicros = 0;
uint8_t timingFraction = 0;

// =====================================================
// AD9850
// =====================================================

void pulseClock(uint8_t pin) {
  digitalWrite(pin, HIGH);
  digitalWrite(pin, LOW);
}

void resetDDS() {
  digitalWrite(DDS_RESET, LOW);
  digitalWrite(DDS_W_CLK, LOW);
  digitalWrite(DDS_FQ_UD, LOW);

  pulseClock(DDS_RESET);
  pulseClock(DDS_W_CLK);
  pulseClock(DDS_FQ_UD);
}

void setDDSWord(uint32_t tuningWord) {
  for (uint8_t i = 0; i < 4; i++) {
    shiftOut(DDS_DATA, DDS_W_CLK, LSBFIRST, (tuningWord >> (8 * i)) & 0xFF);
  }
  shiftOut(DDS_DATA, DDS_W_CLK, LSBFIRST, 0x00);   // control byte: phase 0, powered up
  pulseClock(DDS_FQ_UD);
}

// Tuning word for (WSPR_TX_HZ + symbol * 375/256 Hz), rounded.
// The WSPR tone spacing is 12000/8192 = 1.4648 Hz = 375/256 Hz.
uint32_t computeToneWord(uint8_t symbol) {
  const uint64_t SCALE = 4294967296ULL;
  const uint64_t denominator = 256ULL * (uint64_t)REF_CLOCK_HZ;
  const uint64_t numerator =
    ((uint64_t)WSPR_TX_HZ * 256ULL + (uint64_t)symbol * 375ULL) * SCALE;
  return (uint32_t)((numerator + denominator / 2) / denominator);
}

// Idle: 0 Hz keeps the AD9850 running and warm (stable frequency at the
// next transmission) with no RF at the output.
void ddsIdle() {
  setDDSWord(0);
}

void paEnable(bool on) {
#if PA_ENABLE_PIN >= 0
  digitalWrite(PA_ENABLE_PIN, on ? HIGH : LOW);
#else
  (void)on;
#endif
}

// =====================================================
// SYMBOL INTERVAL: 8192 / 12000 s = 682666.67 us
// =====================================================

uint32_t nextSymbolInterval() {
  uint32_t interval = 682666;
  timingFraction += 2;
  if (timingFraction >= 3) {
    interval++;
    timingFraction -= 3;
  }
  return interval;
}

// =====================================================
// NMEA
// =====================================================

bool parseUtcTime(const char *field, uint32_t &seconds) {
  if (strlen(field) < 6) return false;
  for (uint8_t i = 0; i < 6; i++) {
    if (field[i] < '0' || field[i] > '9') return false;
  }
  uint8_t hour   = (field[0] - '0') * 10 + (field[1] - '0');
  uint8_t minute = (field[2] - '0') * 10 + (field[3] - '0');
  uint8_t second = (field[4] - '0') * 10 + (field[5] - '0');
  if (hour > 23 || minute > 59 || second > 59) return false;
  seconds = (uint32_t)hour * 3600UL + (uint32_t)minute * 60UL + second;
  return true;
}

bool validNmeaChecksum(char *line) {
  if (line[0] != '$') return false;
  char *asterisk = strchr(line, '*');
  if (asterisk == NULL) return false;
  if (strlen(asterisk + 1) < 2) return false;

  uint8_t checksum = 0;
  for (char *p = line + 1; p < asterisk; p++) checksum ^= (uint8_t)(*p);
  uint8_t received = (uint8_t)strtoul(asterisk + 1, NULL, 16);
  return checksum == received;
}

// Split on commas keeping empty fields ("a,,b" -> "a", "", "b").
// strtok() skips empty fields and shifts the field numbers when the GPS has
// no fix yet ($GPRMC,123519,V,,,,,,...).
uint8_t splitFields(char *line, char *fields[], uint8_t maxFields) {
  uint8_t count = 0;
  char *p = line;
  fields[count++] = p;
  while (*p && count < maxFields) {
    if (*p == ',' || *p == '*') {
      *p = '\0';
      fields[count++] = p + 1;
    }
    p++;
  }
  return count;
}

void processGGA(char *line) {
  char *fields[16];
  uint8_t count = splitFields(line, fields, 16);
  if (count < 8) return;

  ggaQuality = atoi(fields[6]);
  satellites = atoi(fields[7]);
  ggaValid = (ggaQuality > 0);
  lastGgaMs = millis();
}

void processRMC(char *line) {
  char *fields[16];
  uint8_t count = splitFields(line, fields, 16);
  if (count < 10) return;

  if (fields[2][0] != 'A') {
    rmcValid = false;
    return;
  }

  uint32_t seconds;
  if (!parseUtcTime(fields[1], seconds)) return;

  rmcSecondsOfDay = seconds;
  lastRmcMs = millis();
  rmcValid = true;
}

void processNmeaLine(char *line) {
  if (!validNmeaChecksum(line)) return;
  // the sentence type is in characters 3-5 ($GPRMC, $GNRMC, $GPGGA ...)
  if (strncmp(line + 3, "GGA", 3) == 0)      processGGA(line);
  else if (strncmp(line + 3, "RMC", 3) == 0) processRMC(line);
}

void readGPS() {
  while (gpsSerial.available()) {
    char c = gpsSerial.read();
    if (c == '\r') continue;

    if (c == '\n') {
      nmeaLine[nmeaIndex] = '\0';
      if (nmeaIndex > 6) processNmeaLine(nmeaLine);
      nmeaIndex = 0;
    }
    else if (nmeaIndex < sizeof(nmeaLine) - 1) {
      nmeaLine[nmeaIndex++] = c;
    }
    else {
      nmeaIndex = 0;   // line too long: drop it
    }
  }
}

// true while the GPS has not been in fix for gpsWarmupMs since power-on
bool gpsWarmingUp() {
  if (!firstFixSeen) return true;
  return (uint32_t)(millis() - firstFixMs) < gpsWarmupMs;
}

bool gpsSynchronized() {
  uint32_t now = millis();
  bool rmcFresh = rmcValid && ((uint32_t)(now - lastRmcMs) <= GPS_MAX_AGE_MS);
  bool ggaFresh = ggaValid && ((uint32_t)(now - lastGgaMs) <= GPS_MAX_AGE_MS);
  return rmcFresh && ggaFresh;
}

// =====================================================
// DISPLAY
// =====================================================

void print2(uint8_t v) {
  if (v < 10) Serial.print('0');
  Serial.print(v);
}

void printUtcTime(uint32_t seconds) {
  print2(seconds / 3600UL);
  Serial.print(':');
  print2((seconds % 3600UL) / 60UL);
  Serial.print(':');
  print2(seconds % 60UL);
}

void printGPSStatus() {
  uint32_t now = millis();
  if ((uint32_t)(now - lastStatusMs) < 5000UL) return;
  lastStatusMs = now;

  if (gpsSynchronized()) {
    Serial.print(F("GPS OK | UTC: "));
    printUtcTime(rmcSecondsOfDay);
  } else {
    Serial.print(F("GPS aguardando | RMC: "));
    Serial.print(rmcValid ? F("OK") : F("--"));
  }
  Serial.print(F(" | Fix: "));
  Serial.print(ggaQuality);
  Serial.print(F(" | Satelites: "));
  Serial.println(satellites);
}

// =====================================================
// SCHEDULE: next even UTC minute + TX_START_OFFSET_MS
// =====================================================

void armNextSlot() {
  if (scheduleArmed || !gpsSynchronized()) return;

  uint32_t elapsedMs = (uint32_t)(millis() - lastRmcMs);
  uint32_t utcNowMs =
    (rmcSecondsOfDay * 1000UL + elapsedMs + NMEA_LATENCY_MS) % DAY_MS;

  uint32_t targetUtcMs =
    (utcNowMs / WSPR_PERIOD_MS) * WSPR_PERIOD_MS + TX_START_OFFSET_MS;
  if (targetUtcMs <= utcNowMs) targetUtcMs += WSPR_PERIOD_MS;
  targetUtcMs %= DAY_MS;
  // The NMEA time jitters by a few hundred ms from sentence to sentence. Right
  // after a skipped slot the new estimate can still fall just before that slot,
  // which would arm (and draw) the same slot again: move on to the next one.
  if (targetUtcMs / 1000UL == lastDecidedUtcSeconds) {
    targetUtcMs = (targetUtcMs + WSPR_PERIOD_MS) % DAY_MS;
  }

  uint32_t deltaMs = (targetUtcMs >= utcNowMs)
    ? targetUtcMs - utcNowMs
    : DAY_MS - utcNowMs + targetUtcMs;

  scheduledStartMillis = millis() + deltaMs;
  scheduledUtcSeconds = targetUtcMs / 1000UL;
  scheduleArmed = true;

  Serial.print(F("Proximo ciclo: "));
  printUtcTime(scheduledUtcSeconds);
  Serial.println(F(" UTC"));
}

// =====================================================
// TRANSMISSION
// =====================================================

void startTransmission() {
  txActive = true;
  scheduleArmed = false;

  gpsSerial.stopListening();   // SoftwareSerial would disturb the symbol timing

  txIndex = 0;
  timingFraction = 0;

  paEnable(true);
  delay(5);                    // let the amplifier settle

  Serial.println();
  Serial.println(F("TX_START"));

  setDDSWord(toneWord[tx_buffer[txIndex++]]);
  nextSymbolMicros = micros() + nextSymbolInterval();
}

void finishTransmission() {
  ddsIdle();
  paEnable(false);
  txActive = false;

  Serial.println(F("TX_COMPLETE (162 simbolos)"));
  Serial.println();

  gpsSerial.listen();
  rmcValid = false;            // wait for fresh GPS sentences
  ggaValid = false;
  scheduleArmed = false;
  nmeaIndex = 0;
}

void serviceTransmission() {
  if ((int32_t)(micros() - nextSymbolMicros) < 0) return;

  if (txIndex < WSPR_SYMBOL_COUNT) {
    setDDSWord(toneWord[tx_buffer[txIndex++]]);
    nextSymbolMicros += nextSymbolInterval();
  } else {
    finishTransmission();
  }
}

// =====================================================
// SETUP
// =====================================================

void setup() {
  Serial.begin(115200);

  pinMode(DDS_W_CLK, OUTPUT);
  pinMode(DDS_FQ_UD, OUTPUT);
  pinMode(DDS_DATA, OUTPUT);
  pinMode(DDS_RESET, OUTPUT);
  digitalWrite(DDS_W_CLK, LOW);
  digitalWrite(DDS_FQ_UD, LOW);
  digitalWrite(DDS_DATA, LOW);
  digitalWrite(DDS_RESET, LOW);

#if PA_ENABLE_PIN >= 0
  pinMode(PA_ENABLE_PIN, OUTPUT);
#endif
  paEnable(false);

  resetDDS();
  ddsIdle();                   // no carrier until the first transmission

  for (uint8_t s = 0; s < 4; s++) toneWord[s] = computeToneWord(s);

  jtencode.wspr_encode(CALLSIGN, LOCATOR, POWER_DBM, tx_buffer);

  randomSeed(analogRead(A0) ^ micros());   // A0 unconnected: noise for the draw

  gpsSerial.begin(GPS_BAUD);

  Serial.println();
  Serial.println(F("WTS - WSPR Transmitter System v0.5.0"));
  Serial.println(F("Arduino Nano + AD9850 + NEO-6M"));
  Serial.print(F("Indicativo: "));  Serial.print(F(CALLSIGN));
  Serial.print(F(" | Locator: "));  Serial.print(F(LOCATOR));
  Serial.print(F(" | Potencia: ")); Serial.print(POWER_DBM); Serial.println(F(" dBm"));
  Serial.print(F("Frequencia: "));  Serial.print(WSPR_TX_HZ); Serial.print(F(" Hz | REF_CLOCK: "));
  Serial.println(REF_CLOCK_HZ);
  Serial.print(F("Transmite em ~")); Serial.print(TX_PERCENT); Serial.println(F("% dos ciclos"));
  Serial.println(F("GPS: aguardando sincronizacao..."));
  Serial.println();
}

// =====================================================
// LOOP
// =====================================================

void loop() {
  if (txActive) {              // during TX only the symbol timing runs
    serviceTransmission();
    return;
  }

  readGPS();
  printGPSStatus();

  if (!firstFixSeen && gpsSynchronized()) {
    firstFixSeen = true;
    firstFixMs = millis();
    if (gpsWarmupMs) {
      Serial.print(F("Primeiro fix. Transmissoes liberadas em "));
      Serial.print(gpsWarmupMs / 60000UL);
      Serial.println(F(" min (GPS aprendendo os segundos intercalares)."));
    }
  }

  if (!scheduleArmed) armNextSlot();

  if (scheduleArmed && (int32_t)(millis() - scheduledStartMillis) >= 0) {
    if (!gpsSynchronized()) {
      scheduleArmed = false;
      Serial.println(F("GPS perdeu a validade. Aguardando novo fix."));
      return;
    }
    lastDecidedUtcSeconds = scheduledUtcSeconds;   // one draw per slot
    if (gpsWarmingUp()) {
      scheduleArmed = false;
      uint32_t left = gpsWarmupMs - (uint32_t)(millis() - firstFixMs);
      Serial.print(F("Ciclo "));
      printUtcTime(scheduledUtcSeconds);
      Serial.print(F(" UTC pulado: GPS aquecendo, faltam "));
      Serial.print((left + 59999UL) / 60000UL);
      Serial.println(F(" min."));
      return;
    }
    if ((uint8_t)random(100) < TX_PERCENT) {
      startTransmission();
    } else {
      scheduleArmed = false;   // skip this slot; the next one is armed by armNextSlot()
      Serial.print(F("Ciclo "));
      printUtcTime(scheduledUtcSeconds);
      Serial.println(F(" UTC pulado (sorteio)."));
    }
  }
}
