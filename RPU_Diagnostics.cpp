#include <Arduino.h>
#include <HardwareSerial.h>
#include "RPU_Config.h"
#include "RPU.h"

#ifdef RPU_INCLUDE_BOARD_DIAGNOSTICS
////////////////////////////////////////////////////////////////////////////
//
//  Diagnostics Mode
//
////////////////////////////////////////////////////////////////////////////

#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SH110X.h>

#define DIAG_OLED_ADDR   0x3C
#define DIAG_OLED_WIDTH  128
#define DIAG_OLED_HEIGHT 64
#define DIAG_OLED_LINES  8
#define DIAG_OLED_COLS   21

Adafruit_SH1106G diagDisplay(DIAG_OLED_WIDTH, DIAG_OLED_HEIGHT, &Wire, -1);
static char diagOLEDBuf[DIAG_OLED_LINES][DIAG_OLED_COLS + 1];
static uint8_t diagOLEDLineCount = 0;
static bool diagOLEDReady = false;

void DiagScanI2C() {
  Wire.begin();
  bool found = false;
  for (byte addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.print(F("I2C device found at 0x"));
      Serial.println(addr, HEX);
      found = true;
    }
  }
  if (!found) Serial.println(F("No I2C devices found."));
}

void DiagOLEDInit() {
  diagOLEDLineCount = 0;
  for (uint8_t i = 0; i < DIAG_OLED_LINES; i++) {
    diagOLEDBuf[i][0] = '\0';
  }
  if (diagDisplay.begin(DIAG_OLED_ADDR, true)) {
    diagOLEDReady = true;
    Serial.println(F("OLED init OK"));
    diagDisplay.clearDisplay();
    diagDisplay.setTextSize(1);
    diagDisplay.setTextColor(SH110X_WHITE);
    diagDisplay.setTextWrap(false);
    diagDisplay.display();
  } else {
    diagOLEDReady = false;
    Serial.println(F("OLED init FAILED"));
  }
}

void DiagOLEDPrintLine(const char* text) {
  if (!diagOLEDReady) return;

  if (diagOLEDLineCount < DIAG_OLED_LINES) {
    strncpy(diagOLEDBuf[diagOLEDLineCount], text, DIAG_OLED_COLS);
    diagOLEDBuf[diagOLEDLineCount][DIAG_OLED_COLS] = '\0';
    diagOLEDLineCount++;
  } else {
    for (uint8_t i = 1; i < DIAG_OLED_LINES; i++) {
      memcpy(diagOLEDBuf[i - 1], diagOLEDBuf[i], DIAG_OLED_COLS + 1);
    }
    strncpy(diagOLEDBuf[DIAG_OLED_LINES - 1], text, DIAG_OLED_COLS);
    diagOLEDBuf[DIAG_OLED_LINES - 1][DIAG_OLED_COLS] = '\0';
  }

  diagDisplay.clearDisplay();
  for (uint8_t i = 0; i < diagOLEDLineCount; i++) {
    diagDisplay.setCursor(0, i * 8);
    diagDisplay.print(diagOLEDBuf[i]);
  }
  diagDisplay.display();
}
#endif

// Prints to both Serial and the Rev 4 / Rev 102 OLED
void DiagLog(const char* text) {
  Serial.println(text);
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
  DiagOLEDPrintLine(text);
#endif
}



// ============================================================================
// Hardware-Abstracted Control Pin Helpers (Rev 1, 2, 3, 4, 100, 101, 102)
// ============================================================================


void DiagSetDataBusInput() {
#if (RPU_OS_HARDWARE_REV == 1) || (RPU_OS_HARDWARE_REV == 2)
  DDRD &= 0x1F;
  DDRB &= 0xE0;
#elif (RPU_OS_HARDWARE_REV == 3) || (RPU_OS_HARDWARE_REV == 100)
  DDRH &= 0x87;
  DDRB &= 0x8F;
  DDRJ &= 0xFE;
#elif (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 101) || (RPU_OS_HARDWARE_REV == 102)
  DDRA = 0x00;
#endif
}

