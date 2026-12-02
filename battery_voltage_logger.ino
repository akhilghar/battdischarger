/*
  Dual-Cell Battery Voltage Logger (graphite-bed discharge)
  ---------------------------------------------------------
  Target : Arduino Uno / Nano (ATmega328P), 5 V
  Logs   : CSV to microSD (CELL00.CSV, CELL01.CSV, ...) + Serial @ 115200

  Features
    - Two independent cells: cell 1 on A0, cell 2 on A1, each through its own divider
    - Measures the real supply voltage (Vcc) against the internal 1.1 V bandgap,
      so readings stay accurate when USB/regulator voltage drifts
    - Oversampling + per-cell calibration factor
    - Drift-free, millis()-rollover-safe log interval (1 s default)
    - Records the elapsed time when each cell first drops below TARGET_V
    - Optional DS3231 RTC for wall-clock timestamps
    - Status LED: short blink per sample, solid ON once BOTH cells are below
      TARGET_V, fast blink if the SD card is missing

  WIRING (one divider per cell, identical)
      Cell1(+) ---[ R_TOP ]---+---[ R_BOTTOM ]--- GND
                              |
                              A0  (+ 100 nF cap from A0 to GND)
      Cell1(-) --- Arduino GND

      Cell2(+) ---[ R_TOP ]---+---[ R_BOTTOM ]--- GND
                              |
                              A1  (+ 100 nF cap from A1 to GND)
      Cell2(-) --- Arduino GND

    Never connect a cell straight to A0/A1 without the divider: if USB is
    unplugged while a cell is connected, the cell back-powers the board
    through the pin and the chip overheats.

    Both cell (-) terminals meet at Arduino GND. Keep each cell in its own
    walled compartment so the graphite does not connect one cell to the other,
    and never wire one cell's (+) to the other cell's (-).

    Keep the divider resistors and solder joints OUT of the graphite bed and
    insulate the sense wires up to the cell tabs; graphite is conductive.

    SD module (SPI): MOSI=11, MISO=12, SCK=13, CS=SD_CS_PIN, VCC=5V, GND
    DS3231 (optional): SDA=A4, SCL=A5
    Status LED: STATUS_LED_PIN -> 330R -> LED -> GND
      (pin 13 / LED_BUILTIN is SPI clock on the Uno, so it is not used)
*/

#include <SPI.h>
#include <SD.h>

// ======================= CONFIGURATION =======================

#define USE_RTC 0   // 1 = DS3231 timestamps (install "RTClib" by Adafruit)

const uint8_t  NUM_CELLS               = 2;
const uint8_t  CELL_PINS[NUM_CELLS]    = { A0, A1 };

const uint8_t  SD_CS_PIN       = 10;      // many SD modules use 4 or 10
const uint8_t  STATUS_LED_PIN  = 7;
const uint32_t LOG_INTERVAL_MS = 1000UL;  // 1 s between samples (1 Hz)
const uint8_t  OVERSAMPLES     = 32;      // ADC reads averaged per sample
const float    TARGET_V        = 2.00;    // safe-disposal threshold

// Internal bandgap voltage. Nominal 1.1 V but varies ~±10% per chip.
// Calibrate: measure the 5 V pin with a multimeter, compare to the logged
// vcc_V column, then set BANDGAP_V = 1.100 * (meter_V / logged_vcc_V).
const float BANDGAP_V = 1.100;

// Divider resistors in ohms (same on both channels). 100k/100k puts a 4.2 V
// cell at 2.1 V on the pin and draws only ~21 uA from the cell. The 100 nF
// cap on each pin is what lets the ADC read a divider this high in impedance.
const float R_TOP    = 100e3;
const float R_BOTTOM = 100e3;

// Per-cell trim: CAL = multimeter_reading / logged_reading
const float CAL[NUM_CELLS] = { 1.000, 1.000 };

// =============================================================

#if USE_RTC
  #include <Wire.h>
  #include <RTClib.h>
  RTC_DS3231 rtc;
  bool rtcOk = false;
#endif

char     logName[13]   = "CELL00.CSV";
bool     sdOk          = false;
uint32_t nextLogMs     = 0;
uint32_t sampleCount   = 0;

float    cellV[NUM_CELLS];
bool     belowTarget[NUM_CELLS]   = { false, false };
bool     crossed[NUM_CELLS]       = { false, false };  // latched at first reading below TARGET_V
uint32_t crossElapsedS[NUM_CELLS] = { 0, 0 };

void writeHeader(Print &out);
void writeRow(Print &out, const char *stamp, float vcc);

// ---------- ADC helpers ----------

// Measure the actual AVR supply (= ADC reference) using the 1.1 V bandgap.
float readVcc() {
#if defined(__AVR_ATmega328P__) || defined(__AVR_ATmega168__)
  ADMUX = _BV(REFS0) | _BV(MUX3) | _BV(MUX2) | _BV(MUX1);  // AVcc ref, measure bandgap
  delay(2);                                                // let bandgap settle
  uint32_t sum = 0;
  for (uint8_t i = 0; i < 16; i++) {
    ADCSRA |= _BV(ADSC);
    while (bit_is_set(ADCSRA, ADSC)) {}
    sum += ADC;
  }
  return BANDGAP_V * 1023.0 * 16.0 / (float)sum;
#else
  return 5.0;  // other boards: set your board's ADC reference here
#endif
}

