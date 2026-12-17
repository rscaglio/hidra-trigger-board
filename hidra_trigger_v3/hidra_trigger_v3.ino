#include <Wire.h>    // I2C
#include <EEPROM.h>  // For reading and updating arduino's solid memory
#include <DAC7574.h>
#include <stddef.h>  //For offsetof
#include <string.h>
#include <math.h>
#include "config.h"

DAC7574 dac;

const float m_cal[] = { CAL_M_CH0, CAL_M_CH1, CAL_M_CH2 };
const float q_cal[] = { CAL_Q_CH0, CAL_Q_CH1, CAL_Q_CH2 };

// --- DAC7574 I2C address: 1001 1 A1 A0, with A1 = A0 = 0 ---
const uint8_t DAC_ADDR_BITS = 0;
const uint8_t DAC_I2C_ADDR = 0x4C | DAC_ADDR_BITS;

// --- Serial Buffer ---
const byte NUM_CHARS = 48;
char receivedChars[NUM_CHARS];
byte charIndex = 0;
bool discardLine = false;  // true after an error: ignore the rest of the line

// --- State Machine ---
enum SystemState { MENU,
                   WAIT_THRESHOLD,
                   WAIT_DELAY };
SystemState currentState = MENU;

// --- Status / error messages ---
enum StatusCode { OK_DELAY,
                  OK_THRESHOLDS,
                  ERR_NOT_NUMBER,
                  ERR_THR_RANGE,
                  ERR_DELAY_COUNT,
                  ERR_THR_COUNT,
                  ERR_OVERFLOW,
                  ERR_SELECTION,
                  ERR_DELAY_RANGE,
                  ERR_DAC,
                  ERR_EEPROM,
                  ERR_CHANNEL,
                  ERR_CHANNEL_TWICE,
                  ERR_MISSING_VALUE };


// Settings: current state of the board, kept in RAM and saved in EEPROM.
// The DAC and DS1023 codes are stored (not mV / ns), so that the restored
// state is exactly the one that was written to the hardware.

const uint16_t SETTINGS_MAGIC = 0x4844;  // "HD"
const uint8_t SETTINGS_LAYOUT = 1;       // 1 = 3 thresholds + 1 delay line

struct Settings {  // Code in the EEPROM 11 byte
  uint16_t magic;
  uint8_t layout;
  uint16_t thrCode[3];
  uint8_t delayCode;
  uint8_t crc;
};

Settings cfg;


// Conversions (linear calibration and its inverse)

uint16_t thresholdToCode(uint8_t ch, float mV) {
  long bits = lround((m_cal[ch] * mV) + q_cal[ch]);
  if (bits < 0) bits = 0;
  if (bits > 4095) bits = 4095;
  return (uint16_t)bits;
}

float codeToThreshold(uint8_t ch, uint16_t code) {
  return (code - q_cal[ch]) / m_cal[ch];
}

uint8_t delayToCode(float ns) {
  long bits = lround((DELAY_M * ns) + DELAY_Q);
  if (bits < 0) bits = 0;
  if (bits > 255) bits = 255;
  return (uint8_t)bits;
}

float codeToDelay(uint8_t code) {
  return (code - DELAY_Q) / DELAY_M;
}


// EEPROM
// Checksum
uint8_t crc8(const uint8_t* data, size_t len) {
  uint8_t crc = 0x00;
  while (len--) {
    crc ^= *data++;
    for (uint8_t b = 0; b < 8; b++) {
      crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
    }
  }
  return crc;
}

uint8_t settingsCrc(const Settings& s) {
  return crc8((const uint8_t*)&s, offsetof(Settings, crc));
}

// Reads the EEPROM into cfg. Returns false (cfg unchanged) if the content
// is not valid: empty EEPROM, different layout or wrong checksum.
bool loadSettings() {
  Settings s;
  EEPROM.get(EEPROM_ADDR, s);

  bool ok = (s.magic == SETTINGS_MAGIC) && (s.layout == SETTINGS_LAYOUT) && (s.crc == settingsCrc(s));
  for (uint8_t i = 0; i < 3; i++) {
    if (s.thrCode[i] > 4095) ok = false;
  }
  if (ok) cfg = s;
  return ok;
}