void DiagSetAddressBusOutput() {
#if (RPU_OS_HARDWARE_REV == 1) || (RPU_OS_HARDWARE_REV == 2)
  DDRC |= 0x3F; // A0-A4 and VMA
#elif (RPU_OS_HARDWARE_REV == 3) || (RPU_OS_HARDWARE_REV == 100)
  DDRH |= 0x03; // A0-A1
  DDRD |= 0x0F; // A2-A5
  DDRA = 0xFF;  // A6-A13
  DDRC |= 0xC0; // A14-A15
  DDRG |= 0x20; // VMA
#elif (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 101) || (RPU_OS_HARDWARE_REV == 102)
  DDRF = 0xFF;  // A0-A7
  DDRK = 0xFF;  // A8-A15
  DDRG |= 0x02; // VMA
#endif
}

void DiagWriteAddressBus(uint16_t address) {
#if (RPU_OS_HARDWARE_REV == 1) || (RPU_OS_HARDWARE_REV == 2)
  PORTC = (PORTC & 0xE0) | (byte)(address & 0x1F);
#elif (RPU_OS_HARDWARE_REV == 3) || (RPU_OS_HARDWARE_REV == 100)
  PORTH = (PORTH & 0xFC) | ((address & 0x0001) << 1) | ((address & 0x0002) >> 1);
  PORTD = (PORTD & 0xF0) | ((address & 0x0004) << 1) | ((address & 0x0008) >> 1) | ((address & 0x0010) >> 3) | ((address & 0x0020) >> 5);
  PORTA = (byte)((address & 0x3FC0) >> 6);
  PORTC = (PORTC & 0x3F) | ((address & 0x4000) >> 7) | ((address & 0x8000) >> 9);
#elif (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 101) || (RPU_OS_HARDWARE_REV == 102)
  PORTF = (byte)(address & 0x00FF);
  PORTK = (byte)(address >> 8);
#endif
}

void DiagSetVMA(bool high) {
#if (RPU_OS_HARDWARE_REV == 1) || (RPU_OS_HARDWARE_REV == 2)
  if (high) PORTC |= 0x20; else PORTC &= ~0x20;
#elif (RPU_OS_HARDWARE_REV == 3) || (RPU_OS_HARDWARE_REV == 100)
  if (high) PORTG |= 0x20; else PORTG &= ~0x20;
#elif (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 101) || (RPU_OS_HARDWARE_REV == 102)
  if (high) PORTG |= 0x02; else PORTG &= ~0x02;
#endif
}

void DiagClearBus() {
  DiagSetVMA(false);
  DiagWriteAddressBus(0x0000);
}

void DiagInitControlAndHalt() {
#if (RPU_OS_HARDWARE_REV == 1) || (RPU_OS_HARDWARE_REV == 2)
  // Rev 1 & 2 use a physical switch for /HALT
  DiagLog("HALT: physical switch");
#elif (RPU_OS_HARDWARE_REV == 3)
  pinMode(3, INPUT);          // PHI2 (CLOCK)
  pinMode(4, OUTPUT);         // VMA
  pinMode(5, OUTPUT);         // R/W
  pinMode(14, OUTPUT);        // /HALT
  digitalWrite(14, LOW);      // Assert /HALT to take bus control
  delay(10);
  DiagLog("/HALT asserted (D14)");
#elif (RPU_OS_HARDWARE_REV == 100)
  pinMode(3, INPUT);          // PHI2
  pinMode(4, OUTPUT);         // VMA
  pinMode(5, OUTPUT);         // R/W
  pinMode(2, OUTPUT);         // BUFFER_DISABLE
  digitalWrite(2, LOW);       // Enable bus buffers
  pinMode(14, OUTPUT);        // /HALT
  digitalWrite(14, LOW);      // Assert /HALT
  delay(10);
  DiagLog("/HALT asserted (100)");
#elif (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 101) || (RPU_OS_HARDWARE_REV == 102)
  pinMode(39, INPUT);         // PHI2
  pinMode(40, OUTPUT);        // VMA
  pinMode(3, OUTPUT);         // R/W
  pinMode(5, OUTPUT);         // BUFFER_DISABLE
  digitalWrite(5, LOW);       // Enable bus buffers
  pinMode(41, OUTPUT);        // /HALT
  digitalWrite(41, LOW);      // Assert /HALT
  delay(10);
  #if (RPU_OS_HARDWARE_REV == 101) || (RPU_OS_HARDWARE_REV == 102)
    pinMode(43, INPUT);       // BA
    if (digitalRead(43) == HIGH) {
      DiagLog("/HALT OK (BA HIGH)");
    } else {
      DiagLog("/HALT set (BA LOW)");
    }
  #else
    DiagLog("/HALT asserted (Rev4)");
  #endif
#endif

  DiagSetAddressBusOutput();
  DiagSetDataBusInput();
}

