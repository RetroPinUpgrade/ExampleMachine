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

enum DiagICIndex {
  DIAG_IC_1000 = 0,
  DIAG_IC_1800,
  DIAG_IC_5000,
  DIAG_IC_5800,
  DIAG_IC_U7,
  DIAG_IC_U8,
  DIAG_IC_U10,
  DIAG_IC_U11,
  DIAG_IC_COUNT
};

enum DiagICState {
  DIAG_IC_PENDING = 0,
  DIAG_IC_PASS,
  DIAG_IC_FAIL,
  DIAG_IC_EMPTY
};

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

static const char* diagICLabels[DIAG_IC_COUNT] = {
  "1000", "1800", "5000", "5800", "U7", "U8", "U10", "U11"
};
static DiagICState diagICStates[DIAG_IC_COUNT];
static char diagOLEDHeader[DIAG_OLED_COLS + 1] = "IC DIAGNOSTICS";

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

void DiagOLEDClearLog() {
  diagOLEDLineCount = 0;
  for (uint8_t i = 0; i < DIAG_OLED_LINES; i++) {
    diagOLEDBuf[i][0] = '\0';
  }
  if (!diagOLEDReady) return;
  diagDisplay.clearDisplay();
  diagDisplay.display();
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
  diagDisplay.setTextColor(SH110X_WHITE);
  for (uint8_t i = 0; i < diagOLEDLineCount; i++) {
    diagDisplay.setCursor(0, i * 8);
    diagDisplay.print(diagOLEDBuf[i]);
  }
  diagDisplay.display();
}

void DiagOLEDDrawICChip(int16_t x, int16_t y, int16_t w, int16_t h) {
  // IC body
  diagDisplay.drawRect(x, y, w, h, SH110X_WHITE);
  // Pin-1 orientation notch at top center
  diagDisplay.drawCircle(x + (w / 2), y, 3, SH110X_WHITE);
  diagDisplay.fillRect(x + (w / 2) - 3, y - 3, 7, 3, SH110X_BLACK);

  // Side pins
  for (int16_t py = y + 6; py <= y + h - 6; py += 6) {
    diagDisplay.drawFastHLine(x - 3, py, 3, SH110X_WHITE);
    diagDisplay.drawFastHLine(x + w, py, 3, SH110X_WHITE);
  }
}

void DiagOLEDShowBusStrobe() {
  if (!diagOLEDReady) return;

  const int16_t leftX = 8;
  const int16_t rightX = 96;
  const int16_t icY = 12;
  const int16_t icW = 24;
  const int16_t icH = 44;
  const int16_t lineStartX = leftX + icW + 4;
  const int16_t lineEndX = rightX - 4;
  const uint8_t numLines = 6;
  const int16_t lineY[numLines] = { 18, 24, 30, 36, 42, 48 };

  // Strobe through solid and dotted connecting lines for 1 second (10 x 100ms)
  for (uint8_t frame = 0; frame < 10; frame++) {
    diagDisplay.clearDisplay();
    diagDisplay.setTextColor(SH110X_WHITE);
    diagDisplay.setCursor(34, 0);
    diagDisplay.print(F("BUS TEST"));

    DiagOLEDDrawICChip(leftX, icY, icW, icH);
    DiagOLEDDrawICChip(rightX, icY, icW, icH);

    uint8_t activeLine = frame % numLines;
    for (uint8_t l = 0; l < numLines; l++) {
      if (l == activeLine) {
        // Solid line
        diagDisplay.drawFastHLine(lineStartX, lineY[l], lineEndX - lineStartX, SH110X_WHITE);
      } else {
        // Dotted line
        int16_t offset = (frame + l) % 4;
        for (int16_t x = lineStartX + offset; x < lineEndX; x += 4) {
          diagDisplay.drawPixel(x, lineY[l], SH110X_WHITE);
        }
      }
    }

    diagDisplay.display();
    delay(100);
  }
}