void setDefaults() {
  for (uint8_t i = 0; i < 3; i++) {
    cfg.thrCode[i] = thresholdToCode(i, DEFAULT_THRESHOLD_MV);
  }
  cfg.delayCode = delayToCode(DEFAULT_DELAY_NS);
}

// True if the EEPROM holds exactly the settings in RAM
bool eepromMatchesRam() {
  Settings s;
  EEPROM.get(EEPROM_ADDR, s);
  return memcmp(&s, &cfg, sizeof(Settings)) == 0;
}

// Writes cfg to the EEPROM (only the bytes that changed are rewritten)
// and reads it back to verify. Returns true if the verification passes.
bool saveSettings() {
  cfg.magic = SETTINGS_MAGIC;
  cfg.layout = SETTINGS_LAYOUT;
  cfg.crc = settingsCrc(cfg);
  EEPROM.put(EEPROM_ADDR, cfg);
  return eepromMatchesRam();
}


// inizialization

void setupHardware() {
  pinMode(PIN_LE, OUTPUT);
  pinMode(PIN_CLK, OUTPUT);
  pinMode(PIN_D, OUTPUT);
  digitalWrite(PIN_LE, LOW);
  digitalWrite(PIN_CLK, LOW);
  digitalWrite(PIN_D, LOW);

  Wire.begin();  // Start I2C
  Wire.setClock(400000L);
#if defined(WIRE_HAS_TIMEOUT)
  // A stuck I2C bus must not freeze the firmware
  Wire.setWireTimeout(25000, true);
#endif
  dac.begin(DAC_ADDR_BITS);
}


// Menu

void printMenu() {
  Serial.println(F("\n================================="));
  Serial.println(F("--- HiDRa TRIGGER BOARD FW " FW_VERSION " ---"));
  Serial.println(F("================================="));
  Serial.println(F("--------------------------------------------------"));
  Serial.print(F("| [T] - Set Thresholds in mV ("));
  Serial.print(MIN_THRESHOLD_MV, 0);
  Serial.print(F("-"));
  Serial.print(MAX_THRESHOLD_MV, 0);
  Serial.println(F("):"));
  Serial.println(F("|       T 100 200 300   all three (CH0 CH1 CH2)"));
  Serial.println(F("|       T0 50 T2 120    only the given channels"));
  Serial.print(F("| [D] - Set Delay      (1 value  in ns, "));
  Serial.print(MIN_DELAY_NS, 0);
  Serial.print(F("-"));
  Serial.print(MAX_DELAY_NS, 1);
  Serial.println(F(")"));
  Serial.println(F("| [S] - Show current settings"));
  Serial.println(F("--------------------------------------------------"));
  Serial.print(F("> "));
}

void printStatus(StatusCode code) {
  switch (code) {
    case OK_DELAY: Serial.println(F("\nSUCCESS: Delay sent to DS1023.")); break;
    case OK_THRESHOLDS: Serial.println(F("\nSUCCESS: Thresholds sent to DAC7574.")); break;
    case ERR_NOT_NUMBER: Serial.println(F("\nERROR: Value is not a valid number. Nothing changed.")); break;
    case ERR_THR_RANGE:
      Serial.print(F("\nERROR: Threshold out of range ("));
      Serial.print(MIN_THRESHOLD_MV, 0);
      Serial.print(F("-"));
      Serial.print(MAX_THRESHOLD_MV, 0);
      Serial.println(F(" mV). Nothing changed."));
      break;
    case ERR_DELAY_COUNT: Serial.println(F("\nERROR: Delay requires exactly 1 value.")); break;
    case ERR_THR_COUNT: Serial.println(F("\nERROR: Threshold requires exactly 3 values.")); break;
    case ERR_OVERFLOW: Serial.println(F("\nERROR: Serial buffer overflow. Line discarded.")); break;
    case ERR_SELECTION: Serial.println(F("\nERROR: Invalid selection. Use 'T', 'D' or 'S'.")); break;
    case ERR_DELAY_RANGE:
      Serial.print(F("\nERROR: Delay out of range ("));
      Serial.print(MIN_DELAY_NS, 0);
      Serial.print(F("-"));
      Serial.print(MAX_DELAY_NS, 1);
      Serial.println(F(" ns). Nothing changed."));
      break;
    case ERR_DAC: Serial.println(F("\nERROR: DAC7574 not responding on I2C. Thresholds not changed.")); break;
    case ERR_EEPROM: Serial.println(F("\nERROR: EEPROM verification failed. Settings applied but not saved.")); break;
    case ERR_CHANNEL: Serial.println(F("\nERROR: Unknown channel. Use T0, T1 or T2 followed by a value (e.g. T0 50 T2 120). Nothing changed.")); break;
    case ERR_CHANNEL_TWICE: Serial.println(F("\nERROR: Same channel given twice. Nothing changed.")); break;
    case ERR_MISSING_VALUE: Serial.println(F("\nERROR: Missing value after channel. Nothing changed.")); break;
  }
}