void DiagCheckPHI2Clock() {
#if (RPU_OS_HARDWARE_REV == 1) || (RPU_OS_HARDWARE_REV == 2)
  return;
#else
  unsigned long edges = 0;
  unsigned long startUs = micros();

  #if (RPU_OS_HARDWARE_REV == 3) || (RPU_OS_HARDWARE_REV == 100)
    // Mega Pin 3 = PE5
    uint8_t lastState = PINE & 0x20;
    while ((micros() - startUs) < 10000UL) {
      uint8_t state = PINE & 0x20;
      if (state && !lastState) edges++;
      lastState = state;
    }
  #else
    // Mega Pin 39 = PG2
    uint8_t lastState = PING & 0x04;
    while ((micros() - startUs) < 10000UL) {
      uint8_t state = PING & 0x04;
      if (state && !lastState) edges++;
      lastState = state;
    }
  #endif

  unsigned long freqHz = edges * 100UL;
  char buf[32];
  snprintf(buf, sizeof(buf), "PHI2: %lu kHz", freqHz / 1000UL);
  DiagLog(buf);
#endif
}



// ============================================================================
// Bus Lines Stuck-LOW & Pin-Bleed (Crosstalk) Test
// ============================================================================

bool DiagTestBusCrosstalk() {
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 101) || (RPU_OS_HARDWARE_REV == 102)
  const uint8_t PIN_RW = 3;
  const uint8_t BUS_COUNT = 25;
  const uint8_t busPins[BUS_COUNT] = {
    A0, A1, A2, A3, A4, A5, A6, A7,
    A8, A9, A10, A11, A12, A13, A14, A15,
    22, 23, 24, 25, 26, 27, 28, 29,
    PIN_RW
  };
  const char* busNames[BUS_COUNT] = {
    "A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7",
    "A8", "A9", "A10", "A11", "A12", "A13", "A14", "A15",
    "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7",
    "RW"
  };

  char lineBuf[48];
  bool busError = false;
  bool stuckLow[BUS_COUNT];

  // Hold VMA LOW so address decoding stays disabled during bus checks
  DiagSetVMA(false);

  // 1. Check for lines stuck LOW
  DiagLog("Testing bus lines...");
  for (uint8_t i = 0; i < BUS_COUNT; i++) {
    pinMode(busPins[i], INPUT_PULLUP);
  }
  delayMicroseconds(50);

  for (uint8_t i = 0; i < BUS_COUNT; i++) {
    stuckLow[i] = (digitalRead(busPins[i]) == LOW);
    if (stuckLow[i]) {
      snprintf(lineBuf, sizeof(lineBuf), "BUS LOW: %s", busNames[i]);
      DiagLog(lineBuf);
      busError = true;
    }
  }

  // 2. Pin-bleed / crosstalk test (drive one pin LOW, check all others)
  for (uint8_t i = 0; i < BUS_COUNT; i++) {
    if (stuckLow[i]) continue;

    pinMode(busPins[i], OUTPUT);
    digitalWrite(busPins[i], LOW);
    delayMicroseconds(20);

    for (uint8_t j = 0; j < BUS_COUNT; j++) {
      if (i == j || stuckLow[j]) continue;
      if (digitalRead(busPins[j]) == LOW) {
        snprintf(lineBuf, sizeof(lineBuf), "BLEED: %s -> %s", busNames[i], busNames[j]);
        DiagLog(lineBuf);
        busError = true;
      }
    }

    // Toggle HIGH briefly, then return to INPUT_PULLUP
    digitalWrite(busPins[i], HIGH);
    delayMicroseconds(10);
    pinMode(busPins[i], INPUT_PULLUP);
  }

  // Restore bus pin directions before memory/PIA tests
  DiagSetAddressBusOutput();
  DiagSetDataBusInput();
  pinMode(PIN_RW, OUTPUT);
  digitalWrite(PIN_RW, HIGH);

  if (!busError) {
    DiagLog("Bus lines: OK");
  }
  return !busError;