void DiagOLEDShowBusResult(bool passed, const char* errMsg) {
  if (!diagOLEDReady) return;

  if (passed) {
    // Flash "Bus connections GOOD" for 1.5 seconds (3 cycles of 250ms on / 250ms off)
    for (uint8_t i = 0; i < 3; i++) {
      diagDisplay.clearDisplay();
      diagDisplay.drawRect(2, 18, 124, 28, SH110X_WHITE);
      diagDisplay.setTextColor(SH110X_WHITE);
      diagDisplay.setCursor(4, 28);
      diagDisplay.print(F("Bus connections GOOD"));
      diagDisplay.display();
      delay(250);

      diagDisplay.clearDisplay();
      diagDisplay.display();
      delay(250);
    }
  } else {
    // Box with error message
    diagDisplay.clearDisplay();
    diagDisplay.fillRect(4, 12, 120, 40, SH110X_BLACK);
    diagDisplay.drawRect(4, 12, 120, 40, SH110X_WHITE);
    diagDisplay.setTextColor(SH110X_WHITE);
    diagDisplay.setCursor(34, 18);
    diagDisplay.print(F("BUS ERROR"));
    diagDisplay.setCursor(10, 34);
    if (errMsg && errMsg[0] != '\0') {
      diagDisplay.print(errMsg);
    } else {
      diagDisplay.print(F("Bus fault"));
    }
    diagDisplay.display();
  }
}

void DiagOLEDDrawICGrid() {
  if (!diagOLEDReady) return;

  const int16_t boxW = 31;
  const int16_t boxH = 22;
  const int16_t colX[4] = { 0, 32, 64, 96 };
  const int16_t rowY[2] = { 14, 40 };

  diagDisplay.clearDisplay();
  diagDisplay.setTextColor(SH110X_WHITE);
  int16_t hdrW = (int16_t)strlen(diagOLEDHeader) * 6;
  int16_t hdrX = (DIAG_OLED_WIDTH - hdrW) / 2;
  if (hdrX < 0) hdrX = 0;
  diagDisplay.setCursor(hdrX, 2);
  diagDisplay.print(diagOLEDHeader);

  for (uint8_t i = 0; i < DIAG_IC_COUNT; i++) {
    int16_t x = colX[i % 4];
    int16_t y = rowY[i / 4];
    const char* label = diagICLabels[i];
    int16_t textW = (int16_t)strlen(label) * 6 - 1;
    int16_t tx = x + (boxW - textW) / 2;
    int16_t ty = y + (boxH - 8) / 2;

    if (diagICStates[i] == DIAG_IC_PASS) {
      // Filled white box with inverted (black) label
      diagDisplay.fillRect(x, y, boxW, boxH, SH110X_WHITE);
      diagDisplay.setTextColor(SH110X_BLACK);
      diagDisplay.setCursor(tx, ty);
      diagDisplay.print(label);
    } else if (diagICStates[i] == DIAG_IC_FAIL) {
      // White outline, black interior, label, and X through it
      diagDisplay.fillRect(x, y, boxW, boxH, SH110X_BLACK);
      diagDisplay.drawRect(x, y, boxW, boxH, SH110X_WHITE);
      diagDisplay.setTextColor(SH110X_WHITE);
      diagDisplay.setCursor(tx, ty);
      diagDisplay.print(label);
      diagDisplay.drawLine(x, y, x + boxW - 1, y + boxH - 1, SH110X_WHITE);
      diagDisplay.drawLine(x + boxW - 1, y, x, y + boxH - 1, SH110X_WHITE);
    } else if (diagICStates[i] == DIAG_IC_EMPTY) {
      // White outline, black interior, label with '?' indicator
      diagDisplay.fillRect(x, y, boxW, boxH, SH110X_BLACK);
      diagDisplay.drawRect(x, y, boxW, boxH, SH110X_WHITE);
      diagDisplay.setTextColor(SH110X_WHITE);
      diagDisplay.setCursor(tx, y + 2);
      diagDisplay.print(label);
      diagDisplay.setCursor(x + (boxW - 5) / 2, y + 12);
      diagDisplay.print(F("?"));
    } else {
      // Pending: white outline, black interior, white label
      diagDisplay.fillRect(x, y, boxW, boxH, SH110X_BLACK);
      diagDisplay.drawRect(x, y, boxW, boxH, SH110X_WHITE);
      diagDisplay.setTextColor(SH110X_WHITE);
      diagDisplay.setCursor(tx, ty);
      diagDisplay.print(label);
    }
  }

  diagDisplay.display();
}