// Human-readable current settings
void printCurrent() {
  Serial.println(F("\nCurrent settings:"));
  for (uint8_t k = 0; k < 3; k++) {
    Serial.print(F("  CH"));
    Serial.print(k);
    Serial.print(F(" -> "));
    Serial.print(cfg.thrCode[k]);
    Serial.print(F(" bits  ("));
    Serial.print(codeToThreshold(k, cfg.thrCode[k]), 1);
    Serial.println(F(" mV)"));
  }
  Serial.print(F("  Delay -> "));
  Serial.print(cfg.delayCode);
  Serial.print(F(" steps  ("));
  Serial.print(codeToDelay(cfg.delayCode), 1);
  Serial.println(F(" ns)"));
}

// Machine-readable line with ALL the parameters, written to the log file
// by the PC script (which adds the timestamp). Format:
// LOG;EVENT=..;SRC=..;FW=..;CH0_mV=..;CH1_mV=..;CH2_mV=..;DELAY_ns=..;
//     CH0_code=..;CH1_code=..;CH2_code=..;DELAY_code=..;DAC=..;EEPROM=..
void printLog(const __FlashStringHelper* event, const __FlashStringHelper* src, bool dacOk, bool eepromOk) {
  Serial.print(F("LOG;EVENT="));
  Serial.print(event);
  Serial.print(F(";SRC="));
  Serial.print(src);
  Serial.print(F(";FW=" FW_VERSION));
  for (uint8_t i = 0; i < 3; i++) {
    Serial.print(F(";CH"));
    Serial.print(i);
    Serial.print(F("_mV="));
    Serial.print(codeToThreshold(i, cfg.thrCode[i]), 1);
  }
  Serial.print(F(";DELAY_ns="));
  Serial.print(codeToDelay(cfg.delayCode), 1);
  for (uint8_t i = 0; i < 3; i++) {
    Serial.print(F(";CH"));
    Serial.print(i);
    Serial.print(F("_code="));
    Serial.print(cfg.thrCode[i]);
  }
  Serial.print(F(";DELAY_code="));
  Serial.print(cfg.delayCode);
  Serial.print(F(";DAC="));
  Serial.print(dacOk ? F("OK") : F("NOACK"));
  Serial.print(F(";EEPROM="));
  Serial.println(eepromOk ? F("OK") : F("FAIL"));
}


// Transmission function

// True if the DAC acknowledges its I2C address
bool dacPresent() {
  Wire.beginTransmission(DAC_I2C_ADDR);
  return Wire.endTransmission() == 0;
}

void transmitDelay(uint8_t value) {
  digitalWrite(PIN_LE, HIGH);
  shiftOut(PIN_D, PIN_CLK, MSBFIRST, value);
  delayMicroseconds(1);
  digitalWrite(PIN_LE, LOW);
}

void transmitThresholds(const uint16_t values[]) {
  dac.setBuffer(0, 3);  // Channel 3 not connected
  for (int i = 0; i < 3; i++) {
    dac.setBuffer(values[i], i);
  }
  dac.setBcstSync();  // all channels updated at the same time
}


// Processing function

// Parses a decimal number. Returns false if the token is not entirely
// a finite number (e.g. "abc", "12x", "nan", "inf").
bool parseNumber(const char* s, float* out) {
  char* end;
  double v = strtod(s, &end);
  if (end == s || *end != '\0') return false;
  if (isnan(v) || isinf(v)) return false;
  *out = (float)v;
  return true;
}