#else
  DiagLog("Bus test skipped");
  return true;
#endif
}


// ============================================================================
// Serial Prompt & Interactive Toggle Navigation Helpers
// ============================================================================

enum DiagNavAction {
  DIAG_NAV_NEXT,
  DIAG_NAV_BACK,
  DIAG_NAV_QUIT
};

// Returns true on 'y'/'Y', false on 'n'/'N'
bool DiagPromptYesNo(const __FlashStringHelper* prompt) {
  while (Serial.available()) Serial.read();
  Serial.print(prompt);
  Serial.println(F(" (y/n)"));

  while (true) {
    if (Serial.available()) {
      char c = Serial.read();
      delay(20);
      while (Serial.available()) Serial.read();
      if (c == 'y' || c == 'Y') return true;
      if (c == 'n' || c == 'N') return false;
    }
  }
}

// Toggles address between addrLow and addrHigh at ~2 Hz until a key is pressed
DiagNavAction DiagToggleUntilKey(uint16_t addrHigh, uint16_t addrLow) {
  bool state = false;
  unsigned long lastToggle = 0;

  while (true) {
    if (Serial.available()) {
      char c = Serial.read();
      delay(20);
      while (Serial.available()) Serial.read();
      if (c == 'b' || c == 'B') return DIAG_NAV_BACK;
      if (c == 'q' || c == 'Q') return DIAG_NAV_QUIT;
      return DIAG_NAV_NEXT;
    }

    unsigned long now = millis();
    if (now - lastToggle >= 250) {
      lastToggle = now;
      state = !state;
      DiagWriteAddressBus(state ? addrHigh : addrLow);
    }
  }
}

// ============================================================================
// Non-Destructive U8 5101 CMOS RAM Test
// ============================================================================

bool DiagTestCMOSRAMNonDestructive() {
  Serial.println(F("Testing U8 5101 CMOS RAM non-destructively (0x0200 - 0x02FF)..."));

  for (uint16_t addr = 0x0200; addr <= 0x02FF; addr++) {
    byte original = RPU_DataReadSlow(addr) & 0x0F;

    RPU_DataWrite(addr, 0x50);
    byte read1 = RPU_DataReadSlow(addr) & 0xF0;

    RPU_DataWrite(addr, 0xA0);
    byte read2 = RPU_DataReadSlow(addr) & 0xF0;

    RPU_DataWrite(addr, original);

    if (read1 != 0x50 || read2 != 0xA0) {
      Serial.print(F("!!! U8 CMOS RAM Error at 0x"));
      Serial.print(addr, HEX);
      Serial.print(F(" (orig=0x"));
      Serial.print(original, HEX);
      Serial.print(F(" (read1=0x"));
      Serial.print(read1, HEX);
      Serial.print(F(", read2=0x"));
      Serial.print(read2, HEX);
      Serial.println(F(")"));
      return false;
    }
  }

  Serial.println(F("U8 5101 CMOS RAM OK (original contents preserved)."));
  return true;
}

// ============================================================================
// Interactive PIA Chip-Select Diagnostics (U10 / U11)
// ============================================================================