void DiagOLEDInitICGrid() {
  strncpy(diagOLEDHeader, "IC DIAGNOSTICS", DIAG_OLED_COLS);
  diagOLEDHeader[DIAG_OLED_COLS] = '\0';
  diagICLabels[DIAG_IC_U8] = "U8";
  for (uint8_t i = 0; i < DIAG_IC_COUNT; i++) {
    diagICStates[i] = DIAG_IC_PENDING;
  }
  DiagOLEDDrawICGrid();
}

void DiagOLEDSetICState(DiagICIndex ic, DiagICState state) {
  if (ic >= DIAG_IC_COUNT) return;
  diagICStates[ic] = state;
  DiagOLEDDrawICGrid();
}

void DiagOLEDSetICLabel(DiagICIndex ic, const char* label) {
  if (ic >= DIAG_IC_COUNT) return;
  diagICLabels[ic] = label;
  DiagOLEDDrawICGrid();
}

void DiagOLEDSetGridHeader(const char* header) {
  strncpy(diagOLEDHeader, header, DIAG_OLED_COLS);
  diagOLEDHeader[DIAG_OLED_COLS] = '\0';
  DiagOLEDDrawICGrid();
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
  Serial.println(F("HALT: physical switch"));
#elif (RPU_OS_HARDWARE_REV == 3)
  pinMode(3, INPUT);          // PHI2 (CLOCK)
  pinMode(4, OUTPUT);         // VMA
  pinMode(5, OUTPUT);         // R/W
  pinMode(14, OUTPUT);        // /HALT
  digitalWrite(14, LOW);      // Assert /HALT to take bus control
  delay(10);
  Serial.println(F("/HALT asserted (D14)"));
#elif (RPU_OS_HARDWARE_REV == 100)
  pinMode(3, INPUT);          // PHI2
  pinMode(4, OUTPUT);         // VMA
  pinMode(5, OUTPUT);         // R/W
  pinMode(2, OUTPUT);         // BUFFER_DISABLE
  digitalWrite(2, LOW);       // Enable bus buffers
  pinMode(14, OUTPUT);        // /HALT
  digitalWrite(14, LOW);      // Assert /HALT
  delay(10);
  Serial.println(F("/HALT asserted (100)"));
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
      Serial.println(F("/HALT OK (BA HIGH)"));
    } else {
      Serial.println(F("/HALT set (BA LOW)"));
    }
  #else
    Serial.println(F("/HALT asserted (Rev4)"));
  #endif
#endif

  DiagSetAddressBusOutput();
  DiagSetDataBusInput();
}