void processDelay() {
  float requested_ns = 0;
  byte n = 0;
  char* p = strtok(receivedChars, " \t");

  while (p != NULL) {
    if (n >= 1) {
      printStatus(ERR_DELAY_COUNT);
      return;
    }
    if (!parseNumber(p, &requested_ns)) {
      printStatus(ERR_NOT_NUMBER);
      return;
    }
    n++;
    p = strtok(NULL, " \t");
  }
  if (n != 1) {
    printStatus(ERR_DELAY_COUNT);
    return;
  }
  if (requested_ns < MIN_DELAY_NS || requested_ns > MAX_DELAY_NS) {
    printStatus(ERR_DELAY_RANGE);
    return;
  }

  // linear calibration
  uint8_t bitValue = delayToCode(requested_ns);
  transmitDelay(bitValue);
  cfg.delayCode = bitValue;
  bool eepromOk = saveSettings();

  Serial.print(F("\nApplied delay: "));
  Serial.print(bitValue);
  Serial.print(F(" steps  ("));
  Serial.print(codeToDelay(bitValue), 1);
  Serial.println(F(" ns)"));
  printStatus(OK_DELAY);
  if (!eepromOk) printStatus(ERR_EEPROM);
  printLog(F("SET_DELAY"), F("CMD"), dacPresent(), eepromOk);
}

// Parses a channel name: "T0", "T1" or "T2" (also lower case "t0"...)
bool parseChannel(const char* s, uint8_t* ch) {
  if ((s[0] != 'T' && s[0] != 't') || s[1] < '0' || s[1] > '2' || s[2] != '\0') return false;
  *ch = s[1] - '0';
  return true;
}

// Reads one threshold value in mV and converts it to a DAC code.
// Returns false (and prints the error) if it is not a number or out of range.
bool readThresholdValue(const char* s, uint8_t ch, uint16_t* code) {
  float mV;
  if (!parseNumber(s, &mV)) {
    printStatus(ERR_NOT_NUMBER);
    return false;
  }
  if (mV < MIN_THRESHOLD_MV || mV > MAX_THRESHOLD_MV) {
    printStatus(ERR_THR_RANGE);
    return false;
  }
  // Convert mV to DAC bits via linear calibration
  *code = thresholdToCode(ch, mV);
  return true;
}

// Accepted lines:
//   T 100 200 300      three values, CH0 CH1 CH2
//   T0 50 T2 120       channel/value pairs: the other channels stay unchanged
//   T                  alone: the values come on the next line (either format)
// Returns false only when the line is just "T" (still waiting for the values).
bool processThreshold() {
  uint16_t bitValues[3];
  bool given[3] = { false, false, false };
  for (uint8_t i = 0; i < 3; i++) {
    bitValues[i] = cfg.thrCode[i];  // channels not given keep their value
  }

  char* p = strtok(receivedChars, " \t");
  // Skip the command letter when it is a separate word ("T 100 200 300")
  if (p != NULL && (strcmp(p, "T") == 0 || strcmp(p, "t") == 0)) p = strtok(NULL, " \t");
  if (p == NULL) return false;

  if (p[0] == 'T' || p[0] == 't') {
    // Channel/value pairs
    while (p != NULL) {
      uint8_t ch;
      if (!parseChannel(p, &ch)) {
        printStatus(ERR_CHANNEL);
        return true;
      }
      if (given[ch]) {
        printStatus(ERR_CHANNEL_TWICE);
        return true;
      }
      p = strtok(NULL, " \t");
      if (p == NULL) {
        printStatus(ERR_MISSING_VALUE);
        return true;
      }
      if (!readThresholdValue(p, ch, &bitValues[ch])) return true;
      given[ch] = true;
      p = strtok(NULL, " \t");
    }
  } else {
    // Three values in channel order
    byte n = 0;
    while (p != NULL) {
      if (n >= 3) {
        printStatus(ERR_THR_COUNT);
        return true;
      }
      if (!readThresholdValue(p, n, &bitValues[n])) return true;
      given[n] = true;
      n++;
      p = strtok(NULL, " \t");
    }
    if (n != 3) {
      printStatus(ERR_THR_COUNT);
      return true;
    }
  }

  // Do not report success if the DAC is not on the bus
  if (!dacPresent()) {
    printStatus(ERR_DAC);
    printLog(F("ERR_DAC"), F("CMD"), false, eepromMatchesRam());
    return true;
  }

  // All three channels are rewritten together: the unchanged ones
  // receive the same code, so their output does not change
  transmitThresholds(bitValues);
  for (uint8_t i = 0; i < 3; i++) {
    cfg.thrCode[i] = bitValues[i];
  }
  bool eepromOk = saveSettings();

  Serial.println(F("\nApplied thresholds:"));
  for (int k = 0; k < 3; k++) {
    Serial.print(F("  CH"));
    Serial.print(k);
    Serial.print(F(" -> "));
    Serial.print(bitValues[k]);
    Serial.print(F(" bits  ("));
    Serial.print(codeToThreshold(k, bitValues[k]), 1);
    Serial.print(F(" mV)"));
    Serial.println(given[k] ? F("") : F("  unchanged"));
  }
  printStatus(OK_THRESHOLDS);
  if (!eepromOk) printStatus(ERR_EEPROM);
  printLog(F("SET_THRESHOLDS"), F("CMD"), true, eepromOk);
  return true;
}