float readCellVolts(uint8_t pin, float vref, float cal) {
  analogRead(pin);              // throw away first read after mux change
  delayMicroseconds(200);
  uint32_t sum = 0;
  for (uint8_t i = 0; i < OVERSAMPLES; i++) sum += analogRead(pin);
  float pinV = (sum / (float)OVERSAMPLES) * vref / 1023.0;
  return pinV * (R_TOP + R_BOTTOM) / R_BOTTOM * cal;
}

bool allBelowTarget() {
  for (uint8_t c = 0; c < NUM_CELLS; c++)
    if (!belowTarget[c]) return false;
  return true;
}

// ---------- SD helpers ----------

bool sdBegin() {
  if (!SD.begin(SD_CS_PIN)) return false;
  // Pick the first unused CELLnn.CSV
  for (uint8_t n = 0; n < 100; n++) {
    logName[4] = '0' + n / 10;
    logName[5] = '0' + n % 10;
    if (!SD.exists(logName)) break;
  }
  File f = SD.open(logName, FILE_WRITE);
  if (!f) return false;
  writeHeader(f);
  f.close();
  return true;
}

void writeHeader(Print &out) {
  out.print(F("sample,elapsed_s,"));
#if USE_RTC
  out.print(F("datetime,"));
#endif
  for (uint8_t c = 0; c < NUM_CELLS; c++) {
    out.print(F("cell")); out.print(c + 1); out.print(F("_V,"));
  }
  out.print(F("vcc_V"));
  for (uint8_t c = 0; c < NUM_CELLS; c++) {
    out.print(F(",below")); out.print(c + 1);
  }
  out.println();
}

void writeRow(Print &out, const char *stamp, float vcc) {
  out.print(sampleCount);
  out.print(',');
  out.print((uint32_t)((uint64_t)sampleCount * LOG_INTERVAL_MS / 1000UL));
  out.print(',');
#if USE_RTC
  out.print(stamp);
  out.print(',');
#else
  (void)stamp;
#endif
  for (uint8_t c = 0; c < NUM_CELLS; c++) {
    out.print(cellV[c], 3);
    out.print(',');
  }
  out.print(vcc, 3);
  for (uint8_t c = 0; c < NUM_CELLS; c++) {
    out.print(',');
    out.print(belowTarget[c] ? 1 : 0);
  }
  out.println();
}

// ---------- main ----------

void logSample() {
  float vcc = readVcc();
  uint32_t elapsedS = (uint32_t)((uint64_t)sampleCount * LOG_INTERVAL_MS / 1000UL);

  for (uint8_t c = 0; c < NUM_CELLS; c++) {
    cellV[c] = readCellVolts(CELL_PINS[c], vcc, CAL[c]);
    belowTarget[c] = (cellV[c] < TARGET_V);
  }

  char stamp[20] = "";
#if USE_RTC
  if (rtcOk) {
    DateTime t = rtc.now();
    snprintf(stamp, sizeof(stamp), "%04u-%02u-%02u %02u:%02u:%02u",
             t.year(), t.month(), t.day(), t.hour(), t.minute(), t.second());
  }
#endif

  writeRow(Serial, stamp, vcc);

  if (!sdOk && sampleCount % 10 == 0) sdOk = sdBegin();  // retry missing card
  if (sdOk) {
    File f = SD.open(logName, FILE_WRITE);               // append
    if (f) {
      writeRow(f, stamp, vcc);
      f.close();                                         // close = safe on power loss
    } else {
      sdOk = false;
      Serial.println(F("# SD write failed"));
    }
  }

  // Report the first time each cell reads below the target voltage
  for (uint8_t c = 0; c < NUM_CELLS; c++) {
    if (belowTarget[c] && !crossed[c]) {
      crossed[c] = true;
      crossElapsedS[c] = elapsedS;
      Serial.print(F("# Cell "));
      Serial.print(c + 1);
      Serial.print(F(" first below "));
      Serial.print(TARGET_V, 2);
      Serial.print(F(" V at elapsed_s = "));
      Serial.print(crossElapsedS[c]);
      Serial.print(F(" ("));
      Serial.print(crossElapsedS[c] / 3600.0, 2);
      Serial.println(F(" h)"));
    }
  }

  sampleCount++;
}

void updateLed() {
  uint32_t now = millis();
  if (!sdOk) {
    digitalWrite(STATUS_LED_PIN, (now / 150) % 2);       // fast blink: no SD
  } else if (allBelowTarget()) {
    digitalWrite(STATUS_LED_PIN, HIGH);                  // solid: both cells below target
  } else {
    // 50 ms blink right after each sample
    uint32_t sinceLog = now - (nextLogMs - LOG_INTERVAL_MS);
    digitalWrite(STATUS_LED_PIN, sinceLog < 50);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(STATUS_LED_PIN, OUTPUT);
  analogReference(DEFAULT);

#if USE_RTC
  Wire.begin();
  rtcOk = rtc.begin();
  if (rtcOk && rtc.lostPower())
    rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));      // set to compile time
  if (!rtcOk) Serial.println(F("# RTC not found"));
#endif

  sdOk = sdBegin();
  Serial.print(F("# Logging to "));
  Serial.println(sdOk ? logName : "(no SD card - serial only)");
  Serial.print(F("# Cell 1 on A0, cell 2 on A1, target "));
  Serial.print(TARGET_V, 2);
  Serial.println(F(" V"));
  writeHeader(Serial);

  nextLogMs = millis();
}

void loop() {
  if ((int32_t)(millis() - nextLogMs) >= 0) {   // rollover-safe
    nextLogMs += LOG_INTERVAL_MS;               // fixed cadence, no drift
    logSample();
  }
  updateLed();
}