void DiagCheckPHI2Clock() {
#if (RPU_OS_HARDWARE_REV == 1) || (RPU_OS_HARDWARE_REV == 2)
  return;
#else
  #if (RPU_OS_HARDWARE_REV == 3) || (RPU_OS_HARDWARE_REV == 100)
    #define PHI2_READ() (PINE & 0x20)
  #else
    #define PHI2_READ() (PING & 0x04)
  #endif

  // Pre-check for clock activity (5 ms timeout) so a dead clock does not hang
  bool sawHigh = false;
  bool sawLow = false;
  unsigned long checkStart = micros();
  while ((micros() - checkStart) < 5000UL) {
    if (PHI2_READ()) sawHigh = true;
    else sawLow = true;
    if (sawHigh && sawLow) break;
  }

  if (!sawHigh || !sawLow) {
    Serial.println(F("PHI2: 0 kHz (no clock)"));
    return;
  }

  // Time 1000 cycles in 4 x 250-cycle batches (uint8_t inner loop stays fast enough for 1 MHz)
  unsigned long totalUs = 0;
  for (uint8_t batch = 0; batch < 4; batch++) {
    // Sync to a falling edge before starting the timer
    while (!PHI2_READ());
    while (PHI2_READ());

    unsigned long startUs = micros();
    uint8_t count = 250;
    do {
      while (!PHI2_READ());
      while (PHI2_READ());
    } while (--count);
    totalUs += (micros() - startUs);
  }

  #undef PHI2_READ

  // 1000 cycles / totalUs (in us) = 1,000,000 / totalUs kHz
  unsigned long freqKHz = (totalUs > 0) ? (1000000UL / totalUs) : 0;
  char buf[32];
  snprintf(buf, sizeof(buf), "PHI2: %lu kHz", freqKHz);
  Serial.println(buf);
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
  char firstErr[24] = "";
  bool busError = false;
  bool stuckLow[BUS_COUNT];

  Serial.println(F("Testing bus lines..."));
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
  DiagOLEDShowBusStrobe();
#endif

  // Hold VMA LOW so address decoding stays disabled during bus checks
  DiagSetVMA(false);

  // 1. Check for lines stuck LOW
  for (uint8_t i = 0; i < BUS_COUNT; i++) {
    pinMode(busPins[i], INPUT_PULLUP);
  }
  delayMicroseconds(50);

  for (uint8_t i = 0; i < BUS_COUNT; i++) {
    stuckLow[i] = (digitalRead(busPins[i]) == LOW);
    if (stuckLow[i]) {
      snprintf(lineBuf, sizeof(lineBuf), "BUS LOW: %s", busNames[i]);
      Serial.println(lineBuf);
      if (!busError) {
        strncpy(firstErr, lineBuf, sizeof(firstErr) - 1);
        firstErr[sizeof(firstErr) - 1] = '\0';
      }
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
        Serial.println(lineBuf);
        if (!busError) {
          strncpy(firstErr, lineBuf, sizeof(firstErr) - 1);
          firstErr[sizeof(firstErr) - 1] = '\0';
        }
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
    Serial.println(F("Bus connections GOOD"));
  }
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
  DiagOLEDShowBusResult(!busError, firstErr);
#endif
  return !busError;
#else
  Serial.println(F("Bus test skipped"));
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
// Non-Destructive U8 (and U13 on MPU-200) 5101 CMOS RAM Test
// ============================================================================

bool DiagTestCMOSRAMNonDestructive(bool* fullByteOut = nullptr) {
  Serial.println(F("Testing U8 5101 CMOS RAM non-destructively (0x0200 - 0x02FF)..."));

  bool lowerNibbleOk = true;

  for (uint16_t addr = 0x0200; addr <= 0x02FF; addr++) {
    byte original = RPU_SafeDataRead(addr);

    RPU_SafeDataWrite(addr, 0x55);
    byte read1 = RPU_SafeDataRead(addr);

    RPU_SafeDataWrite(addr, 0xAA);
    byte read2 = RPU_SafeDataRead(addr);

    RPU_SafeDataWrite(addr, original);

    if ((read1 & 0xF0) != 0x50 || (read2 & 0xF0) != 0xA0) {
      Serial.print(F("!!! U8 CMOS RAM Error at 0x"));
      Serial.print(addr, HEX);
      Serial.print(F(" (orig=0x"));
      Serial.print(original, HEX);
      Serial.print(F(", read1=0x"));
      Serial.print(read1, HEX);
      Serial.print(F(", read2=0x"));
      Serial.print(read2, HEX);
      Serial.println(F(")"));
      if (fullByteOut) *fullByteOut = false;
      return false;
    }

    if ((read1 & 0x0F) != 0x05 || (read2 & 0x0F) != 0x0A) {
      lowerNibbleOk = false;
    }
  }

  if (fullByteOut) *fullByteOut = lowerNibbleOk;

  if (lowerNibbleOk) {
    Serial.println(F("U8/U13 5101 CMOS RAM OK - full 8-bit byte detected (Stern MPU-200)."));
  } else {
    Serial.println(F("U8 5101 CMOS RAM OK - upper nibble only (original contents preserved)."));
  }
  return true;
}

void DiagDumpCMOSRAM() {
  char lineBuf[80];
  Serial.println(F("=== CMOS RAM Dump (0x0200 - 0x02FF) ==="));
  Serial.println(F("Addr  00 01 02 03 04 05 06 07  08 09 0A 0B 0C 0D 0E 0F"));

  for (uint16_t row = 0x0200; row <= 0x02F0; row += 16) {
    int pos = snprintf(lineBuf, sizeof(lineBuf), "%04X: ", row);
    for (uint8_t col = 0; col < 16; col++) {
      byte val = RPU_SafeDataRead(row + col);
      if (col == 8) {
        pos += snprintf(lineBuf + pos, sizeof(lineBuf) - pos, " ");
      }
      pos += snprintf(lineBuf + pos, sizeof(lineBuf) - pos, "%02X ", val);
    }
    Serial.println(lineBuf);
  }
}

// ============================================================================
// ROM 512-Byte Block Checksum & 6800 Vector Sanity Check
// ============================================================================

DiagICState DiagTestROMRange(uint16_t startAddr, uint8_t* sum8Out = nullptr, bool* readFailedOut = nullptr) {
  char lineBuf[80];
  uint16_t totalSum = 0;
  bool readFailed = false;
  bool allZero = true;
  bool allFF = true;

  snprintf(lineBuf, sizeof(lineBuf), "Testing ROM 0x%04X - 0x%04X (4 x 512B blocks):", startAddr, startAddr + 0x07FF);
  Serial.println(lineBuf);

  for (uint8_t blk = 0; blk < 4; blk++) {
    uint16_t blkStart = startAddr + ((uint16_t)blk * 0x0200);
    uint16_t sum1 = 0;
    uint16_t sum2 = 0;

    // Pass 1
    for (uint16_t offset = 0; offset < 0x0200; offset++) {
      byte val = RPU_SafeDataRead(blkStart + offset);
      sum1 += val;
      if (val != 0x00) allZero = false;
      if (val != 0xFF) allFF = false;
    }

    // Pass 2 (verify read consistency)
    for (uint16_t offset = 0; offset < 0x0200; offset++) {
      sum2 += RPU_SafeDataRead(blkStart + offset);
    }

    bool blkOk = (sum1 == sum2);
    if (!blkOk) {
      readFailed = true;
    }
    totalSum += sum1;

    if (blkOk) {
      snprintf(lineBuf, sizeof(lineBuf), "  Block %u (0x%04X-0x%04X): sum=0x%04X [OK]",
               blk, blkStart, blkStart + 0x01FF, sum1);
    } else {
      snprintf(lineBuf, sizeof(lineBuf), "  Block %u (0x%04X-0x%04X): sum1=0x%04X sum2=0x%04X [FAIL]",
               blk, blkStart, blkStart + 0x01FF, sum1, sum2);
    }
    Serial.println(lineBuf);
  }

  uint8_t sum8 = (uint8_t)(totalSum & 0xFF);
  if (sum8Out) *sum8Out = sum8;
  if (readFailedOut) *readFailedOut = readFailed;

  DiagICState result;
  const char* statusStr;
  if (readFailed) {
    result = DIAG_IC_FAIL;
    statusStr = "FAIL (unstable reads)";
  } else if (allZero) {
    result = DIAG_IC_EMPTY;
    statusStr = "EMPTY? (all 0x00)";
  } else if (allFF) {
    result = DIAG_IC_EMPTY;
    statusStr = "EMPTY? (all 0xFF)";
  } else if (sum8 != 0x00 && sum8 != 0xFE) {
    result = DIAG_IC_FAIL;
    statusStr = "FAIL (bad 2048B checksum)";
  } else {
    result = DIAG_IC_PASS;
    statusStr = "GOOD DATA";
  }

  snprintf(lineBuf, sizeof(lineBuf), "  => Range 0x%04X total sum=0x%04X (sum8=0x%02X) : %s",
           startAddr, totalSum, sum8, statusStr);
  Serial.println(lineBuf);
  return result;
}


void DiagCheckVectorsAndGuessBoard(bool isMPU200, char* boardGuessOut, size_t outSize) {
  const char* vecNames[4] = { "IRQ", "SWI", "NMI", "RESET" };
  char lineBuf[64];

  Serial.println(F("Checking 6800 vectors at 0x5FF8 - 0x5FFF:"));

  bool allInCodeSpace = true;
  bool anyIn5800 = false;
  bool anyIn1800 = false;

  for (uint8_t i = 0; i < 4; i++) {
    uint16_t addr = 0x5FF8 + (i * 2);
    byte hi = RPU_SafeDataRead(addr);
    byte lo = RPU_SafeDataRead(addr + 1);
    uint16_t vec = ((uint16_t)hi << 8) | lo;

    bool in1xxx = (vec >= 0x1000 && vec <= 0x1FFF);
    bool in5xxx = (vec >= 0x5000 && vec <= 0x5FFF);
    bool valid = in1xxx || in5xxx;
    if (!valid) allInCodeSpace = false;
    if (vec >= 0x5800 && vec <= 0x5FFF) anyIn5800 = true;
    if (vec >= 0x1800 && vec <= 0x1FFF) anyIn1800 = true;

    snprintf(lineBuf, sizeof(lineBuf), "  %-5s (0x%04X): 0x%04X [%s]",
             vecNames[i], addr, vec, valid ? "CODE SPACE" : "OUT OF RANGE");
    Serial.println(lineBuf);
  }

  const char* guess;
  if (isMPU200) {
    guess = allInCodeSpace ? "MPU: -200" : "MPU: -200 (BAD VEC)";
  } else if (!allInCodeSpace) {
    guess = "BAD VECTORS";
  } else if (anyIn5800) {
    guess = "MPU: -35 / -200";
  } else if (anyIn1800) {
    guess = "MPU: -17 / -100";
  } else {
    guess = "MPU: UNKNOWN";
  }

  snprintf(lineBuf, sizeof(lineBuf), "Board guess: %s", guess);
  Serial.println(lineBuf);

  strncpy(boardGuessOut, guess, outSize - 1);
  boardGuessOut[outSize - 1] = '\0';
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
  Serial.println(F("Starting Diagnostics..."));
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
  DiagScanI2C();
  DiagOLEDInit();
#endif

  char lineBuf[48];
  Serial.println(F("Bally MPU Diagnostics"));

  DiagInitControlAndHalt();
  DiagCheckPHI2Clock();

  if (!DiagTestBusCrosstalk()) {
    Serial.println(F("Bus ERR: Halting"));
    return;
  }

  // Show the 8-box diagnostic grid (1000, 1800, 5000, 5800, U7, U8, U10, U11)
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
  DiagOLEDInitICGrid();
#endif

  // U7 6810 Scratchpad RAM Test (0x0000 - 0x007F)
  Serial.println(F("Testing U7 6810..."));
  bool u7Ok = true;
  for (uint16_t addr = 0x0000; addr <= 0x007F; addr++) {
    RPU_SafeDataWrite(addr, 0x55);
    byte val = RPU_SafeDataRead(addr);
    if (val != 0x55) {
      snprintf(lineBuf, sizeof(lineBuf), "U7 ERR %04X R:%02X", addr, val);
      Serial.println(lineBuf);
      u7Ok = false;
      break;
    }
    RPU_SafeDataWrite(addr, 0xAA);
    val = RPU_SafeDataRead(addr);
    if (val != 0xAA) {
      snprintf(lineBuf, sizeof(lineBuf), "U7 ERR %04X R:%02X", addr, val);
      Serial.println(lineBuf);
      u7Ok = false;
      break;
    }
  }
  if (u7Ok) Serial.println(F("U7 6810 RAM: OK"));
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
  DiagOLEDSetICState(DIAG_IC_U7, u7Ok ? DIAG_IC_PASS : DIAG_IC_FAIL);
#endif

  // U8 (and U13 on MPU-200) 5101 CMOS RAM Test (Non-Destructive)
  bool u8FullByte = false;
  bool u8Ok = DiagTestCMOSRAMNonDestructive(&u8FullByte);
  DiagDumpCMOSRAM();
  bool isMPU200 = (u8Ok && u8FullByte);
  if (isMPU200) {
    Serial.println(F("U8/13 5101 CMOS: OK (MPU-200)"));
  } else {
    Serial.println(u8Ok ? F("U8 5101 CMOS: OK") : F("U8 5101 CMOS: ERR"));
  }
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
  if (isMPU200) {
    DiagOLEDSetICLabel(DIAG_IC_U8, "U8/13");
  }
  DiagOLEDSetICState(DIAG_IC_U8, u8Ok ? DIAG_IC_PASS : DIAG_IC_FAIL);
#endif

  // PIA U10 (0x0088) and U11 (0x0090) DDR Tests
  const uint16_t piaAddrs[2] = { 0x0088, 0x0090 };
  const char* piaShort[2] = { "U10", "U11" };
  const DiagICIndex piaIcons[2] = { DIAG_IC_U10, DIAG_IC_U11 };
  for (int p = 0; p < 2; p++) {
    uint16_t base = piaAddrs[p];
    RPU_SafeDataWrite(base + 1, 0x00); // Select DDRA
    RPU_SafeDataWrite(base + 3, 0x00); // Select DDRB
    RPU_SafeDataWrite(base, 0x55);
    RPU_SafeDataWrite(base + 2, 0x55);
    byte ddra = RPU_SafeDataRead(base);
    byte ddrb = RPU_SafeDataRead(base + 2);
    bool piaOk = (ddra == 0x55 && ddrb == 0x55);
    if (piaOk) {
      snprintf(lineBuf, sizeof(lineBuf), "PIA %s: OK", piaShort[p]);
      Serial.println(lineBuf);
    } else {
      snprintf(lineBuf, sizeof(lineBuf), "PIA %s ERR %02X/%02X", piaShort[p], ddra, ddrb);
      Serial.println(lineBuf);
    }
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
    DiagOLEDSetICState(piaIcons[p], piaOk ? DIAG_IC_PASS : DIAG_IC_FAIL);
#endif
  }

// ROM 512-byte block tests for 0x1000, 0x1800, 0x5000, 0x5800
  const uint16_t romStarts[4] = { 0x1000, 0x1800, 0x5000, 0x5800 };
  const DiagICIndex romIcons[4] = { DIAG_IC_1000, DIAG_IC_1800, DIAG_IC_5000, DIAG_IC_5800 };
  DiagICState romStates[4];
  uint8_t romSum8[4];
  bool romReadFailed[4];

  for (uint8_t r = 0; r < 4; r++) {
    romStates[r] = DiagTestROMRange(romStarts[r], &romSum8[r], &romReadFailed[r]);
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
    DiagOLEDSetICState(romIcons[r], romStates[r]);
#endif
  }

  // Early Stern -100 sets checksum 4 KB pairs (0x1000+0x1800 or 0x5000+0x5800) together to 0x00
  for (uint8_t pair = 0; pair < 2; pair++) {
    uint8_t a = pair * 2;
    uint8_t b = a + 1;
    if (romStates[a] == DIAG_IC_FAIL && romStates[b] == DIAG_IC_FAIL &&
        !romReadFailed[a] && !romReadFailed[b] &&
        ((uint8_t)(romSum8[a] + romSum8[b]) == 0x00)) {
      romStates[a] = DIAG_IC_PASS;
      romStates[b] = DIAG_IC_PASS;
      snprintf(lineBuf, sizeof(lineBuf), "  => 4KB 0x%04X+0x%04X sum8=0x00: GOOD",
               romStarts[a], romStarts[b]);
      Serial.println(lineBuf);
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
      DiagOLEDSetICState(romIcons[a], DIAG_IC_PASS);
      DiagOLEDSetICState(romIcons[b], DIAG_IC_PASS);
#endif
    }
  }


  // Sanity-check the 4 6800 vectors at 0x5FF8-0x5FFF and guess board family
  char boardGuess[24];
  DiagCheckVectorsAndGuessBoard(isMPU200, boardGuess, sizeof(boardGuess));
#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
  DiagOLEDSetGridHeader(boardGuess);
#endif

  // Pause 5 seconds to view IC test results before interactive prompts
  delay(5000);

#if (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 102)
  DiagOLEDClearLog();
#endif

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