void readSerial() {
  while (Serial.available() > 0) {
    char c = Serial.read();

    if (c == '\r') continue;

    // After an error, skip everything up to the end of the line
    if (discardLine) {
      if (c == '\n') {
        discardLine = false;
        currentState = MENU;
        printMenu();
      }
      continue;
    }

    if (currentState == MENU) {
      if (c == 'T' || c == 't') {
        currentState = WAIT_THRESHOLD;
        // Keep the 'T' in the line: in "T0 50" it is part of the channel name
        receivedChars[0] = c;
        charIndex = 1;
        Serial.println(F("\n-> THRESHOLD MODE"));
        Serial.println(F("Enter 3 mV values, or channel/value pairs (e.g. T0 50 T2 120):"));
      } else if (c == 'D' || c == 'd') {
        currentState = WAIT_DELAY;
        Serial.println(F("\n-> DELAY MODE"));
        Serial.println(F("Enter 1 ns value:"));
      } else if (c == 'S' || c == 's') {
        printCurrent();
        printLog(F("STATUS"), F("RAM"), dacPresent(), eepromMatchesRam());
        printMenu();
      } else if (c != '\n' && c != ' ' && c != '\t') {
        printStatus(ERR_SELECTION);
        discardLine = true;  // one error per line, not one per character
      }
      continue;
    }

    if (c != '\n') {
      if (charIndex >= NUM_CHARS - 1) {
        printStatus(ERR_OVERFLOW);
        charIndex = 0;
        discardLine = true;
        continue;
      }
      receivedChars[charIndex++] = c;
    } else {
      // Empty line right after 'D' (e.g. "D" + Enter): keep waiting for the value
      if (charIndex == 0) continue;

      receivedChars[charIndex] = '\0';
      charIndex = 0;

      bool done = true;
      if (currentState == WAIT_DELAY) processDelay();
      else if (currentState == WAIT_THRESHOLD) done = processThreshold();

      // "T" + Enter: stay in threshold mode and wait for the values
      if (done) {
        currentState = MENU;
        printMenu();
      }
    }
  }
}



void setup() {
  Serial.begin(SERIAL_BAUD);
  setupHardware();

  // DS1023 needs its power-up time before it can be programmed
  delay(DS1023_POWERUP_MS);

  // Restore the last settings, or use the defaults if the EEPROM is not valid
  bool fromEeprom = loadSettings();
  bool eepromOk = true;
  if (!fromEeprom) {
    setDefaults();
    eepromOk = saveSettings();
  }

  bool dacOk = dacPresent();
  if (dacOk) transmitThresholds(cfg.thrCode);
  transmitDelay(cfg.delayCode);

  Serial.println(F("\nHiDRa trigger board, firmware " FW_VERSION));
  if (fromEeprom) Serial.println(F("Last settings restored from EEPROM."));
  else Serial.println(F("EEPROM empty or not valid: default settings loaded."));
  if (!dacOk) printStatus(ERR_DAC);
  if (!eepromOk) printStatus(ERR_EEPROM);
  printCurrent();
  printLog(F("BOOT"), fromEeprom ? F("EEPROM") : F("DEFAULT"), dacOk, eepromOk);
  printMenu();
}

void loop() {
  readSerial();
}