void RunPIASelectDiagnostics() {
#if (RPU_OS_HARDWARE_REV == 1) || (RPU_OS_HARDWARE_REV == 2)
  Serial.println(F("PIA Select Diagnostics skipped: Rev 1/2 only supports A0-A4."));
  return;
#else
  struct SelectTest {
    const char* name;
    const char* probePrompt;
    uint16_t addrHigh;
    uint16_t addrLow;
  };

  const SelectTest tests[] = {
    { "A3 -> U10 CS0", "Check U10 pin 22 (CS0) toggles; U11 pin 22 stays LOW.", 0x0008, 0x0000 },
    { "A4 -> U11 CS0", "Check U11 pin 22 (CS0) toggles; U10 pin 22 stays LOW.", 0x0010, 0x0000 },
    { "A7 -> U10 & U11 CS1", "Check U10 pin 24 and U11 pin 24 (CS1) both toggle.", 0x0080, 0x0000 },
    { "A9 (A12=0) -> U10 & U11 /CS2", "Check U10 pin 23 and U11 pin 23 (/CS2) both toggle.", 0x0200, 0x0000 },
    { "A12 (A9=0) -> U10 & U11 /CS2", "Check U10 pin 23 and U11 pin 23 (/CS2) both toggle.", 0x1000, 0x0000 },
    { "A9=0, A12=0 (Steady Active /CS2)", "Check U10 pin 23 and U11 pin 23 stay steady LOW.", 0x0000, 0x0000 },
    { "A9=1, A12=1 (Steady Inactive /CS2)", "Check U10 pin 23 and U11 pin 23 stay steady HIGH.", 0x1200, 0x1200 }
  };

  const int numTests = sizeof(tests) / sizeof(tests[0]);

  Serial.println(F("=== PIA Chip-Select Diagnostics (U10 / U11) ==="));
  Serial.println(F("Controls: [n/Enter]=Next, [b]=Back, [q]=Quit"));

  DiagSetDataBusInput();
  DiagSetAddressBusOutput();
  DiagSetVMA(true);

  while (Serial.available()) Serial.read();

  int i = 0;
  while (i < numTests) {
    Serial.print(F("\n["));
    Serial.print(i + 1);
    Serial.print(F("/"));
    Serial.print(numTests);
    Serial.print(F("] "));
    Serial.println(tests[i].name);
    Serial.print(F("  -> "));
    Serial.println(tests[i].probePrompt);

    DiagNavAction action = DiagToggleUntilKey(tests[i].addrHigh, tests[i].addrLow);
    if (action == DIAG_NAV_QUIT) break;
    if (action == DIAG_NAV_BACK) {
      if (i > 0) i--;
    } else {
      i++;
    }
  }

  DiagClearBus();
  Serial.println(F("\n=== PIA Chip-Select Diagnostics Complete ==="));
#endif
}

// ============================================================================
// Interactive Leon-Style Single-Pin Bus Toggle
// ============================================================================

void RunLeonBusToggle() {
  struct PinToggle {
    const char* label;
    uint16_t mask;
  };

  const PinToggle pins[] = {
    { "A0  -> U6 pin 8  (U7 pin 23, U11 pin 36)", 0x0001 },
    { "A1  -> U6 pin 7  (U7 pin 22, U11 pin 35)", 0x0002 },
    { "A2  -> U6 pin 6  (U7 pin 21)",             0x0004 },
    { "A3  -> U6 pin 5  (U10 pin 22)",            0x0008 },
    { "A4  -> U6 pin 4  (U11 pin 22)",            0x0010 },
#if (RPU_OS_HARDWARE_REV != 1) && (RPU_OS_HARDWARE_REV != 2)
    { "A5  -> U6 pin 3  (U7 pin 18)",             0x0020 },
    { "A6  -> U6 pin 2  (U7 pin 17)",             0x0040 },
    { "A7  -> U6 pin 1  (U10/U11 pin 24)",        0x0080 },
    { "A8  -> U6 pin 23",                         0x0100 },
    { "A9  -> U6 pin 22 (U18 pin 14)",            0x0200 },
    { "A10 -> U6 pin 19",                         0x0400 },
    { "A11 -> U6 pin 18",                         0x0800 },
    { "A12 -> U17/U18 decode",                    0x1000 },
    { "A13 -> U17/U18 decode",                    0x2000 },
    { "A14 -> U17/U18 decode",                    0x4000 },
    { "A15 -> U17/U18 decode",                    0x8000 }
#endif
  };

  const int numPins = sizeof(pins) / sizeof(pins[0]);

  Serial.println(F("=== Leon-Style Single-Pin Bus Toggle ==="));
  Serial.println(F("Controls: [n/Enter]=Next, [b]=Back, [q]=Quit"));

  DiagSetDataBusInput();
  DiagSetAddressBusOutput();
  DiagSetVMA(true);

  while (Serial.available()) Serial.read();

  int i = 0;
  while (i < numPins) {
    Serial.print(F("\n["));
    Serial.print(i + 1);
    Serial.print(F("/"));
    Serial.print(numPins);
    Serial.print(F("] Toggling "));
    Serial.println(pins[i].label);

    DiagNavAction action = DiagToggleUntilKey(pins[i].mask, 0x0000);
    if (action == DIAG_NAV_QUIT) break;
    if (action == DIAG_NAV_BACK) {
      if (i > 0) i--;
    } else {
      i++;
    }
  }

  DiagClearBus();
  Serial.println(F("\n=== Bus Toggle Complete ==="));
}

// ============================================================================
// Main Diagnostic Entry Point
// ============================================================================

void RunBallyMPUDiagnostics() {
  Serial.println("Starting Diagnostics...");
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
  DiagScanI2C();
  DiagOLEDInit();
#endif

  char lineBuf[48];
  DiagLog("Bally MPU Diagnostics");

  DiagInitControlAndHalt();
  DiagCheckPHI2Clock();

  if (!DiagTestBusCrosstalk()) {
    DiagLog("Bus ERR: Halting");
    return;
  }

  // U7 6810 Scratchpad RAM Test (0x0000 - 0x007F)
  DiagLog("Testing U7 6810...");
  bool u7Ok = true;
  for (uint16_t addr = 0x0000; addr <= 0x007F; addr++) {
    RPU_DataWrite(addr, 0x55);
    byte val = RPU_DataRead(addr);
    if (val != 0x55) {
      snprintf(lineBuf, sizeof(lineBuf), "U7 ERR %04X R:%02X", addr, val);
      DiagLog(lineBuf);
      u7Ok = false;
      break;
    }
    RPU_DataWrite(addr, 0xAA);
    val = RPU_DataRead(addr);
    if (val != 0xAA) {
      snprintf(lineBuf, sizeof(lineBuf), "U7 ERR %04X R:%02X", addr, val);
      DiagLog(lineBuf);
      u7Ok = false;
      break;
    }
  }
  if (u7Ok) DiagLog("U7 6810 RAM: OK");

  // 2. U8 5101 CMOS RAM Test (Non-Destructive)
  if (DiagTestCMOSRAMNonDestructive()) {
    DiagLog("U8 5101 CMOS: OK");
  } else {
    DiagLog("U8 5101 CMOS: ERR");
  }

  // PIA U10 (0x0088) and U11 (0x0090) DDR Tests
  const uint16_t piaAddrs[2] = { 0x0088, 0x0090 };
  const char* piaShort[2] = { "U10", "U11" };
  for (int p = 0; p < 2; p++) {
    uint16_t base = piaAddrs[p];
    RPU_DataWrite(base + 1, 0x00); // Select DDRA
    RPU_DataWrite(base + 3, 0x00); // Select DDRB
    RPU_DataWrite(base, 0x55);
    RPU_DataWrite(base + 2, 0x55);
    byte ddra = RPU_DataRead(base);
    byte ddrb = RPU_DataRead(base + 2);
    if (ddra == 0x55 && ddrb == 0x55) {
      snprintf(lineBuf, sizeof(lineBuf), "PIA %s: OK", piaShort[p]);
      DiagLog(lineBuf);
    } else {
      snprintf(lineBuf, sizeof(lineBuf), "PIA %s ERR %02X/%02X", piaShort[p], ddra, ddrb);
      DiagLog(lineBuf);
    }
  }

  // ROM 16-bit Additive Checksums
  const uint16_t romStarts[4] = { 0x1000, 0x1800, 0x5000, 0x5800 };
  const char* romNames[4] = { "U2L", "U6L", "U2H", "U6H" };
  for (int r = 0; r < 4; r++) {
    uint16_t sum = 0;
    for (uint16_t addr = romStarts[r]; addr < romStarts[r] + 0x0800; addr++) {
      sum += RPU_DataRead(addr);
    }
    snprintf(lineBuf, sizeof(lineBuf), "ROM %s: 0x%04X", romNames[r], sum);
    DiagLog(lineBuf);
  }

  // Conditional Interactive Tests
  DiagLog("PIA Select Test? y/n");
  if (DiagPromptYesNo(F("Run PIA Select Diagnostics?"))) {
    RunPIASelectDiagnostics();
  }
  DiagLog("Leon Bus Test? y/n");
  if (DiagPromptYesNo(F("Run Leon Bus Toggle Test?"))) {
    RunLeonBusToggle();
  }

  DiagLog("Diagnostics Complete");
}


#endif