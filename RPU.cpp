/**************************************************************************
       This file is part of the RPU for Arduino Project.

    I, Dick Hamill, the author of this program disclaim all copyright
    in order to make this program freely available in perpetuity to
    anyone who would like to use it. Dick Hamill, 3/31/2023

    RPU is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    RPU is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    See <https://www.gnu.org/licenses/>.
*/



#include <Arduino.h>
#include <EEPROM.h>
#define RPU_CPP_FILE
#include "RPU_Config.h"
#include "RPU.h"

#if (RPU_OS_HARDWARE_REV>=400)
#define RPU400_PART 1      // the PinNode 400 boards (RP2350): their parts of RPU.cpp are in RPU400.h
#include "RPU400.h"
#endif

#define DEBUG_MESSAGES  0

#ifndef RPU_OS_HARDWARE_REV
#define RPU_OS_HARDWARE_REV 1
#endif

#ifndef LISYOutputSerial
#define LISYOutputSerial  Serial3
#endif

/******************************************************
     The board type, MPU architecture, and supported
     features are all controlled through the
     RPU_Config.h file.
*/
#include "RPU_Config.h"


/******************************************************
     Defines and library variables
*/
#if !defined(RPU_MPU_BUILD_FOR_6800) || (RPU_MPU_BUILD_FOR_6800==1)
boolean UsesM6800Processor = true;
#if (RPU_MPU_ARCHITECTURE>11) && (RPU_OS_HARDWARE_REV<102)
#error "Architecture > 11 doesn't make sense with RPU_MPU_BUILD_FOR_6800=1. Set RPU_MPU_BUILD_FOR_6800 to 0 in RPU_Config.h or choose a different RPU_MPU_ARCHITECTURE"
#endif
#else
boolean UsesM6800Processor = false;
#endif

#ifndef RPU_NUMBER_OF_PLAYER_DISPLAYS
#define RPU_NUMBER_OF_PLAYER_DISPLAYS       4
#endif

#if (RPU_MPU_ARCHITECTURE<10)

#define RPU_NUM_SOLENOIDS               15

#if (RPU_MPU_ARCHITECTURE==5)
// Bally 6803 (Rev 402): the switch matrix is in RPU400.h
#elif defined(RPU_USE_EXTENDED_SWITCHES_ON_PB4)
#define NUM_SWITCH_BYTES                6
#define NUM_SWITCH_BYTES_ON_U10_PORT_A  5
#define MAX_NUM_SWITCHES                48
#define DEFAULT_SOLENOID_STATE          0x8F
#define ST5_CONTINUOUS_SOLENOID_BIT     0x10
#elif defined(RPU_USE_EXTENDED_SWITCHES_ON_PB7)
#define NUM_SWITCH_BYTES                6
#define NUM_SWITCH_BYTES_ON_U10_PORT_A  5
#define MAX_NUM_SWITCHES                48
#define DEFAULT_SOLENOID_STATE          0x1F
#define ST5_CONTINUOUS_SOLENOID_BIT     0x80
#else
#define NUM_SWITCH_BYTES                5
#define NUM_SWITCH_BYTES_ON_U10_PORT_A  5
#define MAX_NUM_SWITCHES                40
#define DEFAULT_SOLENOID_STATE          0x9F
#endif

#if !defined(RPU_OS_SWITCH_DELAY_IN_MICROSECONDS) || !defined(RPU_OS_TIMING_LOOP_PADDING_IN_MICROSECONDS)
#error "Must define RPU_OS_SWITCH_DELAY_IN_MICROSECONDS and RPU_OS_TIMING_LOOP_PADDING_IN_MICROSECONDS in RPU_Config.h"
#endif

#elif (RPU_MPU_ARCHITECTURE >= 10)
boolean GameOverLine = true;
#define RPU_NUM_SOLENOIDS             22
#define NUM_SWITCH_BYTES              8
#define MAX_NUM_SWITCHES              64
#ifndef INTERRUPT_OCR1A_COUNTER
#define INTERRUPT_OCR1A_COUNTER         16574
#endif

volatile byte BoardLEDs = 0;
volatile boolean UpDownSwitch = false;
unsigned short ContinuousSolenoidBits = 0;

volatile byte DisplayCreditDigits[2];
volatile byte DisplayCreditDigitEnable;
volatile byte DisplayBIPDigits[2];
volatile byte DisplayBIPDigitEnable;

#if (RPU_MPU_ARCHITECTURE>=13)
volatile byte DisplayCommas;
#endif

#if (RPU_MPU_ARCHITECTURE == 15)
volatile byte DisplayText[2][RPU_OS_NUM_DIGITS];
#endif

#endif // End of condition based on RPU_MPU_ARCHITECTURE

// Global variables
volatile byte DisplayDigits[5][RPU_OS_NUM_DIGITS];
volatile byte DisplayDigitEnable[5];
volatile boolean DisplayOffCycle = false;
volatile byte CurrentDisplayDigit = 0;
volatile byte LampStates[RPU_NUM_LAMP_BANKS], LampDim1[RPU_NUM_LAMP_BANKS], LampDim2[RPU_NUM_LAMP_BANKS];
volatile byte LampFlashPeriod[RPU_MAX_LAMPS];
byte DimDivisor1 = 2;
byte DimDivisor2 = 3;
static boolean OriginalCPURunning = false;
#if defined(RPU_OS_USE_LAMP_OVERLAYS)
volatile boolean UseLampsOnOverlay = false;
volatile boolean UseLampsOffOverlay = false;
volatile byte LampsOnOverlay[RPU_NUM_LAMP_BANKS];
volatile byte LampsOffOverlay[RPU_NUM_LAMP_BANKS];
#endif

#if (RPU_OS_HARDWARE_REV==200)
volatile byte OldLampStates[RPU_NUM_LAMP_BANKS];
unsigned long LISYLastWatchdog = 0;
volatile byte LISYISRPass = 0;
byte LISYNumSwitches = 0;
byte LISYNumSounds = 64;
byte LISYNumSimpleLamps = 0;
byte LISYSwitchStates[127];
char LISYAPIVersion[32];
char LISYFirmwareVersion[32];
// Forward function references
void RPU_LISYSendGameOverState(boolean gameOver);
void RPU_LISYSendScore(byte displayNumber, byte numDigits);
void RPU_LISYSetSolenoid(boolean solOn, byte solNum);
void RPU_LISYSendSoundCommand(byte soundNum);
#endif

volatile byte SwitchesMinus2[NUM_SWITCH_BYTES];
volatile byte SwitchesMinus1[NUM_SWITCH_BYTES];
volatile byte SwitchesNow[NUM_SWITCH_BYTES];
byte SwitchInverter[NUM_SWITCH_BYTES] = {0x00};

#ifdef RPU_STREAMLINED_IMMEDIATE_SOLENOIDS
#define MAX_IMMEDIATE_STREAMLINED_SOLENOIDS     10
byte ImmediateSolenoidSwitchByte[MAX_IMMEDIATE_STREAMLINED_SOLENOIDS]; // Can't imagine more than 10 immediate solenoids
byte ImmediateSolenoidSwitchFlag[MAX_IMMEDIATE_STREAMLINED_SOLENOIDS]; // Can't imagine more than 10 immediate solenoids
byte ImmediateSolenoidSwitchMask[NUM_SWITCH_BYTES];
#endif

#ifdef RPU_OS_USE_DIP_SWITCHES
byte DipSwitches[4];
#endif

#if (RPU_OS_HARDWARE_REV>2)
#define SOLENOID_STACK_SIZE 150
#else
#define SOLENOID_STACK_SIZE 60
#endif
#define SOLENOID_STACK_EMPTY 0xFF
volatile byte SolenoidStackFirst;
volatile byte SolenoidStackLast;
volatile byte SolenoidStack[SOLENOID_STACK_SIZE];
boolean SolenoidStackEnabled = true;
volatile byte CurrentSolenoidByte = 0xFF;
#ifndef RPU_WRITE_SOLENOID_BYTE    // Bally 6803: RPU400.h
#define RPU_WRITE_SOLENOID_BYTE() RPU_DataWrite(ADDRESS_U11_B, CurrentSolenoidByte)
#endif
volatile byte RevertSolenoidBit = 0x00;
volatile byte NumCyclesBeforeRevertingSolenoidByte = 0;

#define TIMED_SOLENOID_STACK_SIZE 30
struct TimedSolenoidEntry {
  byte inUse;
  unsigned long pushTime;
  byte solenoidNumber;
  byte numPushes;
  byte disableOverride;
};
TimedSolenoidEntry TimedSolenoidStack[TIMED_SOLENOID_STACK_SIZE] = {0, 0, 0, 0, 0};

#define SWITCH_STACK_SIZE   60
#define SWITCH_STACK_EMPTY  0xFF
volatile byte SwitchStackFirst;
volatile byte SwitchStackLast;
volatile byte SwitchStack[SWITCH_STACK_SIZE];


// The WTYPE1 and WTYPE2 sound cards can only play one sound at a time,
// so these structures allow the app to send in as many calls as they
// want, but with a priority and requested amount of time to let
// it play. This could be ported over to other architectures
// like S&T or -51, etc., but right now I've only implemented it for
// MPU Architecture > 9
#if (RPU_MPU_ARCHITECTURE >= 10)

#define SOUND_STACK_SIZE  64
#define SOUND_STACK_EMPTY 0x0000
volatile byte SoundStackFirst;
volatile byte SoundStackLast;
volatile unsigned short SoundStack[SOUND_STACK_SIZE];

#define TIMED_SOUND_STACK_SIZE  20
struct TimedSoundEntry {
  byte inUse;
  unsigned long pushTime;
  unsigned short soundNumber;
  byte numPushes;
};
TimedSoundEntry TimedSoundStack[TIMED_SOUND_STACK_SIZE] = {0, 0, 0, 0};
#endif

#if (RPU_OS_HARDWARE_REV==1)
#if (RPU_MPU_ARCHITECTURE!=1)
#error "RPU_OS_HARDWARE_REV 1 only works on machines with RPU_MPU_ARCHITECTURE of 1"
#endif
#define ADDRESS_U10_A           0x14
#define ADDRESS_U10_A_CONTROL   0x15
#define ADDRESS_U10_B           0x16
#define ADDRESS_U10_B_CONTROL   0x17
#define ADDRESS_U11_A           0x18
#define ADDRESS_U11_A_CONTROL   0x19
#define ADDRESS_U11_B           0x1A
#define ADDRESS_U11_B_CONTROL   0x1B
#define ADDRESS_SB100           0x10

#elif (RPU_OS_HARDWARE_REV==2)
#if (RPU_MPU_ARCHITECTURE!=1)
#error "RPU_OS_HARDWARE_REV 2 only works on machines with RPU_MPU_ARCHITECTURE of 1"
#endif
#define ADDRESS_U10_A           0x00
#define ADDRESS_U10_A_CONTROL   0x01
#define ADDRESS_U10_B           0x02
#define ADDRESS_U10_B_CONTROL   0x03
#define ADDRESS_U11_A           0x08
#define ADDRESS_U11_A_CONTROL   0x09
#define ADDRESS_U11_B           0x0A
#define ADDRESS_U11_B_CONTROL   0x0B
#define ADDRESS_SB100           0x10
#define ADDRESS_SB100_CHIMES    0x18
#define ADDRESS_SB300_SQUARE_WAVES  0x10
#define ADDRESS_SB300_ANALOG        0x18

#elif (RPU_OS_HARDWARE_REV==3) || (RPU_OS_HARDWARE_REV==4)
#if (RPU_MPU_ARCHITECTURE!=1)
#error "RPU_OS_HARDWARE_REV 3 and 4 only work on machines with RPU_MPU_ARCHITECTURE of 1"
#endif
#define ADDRESS_U10_A           0x88
#define ADDRESS_U10_A_CONTROL   0x89
#define ADDRESS_U10_B           0x8A
#define ADDRESS_U10_B_CONTROL   0x8B
#define ADDRESS_U11_A           0x90
#define ADDRESS_U11_A_CONTROL   0x91
#define ADDRESS_U11_B           0x92
#define ADDRESS_U11_B_CONTROL   0x93
#define ADDRESS_SB100           0xA0
#define ADDRESS_SB100_CHIMES    0xC0
#define ADDRESS_SB300_SQUARE_WAVES  0xA0
#define ADDRESS_SB300_ANALOG        0xC0

#elif (RPU_OS_HARDWARE_REV==402)
// The Bally 6803 board's PIA addresses: RPU400.h

#elif (RPU_OS_HARDWARE_REV>=100)
#if (RPU_MPU_ARCHITECTURE<10)
#define ADDRESS_U10_A           0x88
#define ADDRESS_U10_A_CONTROL   0x89
#define ADDRESS_U10_B           0x8A
#define ADDRESS_U10_B_CONTROL   0x8B
#define ADDRESS_U11_A           0x90
#define ADDRESS_U11_A_CONTROL   0x91
#define ADDRESS_U11_B           0x92
#define ADDRESS_U11_B_CONTROL   0x93
#define ADDRESS_SB100           0xA0
#define ADDRESS_SB100_CHIMES    0xC0
#define ADDRESS_SB300_SQUARE_WAVES  0xA0
#define ADDRESS_SB300_ANALOG        0xC0
#else
#define PIA_DISPLAY_PORT_A      0x2800
#define PIA_DISPLAY_CONTROL_A   0x2801
#define PIA_DISPLAY_PORT_B      0x2802
#define PIA_DISPLAY_CONTROL_B   0x2803
#define PIA_SWITCH_PORT_A       0x3000
#define PIA_SWITCH_CONTROL_A    0x3001
#define PIA_SWITCH_PORT_B       0x3002
#define PIA_SWITCH_CONTROL_B    0x3003
#define PIA_LAMPS_PORT_A        0x2400
#define PIA_LAMPS_CONTROL_A     0x2401
#define PIA_LAMPS_PORT_B        0x2402
#define PIA_LAMPS_CONTROL_B     0x2403
#define PIA_SOLENOID_PORT_A     0x2200
#define PIA_SOLENOID_CONTROL_A  0x2201
#define PIA_SOLENOID_PORT_B     0x2202
#define PIA_SOLENOID_CONTROL_B  0x2203
#if (RPU_MPU_ARCHITECTURE==13)
#define PIA_SOUND_COMMA_PORT_A      0x2100
#define PIA_SOUND_COMMA_CONTROL_A   0x2101
#define PIA_SOUND_COMMA_PORT_B      0x2102
#define PIA_SOUND_COMMA_CONTROL_B   0x2103
#endif
#if (RPU_MPU_ARCHITECTURE==15)
#define PIA_SOUND_11_PORT_A             0x2100
#define PIA_SOUND_11_CONTROL_A          0x2101
#define PIA_SOLENOID_11_PORT_B          0x2102
#define PIA_SOLENOID_11_CONTROL_B       0x2103
#define PIA_ALPHA_DISPLAY_PORT_A        0x2C00
#define PIA_ALPHA_DISPLAY_CONTROL_A     0x2C01
#define PIA_ALPHA_DISPLAY_PORT_B        0x2C02
#define PIA_ALPHA_DISPLAY_CONTROL_B     0x2C03
#define PIA_NUM_DISPLAY_PORT_A          0x3400
#define PIA_NUM_DISPLAY_CONTROL_A       0x3401
#define PIA_WIDGET_PORT_B               0x3402
#define PIA_WIDGET_CONTROL_B            0x3403
#endif
#endif

#endif


/******************************************************
     Hardware Interface Functions

     These functions have conditional compilation for different RPU_OS_HARDWARE_REVs

     RPU_OS_HARDWARE_REV 1 - Nano board that plugs into J5 (only works on -17, -35, 100, and 200 MPUs)
     RPU_OS_HARDWARE_REV 2 - Nano board that plugs into J5 (only works on -17, -35, 100, and 200 MPUs)
                             adds support for SB300 sound cards
     RPU_OS_HARDWARE_REV 3 - MEGA2560 PRO board that plugs into J5 (only works on -17, -35, 100, and 200 MPUs)
                             adds support for full address space
     RPU_OS_HARDWARE_REV 4 - MEGA2560 PRO board that plugs into J5 (only works on -17, -35, 100, and 200 MPUs)
                             adds support for OLED display, WIFI, and multiple serial ports
     RPU_OS_HARDWARE_REV 4 - MEGA2560 PRO board that plugs into J5 (only works on -17, -35, 100, and 200 MPUs)
                             adds support for OLED display, WIFI, and multiple serial ports
     RPU_OS_HARDWARE_REV 100 - MEGA2560 PRO board that plugs into processor socket (prototype)
     RPU_OS_HARDWARE_REV 101 - MEGA2560 PRO board that plugs into processor socket
                               adds support for multiple serial ports (limited release)
     RPU_OS_HARDWARE_REV 102 - MEGA2560 PRO board that plugs into processor socket (prototype)
                               adds support for OLED display, WIFI, autodetection of processor type
     RPU_OS_HARDWARE_REV 200 - MEGA2560 PRO embedded on System Alpha MPU
     RPU_OS_HARDWARE_REV 400 - RP2350B (PinNode 400-J5) that plugs into J5 (only works on -17, -35, 100, and 200 MPUs)
                               adds support for WAV sound from an SD card (RPU400Audio) and the PinNode network card
     RPU_OS_HARDWARE_REV 401 - RP2350B (PinNode 400-IC) that plugs into the processor socket of Williams System 4/6
                               (bus master, no CPU; never boots the original game)
     RPU_OS_HARDWARE_REV 402 - RP2350B (PinNode 400-IC) in the processor socket of a Bally 6803 MPU
                               (RPU_MPU_ARCHITECTURE 5; bus master, no CPU)
                                     
*******************************************************/

#if (RPU_OS_HARDWARE_REV==1) or (RPU_OS_HARDWARE_REV==2)

#if defined(__AVR_ATmega2560__)
#error "ATMega requires RPU_OS_HARDWARE_REV of 3, check RPU_Config.h and adjust settings"
#endif

#define RPU_DIAGNOSTIC_PIN 0xFF

// Rev 1 or 2
void RPU_DataWrite(int address, byte data) {

  // Set data pins to output
  // Make pins 5-7 output (and pin 3 for R/W)
  DDRD = DDRD | 0xE8;
  // Make pins 8-12 output
  DDRB = DDRB | 0x1F;

  // Set R/W to LOW
  PORTD = (PORTD & 0xF7);

  // Put data on pins
  // Put lower three bits on 5-7
  PORTD = (PORTD & 0x1F) | ((data & 0x07) << 5);
  // Put upper five bits on 8-12
  PORTB = (PORTB & 0xE0) | (data >> 3);

  // Set up address lines
  PORTC = (PORTC & 0xE0) | address;

  // Wait until clock is high and then 
  // move on after falling edge
  while (!(PIND & 0x10));
  while ((PIND & 0x10));

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTC = PORTC | 0x20;

  // Wait while clock is low
  while (!(PIND & 0x10));

  // Wait while clock is high
  while ((PIND & 0x10));

  // Wait while clock is low
  while (!(PIND & 0x10));

  // Set VMA OFF
  PORTC = PORTC & 0xDF;

  // Unset address lines
  PORTC = PORTC & 0xE0;

  // Set R/W back to HIGH
  PORTD = (PORTD | 0x08);

  // Set data pins to input
  // Make pins 5-7 input
  DDRD = DDRD & 0x1F;
  // Make pins 8-12 input
  DDRB = DDRB & 0xE0;
}

// Rev 1 or 2
byte RPU_DataRead(int address) {

  // Set data pins to input
  // Make pins 5-7 input
  DDRD = DDRD & 0x1F;
  // Make pins 8-12 input
  DDRB = DDRB & 0xE0;

  // Set R/W to HIGH
  DDRD = DDRD | 0x08;
  PORTD = (PORTD | 0x08);

  // Set up address lines
  PORTC = (PORTC & 0xE0) | address;

  // Wait for a falling edge of the clock
  while ((PIND & 0x10));

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTC = PORTC | 0x20;

  // Wait a full clock cycle to make sure data lines are ready
  // (important for faster clocks)
  // Wait while clock is low
  while (!(PIND & 0x10));

  // Wait for a falling edge of the clock
  while ((PIND & 0x10));

  // Wait while clock is low
  while (!(PIND & 0x10));

  byte inputData = (PIND >> 5) | (PINB << 3);

  // Set VMA OFF
  PORTC = PORTC & 0xDF;

  // Wait for a falling edge of the clock
  // Doesn't seem to help  while((PIND & 0x10));

  // Set R/W to LOW
  PORTD = (PORTD & 0xF7);

  // Clear address lines
  PORTC = (PORTC & 0xE0);

  return inputData;
}

// Rev 1 or 2 - Adaptive read that samples just before PHI2 falling edge
byte RPU_DataReadSlow(int address) {

  // Set data pins to input
  // Make pins 5-7 input
  DDRD = DDRD & 0x1F;
  // Make pins 8-12 input
  DDRB = DDRB & 0xE0;

  // Set R/W to HIGH
  DDRD = DDRD | 0x08;
  PORTD = (PORTD | 0x08);

  // Set up address lines
  PORTC = (PORTC & 0xE0) | address;

  // Wait until clock is high, then move on after falling edge
  while (!(PIND & 0x10));
  while ((PIND & 0x10));

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTC = PORTC | 0x20;

  // Wait a full clock cycle to make sure data lines are ready
  // Wait while clock is low
  while (!(PIND & 0x10));

  // Wait for a falling edge of the clock
  while ((PIND & 0x10));

  // Wait while clock is low
  while (!(PIND & 0x10));

  // Sample continuously while PHI2 is HIGH; commit only if PHI2 is still HIGH
  byte sampleD = PIND;
  byte sampleB = PINB;
  while (true) {
    byte d = PIND;
    byte b = PINB;
    if (!(PIND & 0x10)) break;
    sampleD = d;
    sampleB = b;
  }

  byte inputData = (sampleD >> 5) | (sampleB << 3);

  // Set VMA OFF
  PORTC = PORTC & 0xDF;

  // Set R/W to LOW
  PORTD = (PORTD & 0xF7);

  // Clear address lines
  PORTC = (PORTC & 0xE0);

  return inputData;
}



#elif (RPU_OS_HARDWARE_REV==3)

// Rev 3 connections
// Pin D2 = IRQ
// Pin D3 = CLOCK
// Pin D4 = VMA
// Pin D5 = R/W
// Pin D6-12 = D0-D6
// Pin D13 = SWITCH
// Pin D14 = HALT
// Pin D15 = D7
// Pin D16-30 = A0-A14
#define RPU_DIAGNOSTIC_PIN 0xFF

#if defined(__AVR_ATmega328P__)
#error "RPU_OS_HARDWARE_REV 3 requires ATMega2560, check RPU_Config.h and adjust settings"
#endif

// Rev 3
void RPU_DataWrite(int address, byte data) {

  // Set data pins to output
  DDRH = DDRH | 0x78;
  DDRB = DDRB | 0x70;
  DDRJ = DDRJ | 0x01;

  // Set R/W to LOW
  PORTE = (PORTE & 0xF7);

  // Put data on pins
  // Lower Nibble goes on PortH3 through H6
  PORTH = (PORTH & 0x87) | ((data & 0x0F) << 3);
  // Bits 4-6 go on PortB4 through B6
  PORTB = (PORTB & 0x8F) | ((data & 0x70));
  // Bit 7 goes on PortJ0
  PORTJ = (PORTJ & 0xFE) | (data >> 7);

  // Set up address lines
  PORTH = (PORTH & 0xFC) | ((address & 0x0001) << 1) | ((address & 0x0002) >> 1); // A0-A1
  PORTD = (PORTD & 0xF0) | ((address & 0x0004) << 1) | ((address & 0x0008) >> 1) | ((address & 0x0010) >> 3) | ((address & 0x0020) >> 5); // A2-A5
  PORTA = ((address & 0x3FC0) >> 6); // A6-A13
  PORTC = (PORTC & 0x3F) | ((address & 0x4000) >> 7) | ((address & 0x8000) >> 9); // A14-A15

  // Wait until clock is high and then 
  // move on after falling edge
  while (!(PINE & 0x20));
  while ((PINE & 0x20));

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTG = PORTG | 0x20;

  // Wait while clock is low
  while (!(PINE & 0x20));

  // Wait while clock is high
  while ((PINE & 0x20));

  // Wait while clock is low
  while (!(PINE & 0x20));

  // Set VMA OFF
  PORTG = PORTG & 0xDF;

  // Unset address lines
  PORTH = (PORTH & 0xFC);
  PORTD = (PORTD & 0xF0);
  PORTA = 0;
  PORTC = (PORTC & 0x3F);

  // Set R/W back to HIGH
  PORTE = (PORTE | 0x08);

  // Set data pins to input
  DDRH = DDRH & 0x87;
  DDRB = DDRB & 0x8F;
  DDRJ = DDRJ & 0xFE;

}

// Rev 3
byte RPU_DataRead(int address) {

  // Set data pins to input
  DDRH = DDRH & 0x87;
  DDRB = DDRB & 0x8F;
  DDRJ = DDRJ & 0xFE;

  // Set R/W to HIGH
  DDRE = DDRE | 0x08;
  PORTE = (PORTE | 0x08);

  // Set up address lines
  PORTH = (PORTH & 0xFC) | ((address & 0x0001) << 1) | ((address & 0x0002) >> 1); // A0-A1
  PORTD = (PORTD & 0xF0) | ((address & 0x0004) << 1) | ((address & 0x0008) >> 1) | ((address & 0x0010) >> 3) | ((address & 0x0020) >> 5); // A2-A5
  PORTA = ((address & 0x3FC0) >> 6); // A6-A13
  PORTC = (PORTC & 0x3F) | ((address & 0x4000) >> 7) | ((address & 0x8000) >> 9); // A14-A15

  // Wait until clock is high and then 
  // move on after falling edge
  while (!(PINE & 0x20));
  while ((PINE & 0x20));

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTG = PORTG | 0x20;

  // Wait a full clock cycle to make sure data lines are ready
  // (important for faster clocks)
  // Wait while clock is low
  while (!(PINE & 0x20));

  // Wait for a falling edge of the clock
  while ((PINE & 0x20));

  // Wait while clock is low
  while (!(PINE & 0x20));

  byte inputData;
  inputData = (PINH & 0x78) >> 3;
  inputData |= (PINB & 0x70);
  inputData |= PINJ << 7;

  // Set VMA OFF
  PORTG = PORTG & 0xDF;

  // Set R/W to LOW
  PORTE = (PORTE & 0xF7);

  // Unset address lines
  PORTH = (PORTH & 0xFC);
  PORTD = (PORTD & 0xF0);
  PORTA = 0;
  PORTC = (PORTC & 0x3F);

  return inputData;
}

// Rev 3 - Adaptive read that samples just before PHI2 falling edge
byte RPU_DataReadSlow(int address) {

  // Set data pins to input
  DDRH = DDRH & 0x87;
  DDRB = DDRB & 0x8F;
  DDRJ = DDRJ & 0xFE;

  // Set R/W to HIGH
  DDRE = DDRE | 0x08;
  PORTE = (PORTE | 0x08);

  // Set up address lines
  PORTH = (PORTH & 0xFC) | ((address & 0x0001) << 1) | ((address & 0x0002) >> 1); // A0-A1
  PORTD = (PORTD & 0xF0) | ((address & 0x0004) << 1) | ((address & 0x0008) >> 1) | ((address & 0x0010) >> 3) | ((address & 0x0020) >> 5); // A2-A5
  PORTA = ((address & 0x3FC0) >> 6); // A6-A13
  PORTC = (PORTC & 0x3F) | ((address & 0x4000) >> 7) | ((address & 0x8000) >> 9); // A14-A15

  // Wait until clock is high and then
  // move on after falling edge
  while (!(PINE & 0x20));
  while ((PINE & 0x20));

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTG = PORTG | 0x20;

  // Wait a full clock cycle to make sure data lines are ready
  // Wait while clock is low
  while (!(PINE & 0x20));

  // Wait for a falling edge of the clock
  while ((PINE & 0x20));

  // Wait while clock is low
  while (!(PINE & 0x20));

  // Sample continuously while PHI2 is HIGH; commit only if PHI2 is still HIGH
  byte sampleH = PINH;
  byte sampleB = PINB;
  byte sampleJ = PINJ;
  while (true) {
    byte h = PINH;
    byte b = PINB;
    byte j = PINJ;
    if (!(PINE & 0x20)) break;
    sampleH = h;
    sampleB = b;
    sampleJ = j;
  }

  byte inputData;
  inputData = (sampleH & 0x78) >> 3;
  inputData |= (sampleB & 0x70);
  inputData |= sampleJ << 7;

  // Set VMA OFF
  PORTG = PORTG & 0xDF;

  // Set R/W to LOW
  PORTE = (PORTE & 0xF7);

  // Unset address lines
  PORTH = (PORTH & 0xFC);
  PORTD = (PORTD & 0xF0);
  PORTA = 0;
  PORTC = (PORTC & 0x3F);

  return inputData;
}


#elif (RPU_OS_HARDWARE_REV==4)

// Rev 3 connections
// Pin D2 = IRQ
// Pin D3 = CLOCK
// Pin D4 = VMA
// Pin D5 = R/W
// Pin D6-12 = D0-D6
// Pin D13 = SWITCH
// Pin D14 = HALT
// Pin D15 = D7
// Pin D16-30 = A0-A14

#if defined(__AVR_ATmega328P__)
#error "RPU_OS_HARDWARE_REV 4 requires ATMega2560, check RPU_Config.h and adjust settings"
#endif

#define RPU_VMA_PIN                   40
#define RPU_RW_PIN                    3
#define RPU_PHI2_PIN                  39
#define RPU_SWITCH_PIN                38
#define RPU_BUFFER_DISABLE            5
#define RPU_HALT_PIN                  41
#define RPU_RESET_PIN                 42
#define RPU_DIAGNOSTIC_PIN            44
#define RPU_PINS_OUTPUT true
#define RPU_PINS_INPUT false

// REVISION 4 HARDWARE
void RPU_SetAddressPinsDirection(boolean pinsOutput) {
  for (int count = 0; count < 16; count++) {
    pinMode(A0 + count, pinsOutput ? OUTPUT : INPUT);
  }
}

// REVISION 4 HARDWARE
void RPU_SetDataPinsDirection(boolean pinsOutput) {
  for (int count = 0; count < 8; count++) {
    pinMode(22 + count, pinsOutput ? OUTPUT : INPUT);
  }
}


// REVISION 4 HARDWARE
void RPU_DataWrite(int address, byte data) {

  // Set data pins to output
  DDRA = 0xFF;

  // Set R/W to LOW
  PORTE = (PORTE & 0xDF);

  // Put data on pins
  PORTA = data;

  // Set up address lines
  PORTF = (byte)(address & 0x00FF);
  PORTK = (byte)(address / 256);

  if (UsesM6800Processor) {    
    // Wait until clock is high and then 
    // move on after falling edge
    while (!(PING & 0x04));
    while ((PING & 0x04));
  } else {
    // Set clock low (PG2) (if 6802/8)
    PORTG &= ~0x04;
  }

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTG = PORTG | 0x02;

  if (UsesM6800Processor) {
    // Wait while clock is low
    while (!(PING & 0x04));

    // Wait while clock is high
    while ((PING & 0x04));

    // Wait while clock is low
    while (!(PING & 0x04));
  } else {
    // Set clock high
    PORTG |= 0x04;

    // Set clock low
    PORTG &= ~0x04;

    // Set clock high
    PORTG |= 0x04;
  }

  // Set VMA OFF
  PORTG = PORTG & 0xFD;

  // Unset address lines
  PORTF = 0x00;
  PORTK = 0x00;

  // Set R/W back to HIGH
  PORTE = (PORTE | 0x20);

  // Set data pins to input
  DDRA = 0x00;

}

// REVISION 4 HARDWARE
byte RPU_DataRead(int address) {

  // Set data pins to input
  DDRA = 0x00;

  // Set R/W to HIGH
  DDRE = DDRE | 0x20;
  PORTE = (PORTE | 0x20);

  // Set up address lines
  PORTF = (byte)(address & 0x00FF);
  PORTK = (byte)(address / 256);

  if (UsesM6800Processor) {
    // Wait for a falling edge of the clock
    while (!(PING & 0x04));
    while ((PING & 0x04));
  } else {
    // Set clock low
    PORTG &= ~0x04;
  }

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTG = PORTG | 0x02;

  if (UsesM6800Processor) {
    // Wait a full clock cycle to make sure data lines are ready
    // (important for faster clocks)
    // Wait while clock is low
    while (!(PING & 0x04));

    // Wait for a falling edge of the clock
    while ((PING & 0x04));

    // Wait while clock is low
    while (!(PING & 0x04));
  } else {
    // Set clock high
    PORTG |= 0x04;

    // Set clock low
    PORTG &= ~0x04;

    // Set clock high
    PORTG |= 0x04;
  }

  byte inputData;
  inputData = PINA;

  // Set VMA OFF
  PORTG = PORTG & 0xFD;

  // Set R/W to LOW
  PORTE = (PORTE & 0xDF);

  // Unset address lines
  PORTF = 0x00;
  PORTK = 0x00;

  return inputData;
}

// REVISION 4 HARDWARE - Adaptive read that samples just before PHI2 falling edge
byte RPU_DataReadSlow(int address) {

  // Set data pins to input
  DDRA = 0x00;

  // Set R/W to HIGH
  DDRE = DDRE | 0x20;
  PORTE = (PORTE | 0x20);

  // Set up address lines
  PORTF = (byte)(address & 0x00FF);
  PORTK = (byte)(address / 256);

  if (UsesM6800Processor) {
    // Wait for a falling edge of the clock
    while (!(PING & 0x04));
    while ((PING & 0x04));
  } else {
    // Set clock low
    PORTG &= ~0x04;
  }

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTG = PORTG | 0x02;

  byte inputData;

  if (UsesM6800Processor) {
    // Wait while clock is low
    while (!(PING & 0x04));

    // Wait for a falling edge of the clock
    while ((PING & 0x04));

    // Wait while clock is low
    while (!(PING & 0x04));

    // Sample continuously while PHI2 is HIGH; commit only if PHI2 is still HIGH
    inputData = PINA;
    while (true) {
      byte sample = PINA;
      if (!(PING & 0x04)) break;
      inputData = sample;
    }
  } else {
    // Set clock high
    PORTG |= 0x04;

    // Set clock low
    PORTG &= ~0x04;

    // Set clock high and hold for 1 us before sampling
    PORTG |= 0x04;
    delayMicroseconds(1);

    inputData = PINA;
  }

  // Set VMA OFF
  PORTG = PORTG & 0xFD;

  // Set R/W to LOW
  PORTE = (PORTE & 0xDF);

  // Unset address lines
  PORTF = 0x00;
  PORTK = 0x00;

  return inputData;
}


#elif (RPU_OS_HARDWARE_REV==100)

#if defined(__AVR_ATmega328P__)
#error "RPU_OS_HARDWARE_REV 100 requires ATMega2560, check RPU_Config.h and adjust settings"
#endif

#define RPU_VMA_PIN         4
#define RPU_RW_PIN          5
#define RPU_PHI2_PIN        3
#define RPU_SWITCH_PIN      13
#define RPU_BUFFER_DISABLE  2
#define RPU_HALT_PIN        14
#define RPU_RESET_PIN       14
#define RPU_PINS_OUTPUT true
#define RPU_PINS_INPUT false

// REV 100 HARDWARE
void RPU_SetAddressPinsDirection(boolean pinsOutput) {
  for (int count = 0; count < 16; count++) {
    pinMode(16 + count, pinsOutput ? OUTPUT : INPUT);
  }
}

// REV 100 HARDWARE
void RPU_SetDataPinsDirection(boolean pinsOutput) {
  for (int count = 0; count < 7; count++) {
    pinMode(6 + count, pinsOutput ? OUTPUT : INPUT);
  }
  pinMode(15, pinsOutput ? OUTPUT : INPUT);
}

// REV 100 HARDWARE
void RPU_DataWrite(int address, byte data) {

  // Set data pins to output
  DDRH = DDRH | 0x78;
  DDRB = DDRB | 0x70;
  DDRJ = DDRJ | 0x01;

  // Set R/W to LOW
  PORTE = (PORTE & 0xF7);

  // Put data on pins
  // Lower Nibble goes on PortH3 through H6
  PORTH = (PORTH & 0x87) | ((data & 0x0F) << 3);
  // Bits 4-6 go on PortB4 through B6
  PORTB = (PORTB & 0x8F) | ((data & 0x70));
  // Bit 7 goes on PortJ0
  PORTJ = (PORTJ & 0xFE) | (data >> 7);

  // Set up address lines
  PORTH = (PORTH & 0xFC) | ((address & 0x0001) << 1) | ((address & 0x0002) >> 1); // A0-A1
  PORTD = (PORTD & 0xF0) | ((address & 0x0004) << 1) | ((address & 0x0008) >> 1) | ((address & 0x0010) >> 3) | ((address & 0x0020) >> 5); // A2-A5
  PORTA = ((address & 0x3FC0) >> 6); // A6-A13
  PORTC = (PORTC & 0x3F) | ((address & 0x4000) >> 7) | ((address & 0x8000) >> 9); // A14-A15

  // Set clock low
  PORTE &= ~0x20;

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTG = PORTG | 0x20;

  // Set clock high
  PORTE |= 0x20;

  // Set clock low
  PORTE &= ~0x20;

  // Set clock high
  PORTE |= 0x20;

  // Set VMA OFF
  PORTG = PORTG & 0xDF;

  // Unset address lines
  PORTH = (PORTH & 0xFC);
  PORTD = (PORTD & 0xF0);
  PORTA = 0;
  PORTC = (PORTC & 0x3F);

  // Set R/W back to HIGH
  PORTE = (PORTE | 0x08);

  // Set data pins to input
  DDRH = DDRH & 0x87;
  DDRB = DDRB & 0x8F;
  DDRJ = DDRJ & 0xFE;

}

// REV 100 HARDWARE
byte RPU_DataRead(int address) {

  // Set data pins to input
  DDRH = DDRH & 0x87;
  DDRB = DDRB & 0x8F;
  DDRJ = DDRJ & 0xFE;

  // Set R/W to HIGH
  DDRE = DDRE | 0x08;
  PORTE = (PORTE | 0x08);

  // Set up address lines
  PORTH = (PORTH & 0xFC) | ((address & 0x0001) << 1) | ((address & 0x0002) >> 1); // A0-A1
  PORTD = (PORTD & 0xF0) | ((address & 0x0004) << 1) | ((address & 0x0008) >> 1) | ((address & 0x0010) >> 3) | ((address & 0x0020) >> 5); // A2-A5
  PORTA = ((address & 0x3FC0) >> 6); // A6-A13
  PORTC = (PORTC & 0x3F) | ((address & 0x4000) >> 7) | ((address & 0x8000) >> 9); // A14-A15

  // Set clock low
  PORTE &= ~0x20;

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTG = PORTG | 0x20;

  // Set clock high
  PORTE |= 0x20;

  // Set clock low
  PORTE &= ~0x20;

  // Set clock high
  PORTE |= 0x20;

  byte inputData;
  inputData = (PINH & 0x78) >> 3;
  inputData |= (PINB & 0x70);
  inputData |= PINJ << 7;

  // Set VMA OFF
  PORTG = PORTG & 0xDF;

  // Set R/W to LOW
  PORTE = (PORTE & 0xF7);

  // Unset address lines
  PORTH = (PORTH & 0xFC);
  PORTD = (PORTD & 0xF0);
  PORTA = 0;
  PORTC = (PORTC & 0x3F);

  return inputData;
}


// REV 100 HARDWARE - Slow read for worst-case 650 ns 5101 CMOS RAM
byte RPU_DataReadSlow(int address) {

  // Set data pins to input
  DDRH = DDRH & 0x87;
  DDRB = DDRB & 0x8F;
  DDRJ = DDRJ & 0xFE;

  // Set R/W to HIGH
  DDRE = DDRE | 0x08;
  PORTE = (PORTE | 0x08);

  // Set up address lines
  PORTH = (PORTH & 0xFC) | ((address & 0x0001) << 1) | ((address & 0x0002) >> 1); // A0-A1
  PORTD = (PORTD & 0xF0) | ((address & 0x0004) << 1) | ((address & 0x0008) >> 1) | ((address & 0x0010) >> 3) | ((address & 0x0020) >> 5); // A2-A5
  PORTA = ((address & 0x3FC0) >> 6); // A6-A13
  PORTC = (PORTC & 0x3F) | ((address & 0x4000) >> 7) | ((address & 0x8000) >> 9); // A14-A15

  // Set clock low
  PORTE &= ~0x20;

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTG = PORTG | 0x20;

  // Set clock high
  PORTE |= 0x20;

  // Set clock low
  PORTE &= ~0x20;

  // Set clock high and hold for 1 us before sampling
  PORTE |= 0x20;
  delayMicroseconds(1);

  byte inputData;
  inputData = (PINH & 0x78) >> 3;
  inputData |= (PINB & 0x70);
  inputData |= PINJ << 7;

  // Set VMA OFF
  PORTG = PORTG & 0xDF;

  // Set R/W to LOW
  PORTE = (PORTE & 0xF7);

  // Unset address lines
  PORTH = (PORTH & 0xFC);
  PORTD = (PORTD & 0xF0);
  PORTA = 0;
  PORTC = (PORTC & 0x3F);

  return inputData;
}


#elif (RPU_OS_HARDWARE_REV==101) || (RPU_OS_HARDWARE_REV==102)

#if defined(__AVR_ATmega328P__)
#error "RPU_OS_HARDWARE_REV >100 requires ATMega2560, check RPU_Config.h and adjust settings"
#endif

#define RPU_VMA_PIN                   40
#define RPU_RW_PIN                    3
#define RPU_PHI2_PIN                  39
#define RPU_SWITCH_PIN                38
#define RPU_BUFFER_DISABLE            5
#define RPU_HALT_PIN                  41
#define RPU_RESET_PIN                 42
#define RPU_BA_PIN                    43
#define RPU_DIAGNOSTIC_PIN            44
#define RPU_DISABLE_PHI_FROM_MPU      7
#define RPU_DISABLE_PHI_FROM_CPU      6
#define RPU_BOARD_SEL_0               30
#define RPU_BOARD_SEL_1               31
#define RPU_BOARD_SEL_2               32
#define RPU_BOARD_SEL_3               33
#define RPU_PINS_OUTPUT       true
#define RPU_PINS_INPUT        false

// REVISION 101/102 HARDWARE
void RPU_SetAddressPinsDirection(boolean pinsOutput) {
  for (int count = 0; count < 16; count++) {
    pinMode(A0 + count, pinsOutput ? OUTPUT : INPUT);
  }
}

// REVISION 101/102 HARDWARE
void RPU_SetDataPinsDirection(boolean pinsOutput) {
  for (int count = 0; count < 8; count++) {
    pinMode(22 + count, pinsOutput ? OUTPUT : INPUT);
  }
}

// REVISION 101/102 HARDWARE
void RPU_DataWrite(int address, byte data) {

  // Set data pins to output
  DDRA = 0xFF;

  // Set R/W to LOW
  PORTE = (PORTE & 0xDF);

  // Put data on pins
  PORTA = data;

  // Set up address lines
  PORTF = (byte)(address & 0x00FF);
  PORTK = (byte)(address / 256);

  if (UsesM6800Processor) {
    // Wait until clock is high and then 
    // move on after falling edge
    while (!(PING & 0x04));
    while ((PING & 0x04));
  } else {
    // Set clock low (PG2) (if 6802/8)
    PORTG &= ~0x04;
  }

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTG = PORTG | 0x02;

  if (UsesM6800Processor) {
    // Wait while clock is low
    while (!(PING & 0x04));

    // Wait while clock is high
    while ((PING & 0x04));

    // Wait while clock is low
    while (!(PING & 0x04));
  } else {
    // Set clock high
    PORTG |= 0x04;

    // Set clock low
    PORTG &= ~0x04;

    // Set clock high
    PORTG |= 0x04;
  }

  // Set VMA OFF
  PORTG = PORTG & 0xFD;

  // Unset address lines
  PORTF = 0x00;
  PORTK = 0x00;

  // Set R/W back to HIGH
  PORTE = (PORTE | 0x20);

  // Set data pins to input
  DDRA = 0x00;

}

// REVISION 101/102 HARDWARE
byte RPU_DataRead(int address) {

  // Set data pins to input
  DDRA = 0x00;

  // Set R/W to HIGH
  DDRE = DDRE | 0x20;
  PORTE = (PORTE | 0x20);

  // Set up address lines
  PORTF = (byte)(address & 0x00FF);
  PORTK = (byte)(address / 256);

  if (UsesM6800Processor) {
    // Wait until clock is high and then 
    // move on after falling edge
    while (!(PING & 0x04));
    while ((PING & 0x04));
  } else {
    // Set clock low
    PORTG &= ~0x04;
  }

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTG = PORTG | 0x02;

  if (UsesM6800Processor) {
    // Wait a full clock cycle to make sure data lines are ready
    // (important for faster clocks)
    // Wait while clock is low
    while (!(PING & 0x04));

    // Wait for a falling edge of the clock
    while ((PING & 0x04));

    // Wait while clock is low
    while (!(PING & 0x04));
  } else {
    // Set clock high
    PORTG |= 0x04;

    // Set clock low
    PORTG &= ~0x04;

    // Set clock high
    PORTG |= 0x04;
  }

  byte inputData;
  inputData = PINA;

  // Set VMA OFF
  PORTG = PORTG & 0xFD;

  // Set R/W to LOW
  PORTE = (PORTE & 0xDF);

  // Unset address lines
  PORTF = 0x00;
  PORTK = 0x00;

  return inputData;
}

// REVISION 101/102 HARDWARE - Adaptive read that samples just before PHI2 falling edge
byte RPU_DataReadSlow(int address) {

  // Set data pins to input
  DDRA = 0x00;

  // Set R/W to HIGH
  DDRE = DDRE | 0x20;
  PORTE = (PORTE | 0x20);

  // Set up address lines
  PORTF = (byte)(address & 0x00FF);
  PORTK = (byte)(address / 256);

  if (UsesM6800Processor) {
    // Wait until clock is high and then
    // move on after falling edge
    while (!(PING & 0x04));
    while ((PING & 0x04));
  } else {
    // Set clock low
    PORTG &= ~0x04;
  }

  // Pulse VMA over one clock cycle
  // Set VMA ON
  PORTG = PORTG | 0x02;

  byte inputData;

  if (UsesM6800Processor) {
    // Wait while clock is low
    while (!(PING & 0x04));

    // Wait for a falling edge of the clock
    while ((PING & 0x04));

    // Wait while clock is low
    while (!(PING & 0x04));

    // Sample continuously while PHI2 is HIGH; commit only if PHI2 is still HIGH
    inputData = PINA;
    while (true) {
      byte sample = PINA;
      if (!(PING & 0x04)) break;
      inputData = sample;
    }
  } else {
    // Set clock high
    PORTG |= 0x04;

    // Set clock low
    PORTG &= ~0x04;

    // Set clock high and hold for 1 us before sampling
    PORTG |= 0x04;
    delayMicroseconds(1);

    inputData = PINA;
  }

  // Set VMA OFF
  PORTG = PORTG & 0xFD;

  // Set R/W to LOW
  PORTE = (PORTE & 0xDF);

  // Unset address lines
  PORTF = 0x00;
  PORTK = 0x00;

  return inputData;
}

#elif (RPU_OS_HARDWARE_REV>=400)
#define RPU400_PART 2      // the PinNode 400 boards' bus
#include "RPU400.h"

#elif (RPU_OS_HARDWARE_REV==200)

#if defined(__AVR_ATmega328P__)
#error "RPU_OS_HARDWARE_REV >100 requires ATMega2560, check RPU_Config.h and adjust settings"
#endif

#define RPU_DIAGNOSTIC_PIN            10
#define RPU_VMA_PIN                   255
#define RPU_RW_PIN                    255
#define RPU_PHI2_PIN                  255
#define RPU_SWITCH_PIN                11
#define RPU_BUFFER_DISABLE            255
#define RPU_HALT_PIN                  255
#define RPU_RESET_PIN                 255
#define RPU_BA_PIN                    255
#define RPU_DISABLE_PHI_FROM_MPU      255
#define RPU_DISABLE_PHI_FROM_CPU      255
#define RPU_BOARD_SEL_0               255
#define RPU_BOARD_SEL_1               255
#define RPU_BOARD_SEL_2               255
#define RPU_BOARD_SEL_3               255
#define RPU_PINS_OUTPUT       true
#define RPU_PINS_INPUT        false

// REVISION 200 HARDWARE
void RPU_SetAddressPinsDirection(boolean pinsOutput) {}
// REVISION 200 HARDWARE
void RPU_SetDataPinsDirection(boolean pinsOutput) {}
// REVISION 200 HARDWARE
void RPU_DataWrite(int address, byte data) {}
// REVISION 200 HARDWARE
byte RPU_DataRead(int address) { return 0; }
byte RPU_DataReadSlow(int address) { return 0; }

#else
#error "RPU Hardware Definition Not Recognized"
#endif


#if (RPU_MPU_ARCHITECTURE==5)
// Bally 6803 (Rev 402): RPU400.h
#elif (RPU_MPU_ARCHITECTURE<10)

// RPU_MPU_ARCHITECTURE < 10
void TestLightOn() {
  RPU_DataWrite(ADDRESS_U11_A_CONTROL, RPU_DataRead(ADDRESS_U11_A_CONTROL) | 0x08);
}

// RPU_MPU_ARCHITECTURE < 10
void TestLightOff() {
  RPU_DataWrite(ADDRESS_U11_A_CONTROL, RPU_DataRead(ADDRESS_U11_A_CONTROL) & 0xF7);
}

// RPU_MPU_ARCHITECTURE < 10
void InitializeU10PIA() {
  // CA1 - Self Test Switch
  // CB1 - zero crossing detector
  // CA2 - NOR'd with display latch strobe
  // CB2 - lamp strobe 1
  // PA0-7 - output for switch bank, lamps, and BCD
  // PB0-7 - switch returns

  RPU_DataWrite(ADDRESS_U10_A_CONTROL, 0x38);
  // Set up U10A as output
  RPU_DataWrite(ADDRESS_U10_A, 0xFF);
  // Set bit 3 to write data
  RPU_DataWrite(ADDRESS_U10_A_CONTROL, RPU_DataRead(ADDRESS_U10_A_CONTROL) | 0x04);
  // Store F0 in U10A Output
  RPU_DataWrite(ADDRESS_U10_A, 0xF0);

  RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x33);
  // Set up U10B as input
  RPU_DataWrite(ADDRESS_U10_B, 0x00);
  // Set bit 3 so future reads will read data
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, RPU_DataRead(ADDRESS_U10_B_CONTROL) | 0x04);

}

#ifdef RPU_OS_USE_DIP_SWITCHES
// RPU_MPU_ARCHITECTURE < 10
void ReadDipSwitches() {
  byte backupU10A = RPU_DataRead(ADDRESS_U10_A);
  byte backupU10BControl = RPU_DataRead(ADDRESS_U10_B_CONTROL);

  // Turn on Switch strobe 5 & Read Switches
  RPU_DataWrite(ADDRESS_U10_A, 0x20);
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, backupU10BControl & 0xF7);
  // Wait for switch capacitors to charge
  delayMicroseconds(RPU_OS_SWITCH_DELAY_IN_MICROSECONDS);
  DipSwitches[0] = RPU_DataRead(ADDRESS_U10_B);

  // Turn on Switch strobe 6 & Read Switches
  RPU_DataWrite(ADDRESS_U10_A, 0x40);
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, backupU10BControl & 0xF7);
  // Wait for switch capacitors to charge
  delayMicroseconds(RPU_OS_SWITCH_DELAY_IN_MICROSECONDS);
  DipSwitches[1] = RPU_DataRead(ADDRESS_U10_B);

  // Turn on Switch strobe 7 & Read Switches
  RPU_DataWrite(ADDRESS_U10_A, 0x80);
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, backupU10BControl & 0xF7);
  // Wait for switch capacitors to charge
  delayMicroseconds(RPU_OS_SWITCH_DELAY_IN_MICROSECONDS);
  DipSwitches[2] = RPU_DataRead(ADDRESS_U10_B);

  // Turn on U10 CB2 (strobe 8) and read switches
  RPU_DataWrite(ADDRESS_U10_A, 0x00);
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, backupU10BControl | 0x08);
  // Wait for switch capacitors to charge
  delayMicroseconds(RPU_OS_SWITCH_DELAY_IN_MICROSECONDS);
  DipSwitches[3] = RPU_DataRead(ADDRESS_U10_B);

  RPU_DataWrite(ADDRESS_U10_B_CONTROL, backupU10BControl);
  RPU_DataWrite(ADDRESS_U10_A, backupU10A);
}
#endif

// RPU_MPU_ARCHITECTURE < 10
void InitializeU11PIA() {
  // CA1 - Display interrupt generator
  // CB1 - test connector pin 32
  // CA2 - lamp strobe 2
  // CB2 - solenoid bank select
  // PA0-7 - display digit enable
  // PB0-7 - solenoid data

  RPU_DataWrite(ADDRESS_U11_A_CONTROL, 0x30);
  // Set up U11A as output
  RPU_DataWrite(ADDRESS_U11_A, 0xFF);
  // Set bit 3 to write data
  RPU_DataWrite(ADDRESS_U11_A_CONTROL, RPU_DataRead(ADDRESS_U11_A_CONTROL) | 0x04);
  // Store 00 in U11A Output
  RPU_DataWrite(ADDRESS_U11_A, 0x00);

  RPU_DataWrite(ADDRESS_U11_B_CONTROL, 0x30);
  // Set up U11B as output
  RPU_DataWrite(ADDRESS_U11_B, 0xFF);
  // Set bit 3 so future reads will read data
  RPU_DataWrite(ADDRESS_U11_B_CONTROL, RPU_DataRead(ADDRESS_U11_B_CONTROL) | 0x04);
  // Store 9F in U11B Output
  RPU_DataWrite(ADDRESS_U11_B, DEFAULT_SOLENOID_STATE);
  CurrentSolenoidByte = DEFAULT_SOLENOID_STATE;

}

// RPU_MPU_ARCHITECTURE < 10
unsigned long RPU_TestPIAs() {
  unsigned long piaErrors = 0;

  byte piaResult = RPU_DataRead(ADDRESS_U10_A_CONTROL);
  if (piaResult != 0x3C) piaErrors |= RPU_RET_U10_PIA_ERROR;
  piaResult = RPU_DataRead(ADDRESS_U10_B_CONTROL);
  if (piaResult != 0x37) piaErrors |= RPU_RET_U10_PIA_ERROR;

  piaResult = RPU_DataRead(ADDRESS_U11_A_CONTROL);
  if (piaResult != 0x35) piaErrors |= RPU_RET_U11_PIA_ERROR;
  piaResult = RPU_DataRead(ADDRESS_U11_B_CONTROL);
  if (piaResult != 0x34) piaErrors |= RPU_RET_U11_PIA_ERROR;

  return piaErrors;
}

#else

// RPU_MPU_ARCHITECTURE >= 10
void RPU_InitializePIAs() {
  RPU_DataWrite(PIA_DISPLAY_CONTROL_A, 0x31);
  RPU_DataWrite(PIA_DISPLAY_PORT_A, 0xFF);
  RPU_DataWrite(PIA_DISPLAY_CONTROL_A, 0x3D);
  RPU_DataWrite(PIA_DISPLAY_PORT_A, 0xC0);

  RPU_DataWrite(PIA_DISPLAY_CONTROL_B, 0x31);
  RPU_DataWrite(PIA_DISPLAY_PORT_B, 0xFF);
  RPU_DataWrite(PIA_DISPLAY_CONTROL_B, 0x3D);
  RPU_DataWrite(PIA_DISPLAY_PORT_B, 0x00);

  RPU_DataWrite(PIA_SWITCH_CONTROL_A, 0x38);
  RPU_DataWrite(PIA_SWITCH_PORT_A, 0x00);
  RPU_DataWrite(PIA_SWITCH_CONTROL_A, 0x3C);

  RPU_DataWrite(PIA_SWITCH_CONTROL_B, 0x38);
  RPU_DataWrite(PIA_SWITCH_PORT_B, 0xFF);
  RPU_DataWrite(PIA_SWITCH_CONTROL_B, 0x3C);
  RPU_DataWrite(PIA_SWITCH_PORT_B, 0x00);

  RPU_DataWrite(PIA_LAMPS_CONTROL_A, 0x38);
  RPU_DataWrite(PIA_LAMPS_PORT_A, 0xFF);
  RPU_DataWrite(PIA_LAMPS_CONTROL_A, 0x3C);
  RPU_DataWrite(PIA_LAMPS_PORT_A, 0xFF);

  RPU_DataWrite(PIA_LAMPS_CONTROL_B, 0x38);
  RPU_DataWrite(PIA_LAMPS_PORT_B, 0xFF);
  RPU_DataWrite(PIA_LAMPS_CONTROL_B, 0x3C);
  RPU_DataWrite(PIA_LAMPS_PORT_B, 0x00);

#if (RPU_MPU_ARCHITECTURE<15)
  RPU_DataWrite(PIA_SOLENOID_CONTROL_A, 0x38);
  RPU_DataWrite(PIA_SOLENOID_PORT_A, 0xFF);
  RPU_DataWrite(PIA_SOLENOID_CONTROL_A, 0x3C);
#endif
  RPU_DataWrite(PIA_SOLENOID_PORT_A, 0x00);

#if (RPU_MPU_ARCHITECTURE<15)
  RPU_DataWrite(PIA_SOLENOID_CONTROL_B, 0x30);
  RPU_DataWrite(PIA_SOLENOID_PORT_B, 0xFF);
  RPU_DataWrite(PIA_SOLENOID_CONTROL_B, 0x34);
  RPU_DataWrite(PIA_SOLENOID_PORT_B, 0x00);
#endif

#if (RPU_MPU_ARCHITECTURE==15)
  RPU_DataWrite(PIA_SOLENOID_11_CONTROL_B, 0x38);
  RPU_DataWrite(PIA_SOLENOID_11_PORT_B, 0xFF);
  RPU_DataWrite(PIA_SOLENOID_11_CONTROL_B, 0x3C);
  RPU_DataWrite(PIA_SOLENOID_11_PORT_B, 0x00);

  RPU_DataWrite(PIA_ALPHA_DISPLAY_CONTROL_A, 0x38);
  RPU_DataWrite(PIA_ALPHA_DISPLAY_PORT_A, 0xFF);
  RPU_DataWrite(PIA_ALPHA_DISPLAY_CONTROL_A, 0x3C);
  RPU_DataWrite(PIA_ALPHA_DISPLAY_PORT_A, 0x00);

  RPU_DataWrite(PIA_ALPHA_DISPLAY_CONTROL_B, 0x38);
  RPU_DataWrite(PIA_ALPHA_DISPLAY_PORT_B, 0xFF);
  RPU_DataWrite(PIA_ALPHA_DISPLAY_CONTROL_B, 0x3C);
  RPU_DataWrite(PIA_ALPHA_DISPLAY_PORT_B, 0x00);

  RPU_DataWrite(PIA_NUM_DISPLAY_CONTROL_A, 0x38);
  RPU_DataWrite(PIA_NUM_DISPLAY_PORT_A, 0xFF);
  RPU_DataWrite(PIA_NUM_DISPLAY_CONTROL_A, 0x3C);
  RPU_DataWrite(PIA_NUM_DISPLAY_PORT_A, 0x00);

  RPU_DataWrite(PIA_SOUND_11_CONTROL_A, 0x38);
  RPU_DataWrite(PIA_SOUND_11_PORT_A, 0xFF);
  RPU_DataWrite(PIA_SOUND_11_CONTROL_A, 0x3C);
  RPU_DataWrite(PIA_SOUND_11_PORT_A, 0x00);

  RPU_DataWrite(PIA_WIDGET_CONTROL_B, 0x38);
  RPU_DataWrite(PIA_WIDGET_PORT_B, 0xFF);
  RPU_DataWrite(PIA_WIDGET_CONTROL_B, 0x3C);
  RPU_DataWrite(PIA_WIDGET_PORT_B, 0x00);
#endif

#if (RPU_MPU_ARCHITECTURE==13)
  RPU_DataWrite(PIA_SOUND_COMMA_CONTROL_A, 0x38);
  RPU_DataWrite(PIA_SOUND_COMMA_PORT_A, 0xFF);
  RPU_DataWrite(PIA_SOUND_COMMA_CONTROL_A, 0x3C);
  RPU_DataWrite(PIA_SOUND_COMMA_PORT_A, 0x00);

  RPU_DataWrite(PIA_SOUND_COMMA_CONTROL_B, 0x38);
  RPU_DataWrite(PIA_SOUND_COMMA_PORT_B, 0xFF);
  RPU_DataWrite(PIA_SOUND_COMMA_CONTROL_B, 0x3C);
  RPU_DataWrite(PIA_SOUND_COMMA_PORT_B, 0x00);
#endif

}

// RPU_MPU_ARCHITECTURE >= 10
unsigned long RPU_TestPIAs() {
  unsigned long piaErrors = 0;

  byte piaResult = RPU_DataRead(PIA_DISPLAY_CONTROL_A);
  if (piaResult != 0x3D) {
    piaErrors |= RPU_RET_PIA_1_ERROR;
//    if (DEBUG_MESSAGES) Serial.write("* Error with Display PIA\n");
  } else {
//    if (DEBUG_MESSAGES) Serial.write("* No error with Display PIA\n");
  }
  piaResult = RPU_DataRead(PIA_DISPLAY_CONTROL_B);
  if (piaResult != 0x3D) piaErrors |= RPU_RET_PIA_1_ERROR;

  piaResult = RPU_DataRead(PIA_SWITCH_CONTROL_A);
  if (piaResult != 0x3C) piaErrors |= RPU_RET_PIA_2_ERROR;
  piaResult = RPU_DataRead(PIA_SWITCH_CONTROL_B);
  if (piaResult != 0x3C) piaErrors |= RPU_RET_PIA_2_ERROR;

  piaResult = RPU_DataRead(PIA_LAMPS_CONTROL_A);
  if (piaResult != 0x3C) piaErrors |= RPU_RET_PIA_3_ERROR;
  piaResult = RPU_DataRead(PIA_LAMPS_CONTROL_B);
  if (piaResult != 0x3C) piaErrors |= RPU_RET_PIA_3_ERROR;

  piaResult = RPU_DataRead(PIA_SOLENOID_CONTROL_A);
  if (piaResult != 0x3C) piaErrors |= RPU_RET_PIA_4_ERROR;
  piaResult = RPU_DataRead(PIA_SOLENOID_CONTROL_B);
#if (RPU_MPU_ARCHITECTURE<15)
  // RPU_InitializePIAs leaves CB2 (the flipper enable) low, flippers off: $34, not $3C
  if (piaResult != 0x34) piaErrors |= RPU_RET_PIA_4_ERROR;
#else
  if (piaResult != 0x3C) piaErrors |= RPU_RET_PIA_4_ERROR;
#endif  

#if (RPU_MPU_ARCHITECTURE==13)
  piaResult = RPU_DataRead(PIA_SOUND_COMMA_CONTROL_A);
  if (piaResult != 0x3C) piaErrors |= RPU_RET_PIA_5_ERROR;
  piaResult = RPU_DataRead(PIA_SOUND_COMMA_CONTROL_B);
  if (piaResult != 0x3C) piaErrors |= RPU_RET_PIA_5_ERROR;
#endif

  return piaErrors;
}

// RPU_MPU_ARCHITECTURE >= 10
void RPU_SetBoardLEDs(boolean LED1, boolean LED2, byte BCDValue) {
  BoardLEDs = 0;
  if (BCDValue == 0xFF) {
    if (LED1) BoardLEDs |= 0x20;
    if (LED2) BoardLEDs |= 0x10;
  } else {
    BoardLEDs = BCDValue * 16;
  }
}

#endif


/******************************************************
 * 
 * 
 *    Switch Handling Functions
 *    
 *    
*******************************************************/

int SpaceLeftOnSwitchStack() {
  if (SwitchStackFirst >= SWITCH_STACK_SIZE || SwitchStackLast >= SWITCH_STACK_SIZE) return 0;
  if (SwitchStackLast >= SwitchStackFirst) return ((SWITCH_STACK_SIZE - 1) - (SwitchStackLast - SwitchStackFirst));
  return (SwitchStackFirst - SwitchStackLast) - 1;
}

void PushToSwitchStack(byte switchNumber) {
  if (switchNumber == SWITCH_STACK_EMPTY) return;

  // If the switch stack last index is out of range, then it's an error - return
  if (SpaceLeftOnSwitchStack() == 0) return;

  // Self test is a special case - there's no good way to debounce it
  // so if it's already first on the stack, ignore it
  if (switchNumber == SW_SELF_TEST_SWITCH) {
    //if (SwitchStackLast != SwitchStackFirst && SwitchStack[SwitchStackFirst] == SW_SELF_TEST_SWITCH) return;
    int lastAddedIndex = (SwitchStackLast == 0) ? SWITCH_STACK_SIZE - 1 : SwitchStackLast - 1;
    if ((SwitchStackLast != SwitchStackFirst) && SwitchStack[lastAddedIndex] == SW_SELF_TEST_SWITCH) return;
  }

  SwitchStack[SwitchStackLast] = switchNumber;

  SwitchStackLast += 1;
  if (SwitchStackLast == SWITCH_STACK_SIZE) {
    // If the end index is off the end, then wrap
    SwitchStackLast = 0;
  }
}

void RPU_PushToSwitchStack(byte switchNumber) {
  PushToSwitchStack(switchNumber);
}

byte RPU_PullFirstFromSwitchStack() {
  // If first and last are equal, there's nothing on the stack
  if (SwitchStackFirst == SwitchStackLast) return SWITCH_STACK_EMPTY;

  byte retVal = SwitchStack[SwitchStackFirst];

  SwitchStackFirst += 1;
  if (SwitchStackFirst >= SWITCH_STACK_SIZE) SwitchStackFirst = 0;

  return retVal;
}

boolean RPU_ReadSingleSwitchState(byte switchNum) {
#if (RPU_OS_HARDWARE_REV==200)
  return LISYSwitchStates[switchNum] ? true : false;
#endif

  if (switchNum >= MAX_NUM_SWITCHES) return false;

  int switchByte = switchNum / 8;
  int switchBit = switchNum % 8;
  if ( ((SwitchesNow[switchByte]) >> switchBit) & 0x01 ) return true;
  else return false;
}

boolean RPU_SetSwitchInversion(byte switchNum) {
  if (switchNum >= MAX_NUM_SWITCHES) return false;
  byte oldSwitchInverter = SwitchInverter[switchNum / 8];
  SwitchInverter[switchNum / 8] = oldSwitchInverter | (0x01 << (switchNum % 8));
  return true;
}

byte RPU_GetDipSwitches(byte index) {
#ifdef RPU_OS_USE_DIP_SWITCHES
  if (index > 3) return 0x00;
  return DipSwitches[index];
#else
  return 0x00 & index;
#endif
}

void RPU_SetupGameSwitches(int s_numSwitches, int s_numPrioritySwitches, PlayfieldAndCabinetSwitch *s_gameSwitchArray) {
  NumGameSwitches = s_numSwitches;
  NumGamePrioritySwitches = s_numPrioritySwitches;
  GameSwitches = s_gameSwitchArray;
}


#if (RPU_MPU_ARCHITECTURE<10)
// RPU_MPU_ARCHITECTURE < 10
void RPU_ClearUpDownSwitchState() {
  return;
}

// RPU_MPU_ARCHITECTURE < 10
boolean RPU_GetUpDownSwitchState() {
  return true;
}
#else
// RPU_MPU_ARCHITECTURE >= 10
void RPU_ClearUpDownSwitchState() {
  UpDownSwitch = false;
}

// RPU_MPU_ARCHITECTURE >= 10
boolean RPU_GetUpDownSwitchState() {
#if (RPU_OS_HARDWARE_REV==200)
  return LISYSwitchStates[65] ? false : true;
#endif  
  return UpDownSwitch;
}
#endif



/******************************************************
 * 
 * 
 *    Solenoid Handling Functions
 *    
 *    
*******************************************************/

int SpaceLeftOnSolenoidStack() {
  if (SolenoidStackFirst >= SOLENOID_STACK_SIZE || SolenoidStackLast >= SOLENOID_STACK_SIZE) return 0;
  if (SolenoidStackLast >= SolenoidStackFirst) return ((SOLENOID_STACK_SIZE - 1) - (SolenoidStackLast - SolenoidStackFirst));
  return (SolenoidStackFirst - SolenoidStackLast) - 1;
}


void RPU_PushToSolenoidStack(byte solenoidNumber, byte numPushes, boolean disableOverride) {
  if (solenoidNumber >= RPU_NUM_SOLENOIDS) return;

  // if the solenoid stack is disabled and this isn't an override push, then return
  if (!disableOverride && !SolenoidStackEnabled) return;

  // If the solenoid stack last index is out of range, then it's an error - return
  if (SpaceLeftOnSolenoidStack() == 0) return;

#if (RPU_OS_HARDWARE_REV==200)
  // For SA LISY, we only need to push once to the stack
  // because the MPU will handle the actual pulse width.
  numPushes = 1; 
#endif

  for (int count = 0; count < numPushes; count++) {
    SolenoidStack[SolenoidStackLast] = solenoidNumber;

    SolenoidStackLast += 1;
    if (SolenoidStackLast == SOLENOID_STACK_SIZE) {
      // If the end index is off the end, then wrap
      SolenoidStackLast = 0;
    }
    // If the stack is now full, return
    if (SpaceLeftOnSolenoidStack() == 0) return;
  }
}

void PushToFrontOfSolenoidStack(byte solenoidNumber, byte numPushes) {
  // If the stack is full, return
  if (SpaceLeftOnSolenoidStack() == 0  || !SolenoidStackEnabled) return;

  for (int count = 0; count < numPushes; count++) {
    if (SolenoidStackFirst == 0) SolenoidStackFirst = SOLENOID_STACK_SIZE - 1;
    else SolenoidStackFirst -= 1;
    SolenoidStack[SolenoidStackFirst] = solenoidNumber;
    if (SpaceLeftOnSolenoidStack() == 0) return;
  }

}

byte PullFirstFromSolenoidStack() {
  // If first and last are equal, there's nothing on the stack
  if (SolenoidStackFirst == SolenoidStackLast) return SOLENOID_STACK_EMPTY;

  byte retVal = SolenoidStack[SolenoidStackFirst];

  SolenoidStackFirst += 1;
  if (SolenoidStackFirst >= SOLENOID_STACK_SIZE) SolenoidStackFirst = 0;

  return retVal;
}

boolean RPU_PushToTimedSolenoidStack(byte solenoidNumber, byte numPushes, unsigned long whenToFire, boolean disableOverride) {
  for (int count = 0; count < TIMED_SOLENOID_STACK_SIZE; count++) {
    if (!TimedSolenoidStack[count].inUse) {
      TimedSolenoidStack[count].inUse = true;
      TimedSolenoidStack[count].pushTime = whenToFire;
      TimedSolenoidStack[count].disableOverride = disableOverride;
      TimedSolenoidStack[count].solenoidNumber = solenoidNumber;
      TimedSolenoidStack[count].numPushes = numPushes;
      return true;
    }
  }
  return false;
}

void RPU_UpdateTimedSolenoidStack(unsigned long curTime) {
#if (RPU_OS_HARDWARE_REV>=400)
  RPU400_SaveEEPROM(curTime);
#endif
  for (int count = 0; count < TIMED_SOLENOID_STACK_SIZE; count++) {
    if (TimedSolenoidStack[count].inUse && TimedSolenoidStack[count].pushTime < curTime) {
      RPU_PushToSolenoidStack(TimedSolenoidStack[count].solenoidNumber, TimedSolenoidStack[count].numPushes, TimedSolenoidStack[count].disableOverride);
      TimedSolenoidStack[count].inUse = false;
    }
  }
}

#if (RPU_MPU_ARCHITECTURE<10)

// RPU_MPU_ARCHITECTURE < 10
void RPU_SetCoinLockout(boolean lockoutOff, byte solbit) {
  noInterrupts();
  if (!lockoutOff) {
    CurrentSolenoidByte = CurrentSolenoidByte & ~solbit;
  } else {
    CurrentSolenoidByte = CurrentSolenoidByte | solbit;
  }
  RPU_WRITE_SOLENOID_BYTE();
  interrupts();
}

// RPU_MPU_ARCHITECTURE < 10
void RPU_SetDisableFlippers(boolean disableFlippers, byte solbit) {
  noInterrupts();
  if (disableFlippers) {
    CurrentSolenoidByte = CurrentSolenoidByte | solbit;
  } else {
    CurrentSolenoidByte = CurrentSolenoidByte & ~solbit;
  }

  RPU_WRITE_SOLENOID_BYTE();
  interrupts();
}

// RPU_MPU_ARCHITECTURE < 10
boolean RPU_GetDisableFlippers(byte solbit) {
  return  (CurrentSolenoidByte & solbit) ? true : false;
}

// RPU_MPU_ARCHITECTURE < 10
void RPU_SetContinuousSolenoidBit(boolean bitOn, byte solbit) {
  noInterrupts();
  if (bitOn) {
    CurrentSolenoidByte = CurrentSolenoidByte | solbit;
  } else {
    CurrentSolenoidByte = CurrentSolenoidByte & ~solbit;
  }
  RPU_WRITE_SOLENOID_BYTE();
  interrupts();
}

// RPU_MPU_ARCHITECTURE < 10
boolean RPU_FireContinuousSolenoid(byte solBit, byte numCyclesToFire) {
  if (NumCyclesBeforeRevertingSolenoidByte) return false;

  NumCyclesBeforeRevertingSolenoidByte = numCyclesToFire;

  RevertSolenoidBit = solBit;
  RPU_SetContinuousSolenoidBit(false, solBit);
  return true;
}

// RPU_MPU_ARCHITECTURE < 10
byte RPU_ReadContinuousSolenoids() {
#if (RPU_MPU_ARCHITECTURE==5)
  return CurrentSolenoidByte;
#else
  return RPU_DataRead(ADDRESS_U11_B);
#endif
}

// RPU_MPU_ARCHITECTURE < 10
void RPU_DisableSolenoidStack() {
  SolenoidStackEnabled = false;
}

// RPU_MPU_ARCHITECTURE < 10
void RPU_EnableSolenoidStack() {
  SolenoidStackEnabled = true;
}

void RPU_SetSolenoidDefaultPulse(byte solenoidNumber, byte pulseTimeMS) {
  (void)solenoidNumber;
  (void)pulseTimeMS;
}


// RPU_MPU_ARCHITECTURE < 10
boolean RPU_IsSolenoidStackEnabled() {
  return SolenoidStackEnabled;
}

#elif (RPU_MPU_ARCHITECTURE>=10)

// RPU_MPU_ARCHITECTURE >= 10
void RPU_SetDisableFlippers(boolean disableFlippers, byte solbit) {
  (void)solbit;
  GameOverLine = disableFlippers;
#if (RPU_OS_HARDWARE_REV==200)
  RPU_LISYSendGameOverState(disableFlippers);
#else
  if (disableFlippers) RPU_DataWrite(PIA_SOLENOID_CONTROL_B, 0x34);
  else RPU_DataWrite(PIA_SOLENOID_CONTROL_B, 0x3C);
#endif  
}

// RPU_MPU_ARCHITECTURE >= 10
boolean RPU_GetDisableFlippers(byte solbit) {
  (void)solbit;
  return GameOverLine;
}

// RPU_MPU_ARCHITECTURE >= 10
void RPU_SetContinuousSolenoid(boolean solOn, byte solNum) {
  unsigned short oldCont = ContinuousSolenoidBits;
  if (solOn) ContinuousSolenoidBits |= (1 << solNum);
  else ContinuousSolenoidBits &= ~(1 << solNum);

#if (RPU_OS_HARDWARE_REV==200)
  RPU_LISYSetSolenoid(solOn, solNum);
#else

  if (oldCont != ContinuousSolenoidBits) {
    byte origPortA = RPU_DataRead(PIA_SOLENOID_PORT_A);
    byte origPortB = RPU_DataRead(PIA_SOLENOID_PORT_B);
    if (origPortA != (ContinuousSolenoidBits & 0xFF)) RPU_DataWrite(PIA_SOLENOID_PORT_A, (ContinuousSolenoidBits & 0xFF));
    if (origPortB != (ContinuousSolenoidBits / 256)) RPU_DataWrite(PIA_SOLENOID_PORT_B, (ContinuousSolenoidBits / 256));
  }
#endif  
}

// RPU_MPU_ARCHITECTURE >= 10
byte RPU_ReadContinuousSolenoids() {
  return ContinuousSolenoidBits;
}

// RPU_MPU_ARCHITECTURE >= 10
void RPU_SetCoinLockout(boolean lockoutOn, byte solNum) {
  RPU_SetContinuousSolenoid(!lockoutOn, solNum);
}

// RPU_MPU_ARCHITECTURE >= 10
void RPU_DisableSolenoidStack() {
  SolenoidStackEnabled = false;
  RPU_DataWrite(PIA_SOLENOID_CONTROL_B, 0x34);
}

// RPU_MPU_ARCHITECTURE >= 10
void RPU_EnableSolenoidStack() {
  SolenoidStackEnabled = true;
  RPU_DataWrite(PIA_SOLENOID_CONTROL_B, 0x3C);
}

// RPU_MPU_ARCHITECTURE >= 10
boolean RPU_IsSolenoidStackEnabled() {
  return SolenoidStackEnabled;
}

#if (RPU_OS_HARDWARE_REV!=200)
void RPU_SetSolenoidDefaultPulse(byte solenoidNumber, byte pulseTimeMS) {
  (void)solenoidNumber;
  (void)pulseTimeMS;
}
#endif


#endif





/******************************************************
 * 
 * 
 *    Display Handling Functions
 *    
 *    
*******************************************************/
#if (RPU_MPU_ARCHITECTURE<15)



// RPU_MPU_ARCHITECTURE < 15
byte RPU_SetDisplay(int displayNumber, unsigned long value, boolean blankByMagnitude, byte minDigits, boolean showCommasByMagnitude) {
  if (displayNumber < 0 || displayNumber > 4) return 0;
#if (RPU_MPU_ARCHITECTURE==5)
  if (displayNumber < 4) DisplayIsText6803[displayNumber] = false;
#endif

#if (RPU_OS_HARDWARE_REV==200)
#if (RPU_MPU_ARCHITECTURE>=13)
  byte oldDisplayCommas = DisplayCommas;
#endif  
  boolean digitsChanged = false;
  byte oldBlank = DisplayDigitEnable[displayNumber];
#endif

  byte blank = 0x00;
#if (RPU_MPU_ARCHITECTURE>=13)
  byte commaBit = 0x01 << (2 * displayNumber);
  if (!showCommasByMagnitude) {
    DisplayCommas &= ~(commaBit | (commaBit * 2));
  }
#endif

  for (int count = 0; count < RPU_OS_NUM_DIGITS; count++) {
    blank = blank * 2;
    if (value != 0 || count < minDigits) blank |= 1;

#if (RPU_MPU_ARCHITECTURE>=13)
    if (showCommasByMagnitude) {
      if (value) {
        if (count == 3) DisplayCommas |= commaBit;
        if (count == 6) DisplayCommas |= (commaBit * 2);
      } else {
        if (count == 3) DisplayCommas &= ~(commaBit);
        if (count == 6) DisplayCommas &= ~(commaBit * 2);
      }
    }
#else
    (void)showCommasByMagnitude;
#endif
#if (RPU_OS_HARDWARE_REV==200)
    byte lastDigit = DisplayDigits[displayNumber][(RPU_OS_NUM_DIGITS - 1) - count];
#endif
    DisplayDigits[displayNumber][(RPU_OS_NUM_DIGITS - 1) - count] = value % 10;
#if (RPU_OS_HARDWARE_REV==200)
    if (lastDigit!=DisplayDigits[displayNumber][(RPU_OS_NUM_DIGITS - 1) - count]) digitsChanged = true;
#endif
    value /= 10;
  }

  if (blankByMagnitude) DisplayDigitEnable[displayNumber] = blank;

#if (RPU_OS_HARDWARE_REV==200)
#if (RPU_MPU_ARCHITECTURE>=13)
  if (oldDisplayCommas!=DisplayCommas || digitsChanged || oldBlank!=DisplayDigitEnable[displayNumber]) RPU_LISYSendScore(displayNumber, RPU_OS_NUM_DIGITS);
#else
  if (digitsChanged || oldBlank!=DisplayDigitEnable[displayNumber]) RPU_LISYSendScore(displayNumber, RPU_OS_NUM_DIGITS);
#endif
#endif
  return blank;
}
#endif


#if (RPU_MPU_ARCHITECTURE<10)
// RPU_MPU_ARCHITECTURE < 10
void RPU_SetDisplayCredits(int value, boolean displayOn, boolean showBothDigits) {
#ifdef RPU_OS_USE_6_DIGIT_CREDIT_DISPLAY_WITH_7_DIGIT_DISPLAYS
  DisplayDigits[4][2] = (value % 100) / 10;
  DisplayDigits[4][3] = (value % 10);
#else
  DisplayDigits[4][1] = (value % 100) / 10;
  DisplayDigits[4][2] = (value % 10);
#endif
  byte enableMask = DisplayDigitEnable[4] & RPU_OS_MASK_SHIFT_1;

  if (displayOn) {
    if (value > 9 || showBothDigits) enableMask |= RPU_OS_MASK_SHIFT_2;
    else enableMask |= 0x04;
  }

  DisplayDigitEnable[4] = enableMask;
}

// RPU_MPU_ARCHITECTURE < 10
void RPU_SetDisplayBallInPlay(int value, boolean displayOn, boolean showBothDigits) {
#ifdef RPU_OS_USE_6_DIGIT_CREDIT_DISPLAY_WITH_7_DIGIT_DISPLAYS
  DisplayDigits[4][5] = (value % 100) / 10;
  DisplayDigits[4][6] = (value % 10);
#else
  DisplayDigits[4][4] = (value % 100) / 10;
  DisplayDigits[4][5] = (value % 10);
#endif
  byte enableMask = DisplayDigitEnable[4] & RPU_OS_MASK_SHIFT_2;

  if (displayOn) {
    if (value > 9 || showBothDigits) enableMask |= RPU_OS_MASK_SHIFT_1;
    else enableMask |= 0x20;
  }

  DisplayDigitEnable[4] = enableMask;
}

#elif (RPU_MPU_ARCHITECTURE<15)

// RPU_MPU_ARCHITECTURE < 15
void RPU_SetDisplayCredits(int value, boolean displayOn, boolean showBothDigits) {
#if (RPU_OS_HARDWARE_REV==200)
  byte previousDigits[2];
  previousDigits[0] = DisplayCreditDigits[0];
  previousDigits[1] = DisplayCreditDigits[1];
  byte previousBlank = DisplayCreditDigitEnable;
#endif   
  byte blank = 0x02;
  value = value % 100;
  if (value >= 10) {
    DisplayCreditDigits[0] = value / 10;
    blank |= 1;
  } else {
    DisplayCreditDigits[0] = 0;
    if (showBothDigits) blank |= 1;
  }
  DisplayCreditDigits[1] = value % 10;
  if (displayOn) DisplayCreditDigitEnable = blank;
  else DisplayCreditDigitEnable = 0;
#if (RPU_OS_HARDWARE_REV==200)
  if (  DisplayCreditDigits[0]!=previousDigits[0] || 
        DisplayCreditDigits[1]!=previousDigits[1] || 
        previousBlank!=DisplayCreditDigitEnable ) {

    RPU_LISYSendScore(4, 2);
  }
#endif   
}

// RPU_MPU_ARCHITECTURE < 15
void RPU_SetDisplayBallInPlay(int value, boolean displayOn, boolean showBothDigits) {
#if (RPU_OS_HARDWARE_REV==200)
  byte previousDigits[2];
  previousDigits[0] = DisplayBIPDigits[0];
  previousDigits[1] = DisplayBIPDigits[1];
  byte previousBlank = DisplayBIPDigitEnable;
#endif   
  byte blank = 0x02;
  value = value % 100;
  if (value >= 10) {
    DisplayBIPDigits[0] = value / 10;
    blank |= 1;
  } else {
    DisplayBIPDigits[0] = 0;
    if (showBothDigits) blank |= 1;
  }
  DisplayBIPDigits[1] = value % 10;
  if (displayOn) DisplayBIPDigitEnable = blank;
  else DisplayBIPDigitEnable = 0;
#if (RPU_OS_HARDWARE_REV==200)
  if (  DisplayBIPDigits[0]!=previousDigits[0] || 
        DisplayBIPDigits[1]!=previousDigits[1] || 
        previousBlank!=DisplayBIPDigitEnable ) {

    RPU_LISYSendScore(5, 2);
  }
#endif  
}

#endif

void RPU_CycleAllDisplays(unsigned long curTime, byte digitNum, byte digitValue) {
  int displayDigit;
  if (digitValue != 0xFF) {
    displayDigit = digitValue % 10;
  } else {
    displayDigit = (curTime / 250) % 10;
  }
  unsigned long value;
#if (RPU_OS_NUM_DIGITS==7)
  value = displayDigit * 1111111;
#else
  value = displayDigit * 111111;
#endif

  byte displayNumToShow = 0;
  byte displayBlank = RPU_OS_ALL_DIGITS_MASK;

  if (digitNum != 0) {
#if (RPU_OS_NUM_DIGITS==7)
    displayNumToShow = (digitNum - 1) / 7;
    displayBlank = (0x01) << ((digitNum - 1) % 7);

#ifdef RPU_OS_USE_6_DIGIT_CREDIT_DISPLAY_WITH_7_DIGIT_DISPLAYS
    if (displayNumToShow == 4) {
      displayBlank = (0x01) << ((digitNum - 1) % 6);
    }
#endif

#else
    displayNumToShow = (digitNum - 1) / 6;
    displayBlank = (0x01) << ((digitNum - 1) % 6);
#endif
  }

#if (RPU_NUMBER_OF_PLAYER_DISPLAYS==4)
  for (int count = 0; count < 5; count++) {
    if (digitNum) {
      RPU_SetDisplay(count, value);
      if (count == displayNumToShow) RPU_SetDisplayBlank(count, displayBlank);
      else RPU_SetDisplayBlank(count, 0);
    } else {
      RPU_SetDisplay(count, value, false);
    }
  }
#else
  // show the two player displays
  for (int count = 0; count < 2; count++) {
    if (digitNum) {
      RPU_SetDisplay(count, value);
      if (count == displayNumToShow) RPU_SetDisplayBlank(count, displayBlank);
      else RPU_SetDisplayBlank(count, 0);
    } else {
      RPU_SetDisplay(count, value, false);
    }
  }
  // show credit/bip display
  if (digitNum) {
    RPU_SetDisplay(4, value);
    if (displayNumToShow == 2) RPU_SetDisplayBlank(4, displayBlank);
    else RPU_SetDisplayBlank(4, 0);
  } else {
    RPU_SetDisplay(4, value, false);
  }
#endif

}

void RPU_SetDisplayMatch(int value, boolean displayOn, boolean showBothDigits) {
  RPU_SetDisplayBallInPlay(value, displayOn, showBothDigits);
}

// This is confusing -
// Digit mask is like this
//   bit=   b7 b6 b5 b4 b3 b2 b1 b0
//   digit=  x  x  6  5  4  3  2  1
//   (with digit 6 being the least-significant, 1's digit
//
// so, looking at it from left to right on the display
//   digit=  1  2  3  4  5  6
//   bit=   b0 b1 b2 b3 b4 b5
void RPU_SetDisplayBlank(int displayNumber, byte bitMask) {
  if (displayNumber < 0 || displayNumber > 4) return;

#if (RPU_OS_HARDWARE_REV==200)
  boolean sendScore = false;
#endif

#if (RPU_MPU_ARCHITECTURE>=13)
  if (bitMask == 0x00) {
    byte commaBit = 0x01 << (2 * displayNumber);
    byte oldCommas = DisplayCommas;
    DisplayCommas &= ~(commaBit | (commaBit * 2));
#if (RPU_OS_HARDWARE_REV==200)
    if (DisplayCommas!=oldCommas) sendScore = true;
#else
    (void)oldCommas;
#endif

  }
#endif
#if (RPU_OS_HARDWARE_REV==200)
  if (DisplayDigitEnable[displayNumber]!=bitMask) sendScore = true;
#endif

  DisplayDigitEnable[displayNumber] = bitMask;

#if (RPU_OS_HARDWARE_REV==200)
  if (sendScore) RPU_LISYSendScore(displayNumber, RPU_OS_NUM_DIGITS);
#endif

}

byte RPU_GetDisplayBlank(int displayNumber) {
  if (displayNumber < 0 || displayNumber > 4) return 0;
  return DisplayDigitEnable[displayNumber];
}

#if defined(RPU_OS_ADJUSTABLE_DISPLAY_INTERRUPT)
void RPU_SetDisplayRefreshConstant(int intervalConstant) {
  cli();
  //set timer1 interrupt at 1Hz
  TCCR1A = 0;// set entire TCCR1A register to 0
  TCCR1B = 0;// same for TCCR1B
  TCNT1  = 0;//initialize counter value to 0
  // set compare match register for selected increment
  OCR1A = intervalConstant;
  // turn on CTC mode
  TCCR1B |= (1 << WGM12);
  // Set CS10 and CS12 bits for 1024 prescaler
  TCCR1B |= (1 << CS12) | (1 << CS10);
  // enable timer compare interrupt
  TIMSK1 |= (1 << OCIE1A);
  sei();
}
#endif

void RPU_SetDisplayFlash(int displayNumber, unsigned long value, unsigned long curTime, int period, byte minDigits) {
  // A period of zero toggles display every other time
  if (period) {
    if ((curTime / period) % 2) {
      RPU_SetDisplay(displayNumber, value, true, minDigits);
    } else {
      RPU_SetDisplayBlank(displayNumber, 0);
    }
  }

}

void RPU_SetDisplayFlashCredits(unsigned long curTime, int period) {
  if (period) {
    if ((curTime / period) % 2) {
      DisplayDigitEnable[4] |= 0x06;
    } else {
      DisplayDigitEnable[4] &= 0x39;
    }
  }
}

#if (RPU_MPU_ARCHITECTURE==15)
// RPU_MPU_ARCHITECTURE = 15
byte RPU_SetDisplayText(int displayNumber, char *text, boolean blankByLength) {
  if (displayNumber > 1 || displayNumber < 0) return 0;
  byte stringLength = 0xff;
  boolean writeSpace = false;
  byte blank = 0;
  byte placeMask = 0x01;

  for (stringLength = 0; stringLength < RPU_OS_NUM_DIGITS; stringLength++) {
    if (text[stringLength] == 0) writeSpace = true;
    if (!writeSpace) DisplayText[displayNumber][stringLength] = (byte)text[stringLength] - 0x20;
    else DisplayText[displayNumber][stringLength] = 0;

    if (DisplayText[displayNumber][stringLength]) blank |= placeMask;
    placeMask *= 2;
  }

  if (blankByLength) DisplayDigitEnable[displayNumber] = blank;

  return stringLength;
}

// Architectures with alpha store numbers as 7-seg
// RPU_MPU_ARCHITECTURE = 15
byte RPU_SetDisplay(int displayNumber, unsigned long value, boolean blankByMagnitude, byte minDigits, boolean showCommasByMagnitude) {
  if (displayNumber < 0 || displayNumber > 3) return 0;

  byte blank = 0x00;

  for (int count = 0; count < RPU_OS_NUM_DIGITS; count++) {
    blank = blank * 2;
    if (value != 0 || count < minDigits) {
      blank |= 1;
      if (displayNumber / 2) DisplayDigits[displayNumber][(RPU_OS_NUM_DIGITS - 1) - count] = SevenSegmentNumbers[value % 10];
      else DisplayText[displayNumber][(RPU_OS_NUM_DIGITS - 1) - count] = (value % 10) + 16;
    } else {
      if (displayNumber / 2) DisplayDigits[displayNumber][(RPU_OS_NUM_DIGITS - 1) - count] = 0;
      else DisplayText[displayNumber][(RPU_OS_NUM_DIGITS - 1) - count] = 0;
    }
    value /= 10;
  }

  if (blankByMagnitude) DisplayDigitEnable[displayNumber] = blank;

  return blank;
}

// RPU_MPU_ARCHITECTURE = 15
void RPU_SetDisplayCredits(int value, boolean displayOn, boolean showBothDigits) {
  byte blank = 0x02;
  value = value % 100;
  if (value >= 10) {
    DisplayCreditDigits[0] = SevenSegmentNumbers[value / 10];
    blank |= 1;
  } else {
    DisplayCreditDigits[0] = SevenSegmentNumbers[0];
    if (showBothDigits) blank |= 1;
  }
  DisplayCreditDigits[1] = SevenSegmentNumbers[value % 10];
  if (displayOn) DisplayCreditDigitEnable = blank;
  else DisplayCreditDigitEnable = 0;
}

// RPU_MPU_ARCHITECTURE = 15
void RPU_SetDisplayBallInPlay(int value, boolean displayOn, boolean showBothDigits) {
  byte blank = 0x02;
  value = value % 100;
  if (value >= 10) {
    DisplayBIPDigits[0] = SevenSegmentNumbers[value / 10];
    blank |= 1;
  } else {
    DisplayBIPDigits[0] = SevenSegmentNumbers[0];
    if (showBothDigits) blank |= 1;
  }
  DisplayBIPDigits[1] = SevenSegmentNumbers[value % 10];
  if (displayOn) DisplayBIPDigitEnable = blank;
  else DisplayBIPDigitEnable = 0;
}

#endif


/******************************************************
 * 
 * 
 *    Lamp Handling Functions
 *    
 *    
*******************************************************/

void RPU_SetDimDivisor(byte level, byte divisor) {
  if (level == 1) DimDivisor1 = divisor;
  if (level == 2) DimDivisor2 = divisor;
}

// left shift is iterative on Arduinos, so a bit array is suprisingly faster
byte BitShiftValues[8] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80};

void RPU_SetLampState(int lampNum, byte s_lampState, byte s_lampDim, int s_lampFlashPeriod) {
  if (lampNum >= RPU_MAX_LAMPS || lampNum < 0) return;
  byte lampRow = lampNum % 8;
  byte lampCol = lampNum / 8;
  byte lampBit = BitShiftValues[lampRow];


  if (s_lampState) {
    int adjustedLampFlash = s_lampFlashPeriod / 50;

    if (s_lampFlashPeriod != 0 && adjustedLampFlash == 0) adjustedLampFlash = 1;
    if (adjustedLampFlash > 250) adjustedLampFlash = 250;

    // Only turn on the lamp if there's no flash, because if there's a flash
    // then the lamp will be turned on by the ApplyFlashToLamps function
    if (s_lampFlashPeriod == 0) LampStates[lampCol] &= ~(lampBit);
    LampFlashPeriod[lampNum] = adjustedLampFlash;
  } else {
    LampStates[lampCol] |= lampBit;
    LampFlashPeriod[lampNum] = 0;
  }

  if (s_lampDim & 0x01) {
    LampDim1[lampCol] |= lampBit;
  } else {
    LampDim1[lampCol] &= ~lampBit;
  }

  if (s_lampDim & 0x02) {
    LampDim2[lampCol] |= lampBit;
  } else {
    LampDim2[lampCol] &= ~lampBit;
  }

}

byte RPU_ReadLampState(int lampNum) {
  if (lampNum >= RPU_MAX_LAMPS || lampNum < 0) return 0x00;
  byte lampStateByte = LampStates[lampNum / 8];
  return (lampStateByte & (0x01 << (lampNum % 8))) ? 0 : 1;
}

byte RPU_ReadLampDim(int lampNum) {
  if (lampNum >= RPU_MAX_LAMPS || lampNum < 0) return 0x00;
  byte lampDim = 0;
  byte lampDimByte = LampDim1[lampNum / 8];
  if (lampDimByte & (0x01 << (lampNum % 8))) lampDim |= 1;

  lampDimByte = LampDim2[lampNum / 8];
  if (lampDimByte & (0x01 << (lampNum % 8))) lampDim |= 2;

  return lampDim;
}

int RPU_ReadLampFlash(int lampNum) {
  if (lampNum >= RPU_MAX_LAMPS || lampNum < 0) return 0;

  return LampFlashPeriod[lampNum] * 50;
}

void RPU_ApplyFlashToLamps(unsigned long curTime) {
  int curLampByte = 0;
  byte curLampBit = 0;
  int curLampNum = 0;

  for (curLampByte = 0; curLampByte < RPU_NUM_LAMP_BANKS; curLampByte++) {
    curLampBit = 0x01;
    for (byte curBit = 0; curBit < 8; curBit++) {
      if ( LampFlashPeriod[curLampNum] != 0 ) {
        unsigned long adjustedLampFlash = (unsigned long)LampFlashPeriod[curLampNum] * (unsigned long)50;
        if ((curTime / adjustedLampFlash) % 2) {
          LampStates[curLampByte] &= ~(curLampBit);
        } else {
          LampStates[curLampByte] |= (curLampBit);
        }
      }

      curLampBit *= 2;
      curLampNum += 1;
    }
  }
}

void RPU_FlashAllLamps(unsigned long curTime) {
  for (int count = 0; count < RPU_MAX_LAMPS; count++) {
    RPU_SetLampState(count, 1, 0, 500);
  }

  RPU_ApplyFlashToLamps(curTime);
}

void RPU_TurnOffAllLamps() {
  for (int count = 0; count < RPU_MAX_LAMPS; count++) {
    RPU_SetLampState(count, 0, 0, 0);
  }
}


#if defined(RPU_OS_USE_LAMP_OVERLAYS)
void RPU_ClearLampsOnOverlay() {
  UseLampsOnOverlay = false;
  for (byte count=0; count<RPU_NUM_LAMP_BANKS; count++) {
    LampsOnOverlay[count] = 0xFF;
  }
}
void RPU_ClearLampsOffOverlay() {
  UseLampsOffOverlay = false;
  for (byte count=0; count<RPU_NUM_LAMP_BANKS; count++) {
    LampsOffOverlay[count] = 0x00;
  }
}

void RPU_AddLampToOverlay(boolean lampsOnOverlay, int lampNum) {
  if (lampNum >= RPU_MAX_LAMPS || lampNum < 0) return;
  byte lampRow = lampNum % 8;
  byte lampCol = lampNum / 8;
  byte lampBit = BitShiftValues[lampRow];

  if (lampsOnOverlay) {
    LampsOnOverlay[lampCol] &= ~lampBit;
  } else {
    LampsOffOverlay[lampCol] |= lampBit;
  }
}

void RPU_RemoveLampFromOverlay(boolean lampsOnOverlay, int lampNum) {
  if (lampNum >= RPU_MAX_LAMPS || lampNum < 0) return;
  byte lampRow = lampNum % 8;
  byte lampCol = lampNum / 8;
  byte lampBit = BitShiftValues[lampRow];

  if (lampsOnOverlay) {
    LampsOnOverlay[lampCol] |= lampBit;
  } else {
    LampsOffOverlay[lampCol] &= ~lampBit;
  }
}

void RPU_AddLampByteToOverlay(boolean lampsOnOverlay, byte lampByte, byte lampValues) {
  if (lampByte>=RPU_NUM_LAMP_BANKS) return;

  if (lampsOnOverlay) {
    LampsOnOverlay[lampByte] &= ~lampValues;
  } else {
    LampsOffOverlay[lampByte] |= lampValues;
  }
}

void RPU_RemoveLampByteFromOverlay(boolean lampsOnOverlay, byte lampByte, byte lampValues) {
  if (lampByte>=RPU_NUM_LAMP_BANKS) return;

  if (lampsOnOverlay) {
    LampsOnOverlay[lampByte] |= lampValues;
  } else {
    LampsOffOverlay[lampByte] &= ~lampValues;
  }
}

void RPU_ApplyLampsOnOverlay() {
  UseLampsOnOverlay = true;
}
void RPU_ApplyLampsOffOverlay() {
  UseLampsOffOverlay = true;
}
#endif



/******************************************************
 * 
 * 
 *    Helper Functions
 *    
 *    
*******************************************************/

void RPU_ClearVariables() {
  // Reset solenoid stack
  SolenoidStackFirst = 0;
  SolenoidStackLast = 0;

  // Reset switch stack
  SwitchStackFirst = 0;
  SwitchStackLast = 0;

#if (RPU_MPU_ARCHITECTURE > 9)
  GameOverLine = true;
  // Reset sound stack
  SoundStackFirst = 0;
  SoundStackLast = 0;
#endif

  CurrentDisplayDigit = 0;

  // Set default values for the displays
  for (int displayCount = 0; displayCount < 5; displayCount++) {
    for (int digitCount = 0; digitCount < RPU_OS_NUM_DIGITS; digitCount++) {
      DisplayDigits[displayCount][digitCount] = 0;
    }
    DisplayDigitEnable[displayCount] = 0x00;
  }
#if (RPU_MPU_ARCHITECTURE>=13)
  DisplayCommas = 0x00;
#endif

  // Turn off all lamp states
  for (int lampBankCounter = 0; lampBankCounter < RPU_NUM_LAMP_BANKS; lampBankCounter++) {
    LampStates[lampBankCounter] = 0xFF;
    LampDim1[lampBankCounter] = 0x00;
    LampDim2[lampBankCounter] = 0x00;

#if (RPU_OS_HARDWARE_REV==200)
    OldLampStates[lampBankCounter] = 0xFF;
#endif    
  }

  for (int lampFlashCount = 0; lampFlashCount < RPU_MAX_LAMPS; lampFlashCount++) {
    LampFlashPeriod[lampFlashCount] = 0;
  }

  // Reset all the switch values
  // (set them as closed so that if they're stuck they don't register as new events)
  byte switchCount;
  for (switchCount = 0; switchCount < NUM_SWITCH_BYTES; switchCount++) {
    SwitchesMinus2[switchCount] = 0xFF;
    SwitchesMinus1[switchCount] = 0xFF;
    SwitchesNow[switchCount] = 0xFF;
    SwitchInverter[switchCount] = 0x00;
#ifdef RPU_STREAMLINED_IMMEDIATE_SOLENOIDS
    ImmediateSolenoidSwitchMask[switchCount] = 0x00;
#endif
  }

#ifdef RPU_STREAMLINED_IMMEDIATE_SOLENOIDS
  for (byte count = 0; count < MAX_IMMEDIATE_STREAMLINED_SOLENOIDS; count++) {
    ImmediateSolenoidSwitchByte[count] = 0x00;
    ImmediateSolenoidSwitchFlag[count] = 0x00;
  }

  if (GameSwitches) {
    for (byte count = 0; count < NumGameSwitches; count++) {
      if (GameSwitches[count].switchNum < MAX_NUM_SWITCHES) {
        ImmediateSolenoidSwitchMask[GameSwitches[count].switchNum / 8] |= (0x01 << (GameSwitches[count].switchNum % 8));
        ImmediateSolenoidSwitchByte[count] = GameSwitches[count].switchNum / 8;
        ImmediateSolenoidSwitchFlag[count] = (0x01 << (GameSwitches[count].switchNum % 8));
      }
    }
/*
    if (DEBUG_MESSAGES) {
      char buf[256];
      for (byte count = 0; count < NUM_SWITCH_BYTES; count++) {
        sprintf(buf, "Switch mask byte %d = 0x%02X\n", count, ImmediateSolenoidSwitchMask[count]);
        Serial.write(buf);
      }
      for (byte count = 0; count < NumGameSwitches; count++) {
        sprintf(buf, "Triggered sol switch=%d, byte=%d, mask=0x%02X\n", GameSwitches[count].switchNum, ImmediateSolenoidSwitchByte[count], ImmediateSolenoidSwitchFlag[count]);
        Serial.write(buf);
      }
    }
*/    

  }
#endif

  for (byte count = 0; count < TIMED_SOLENOID_STACK_SIZE; count++) {
    TimedSolenoidStack[count].inUse = 0;
    TimedSolenoidStack[count].pushTime = 0;
    TimedSolenoidStack[count].solenoidNumber = 0;
    TimedSolenoidStack[count].numPushes = 0;
    TimedSolenoidStack[count].disableOverride = 0;
  }

#if (RPU_MPU_ARCHITECTURE > 9)
  for (byte count = 0; count < TIMED_SOUND_STACK_SIZE; count++) {
    TimedSoundStack[count].inUse = 0;
    TimedSoundStack[count].pushTime = 0;
    TimedSoundStack[count].soundNumber = 0;
    TimedSoundStack[count].numPushes = 0;
  }
#endif

#if defined(RPU_OS_USE_LAMP_OVERLAYS)
  RPU_ClearLampsOnOverlay();
  RPU_ClearLampsOffOverlay();
#endif

}




/******************************************************
 * 
 * 
 *    Sound Handling Functions
 *    
 *    
*******************************************************/

#ifdef RPU_OS_USE_S_AND_T

void RPU_PlaySoundSAndT(byte soundByte) {

  byte oldSolenoidControlByte, soundLowerNibble, soundUpperNibble;

  // mask further zero-crossing interrupts during this
  noInterrupts();

  // Get the current value of U11:PortB - current solenoids
  oldSolenoidControlByte = RPU_DataRead(ADDRESS_U11_B);
  soundLowerNibble = (oldSolenoidControlByte & 0xF0) | (soundByte & 0x0F);
  soundUpperNibble = (oldSolenoidControlByte & 0xF0) | (soundByte / 16);

  // Put 1s on momentary solenoid lines
  RPU_DataWrite(ADDRESS_U11_B, oldSolenoidControlByte | 0x0F);

  // Put sound latch low
  RPU_DataWrite(ADDRESS_U11_B_CONTROL, 0x34);

  // Let the strobe stay low for a moment
  delayMicroseconds(32);

  // Put sound latch high
  RPU_DataWrite(ADDRESS_U11_B_CONTROL, 0x3C);

  // put the new byte on U11:PortB (the lower nibble is currently loaded)
  RPU_DataWrite(ADDRESS_U11_B, soundLowerNibble);

  // wait 138 microseconds
  delayMicroseconds(138);

  // put the new byte on U11:PortB (the uppper nibble is currently loaded)
  RPU_DataWrite(ADDRESS_U11_B, soundUpperNibble);

  // wait 76 microseconds
  delayMicroseconds(145);

  // Restore the original solenoid byte
  RPU_DataWrite(ADDRESS_U11_B, oldSolenoidControlByte);

  // Put sound latch low
  RPU_DataWrite(ADDRESS_U11_B_CONTROL, 0x34);

  interrupts();
}
#endif

// With hardware rev 1, this function relies on D13 being connected to A5 because it writes to address 0xA0
// A0  - A0   0
// A1  - A1   0
// A2  - n/c  0
// A3  - A2   0
// A4  - A3   0
// A5  - D13  1
// A6  - n/c  0
// A7  - A4   1
// A8  - n/c  0
// A9  - GND  0
// A10 - n/c  0
// A11 - n/c  0
// A12 - GND  0
// A13 - n/c  0
#ifdef RPU_OS_USE_SB100
void RPU_PlaySB100(byte soundByte) {

#if (RPU_OS_HARDWARE_REV==1)
  PORTB = PORTB | 0x20;
#endif

  RPU_DataWrite(ADDRESS_SB100, soundByte);

#if (RPU_OS_HARDWARE_REV==1)
  PORTB = PORTB & 0xDF;
#endif

}

#if (RPU_OS_HARDWARE_REV==2)
void RPU_PlaySB100Chime(byte soundByte) {

  RPU_DataWrite(ADDRESS_SB100_CHIMES, soundByte);

}
#endif
#endif


#if defined(RPU_OS_USE_DASH50) || defined(RPU_OS_USE_DASH51)
void RPU_PlaySoundDash51(byte soundByte) {

  // This device has 32 possible sounds, but they're mapped to
  // 0 - 15 and then 128 - 143 on the original card, with bits b4, b5, and b6 reserved
  // for timing controls.
  // For ease of use, I've mapped the sounds from 0-31

  byte oldSolenoidControlByte, soundLowerNibble, displayWithSoundBit4, oldDisplayByte;

  // mask further zero-crossing interrupts during this
  noInterrupts();

  // Get the current value of U11:PortB - current solenoids
  oldSolenoidControlByte = RPU_DataRead(ADDRESS_U11_B);
  oldDisplayByte = RPU_DataRead(ADDRESS_U11_A);
  soundLowerNibble = (oldSolenoidControlByte & 0xF0) | (soundByte & 0x0F);
  displayWithSoundBit4 = oldDisplayByte;
  if (soundByte & 0x10) displayWithSoundBit4 |= 0x02;
  else displayWithSoundBit4 &= 0xFD;

  // Put 1s on momentary solenoid lines
  RPU_DataWrite(ADDRESS_U11_B, oldSolenoidControlByte | 0x0F);

  // Put sound latch low
  RPU_DataWrite(ADDRESS_U11_B_CONTROL, 0x34);

  // Let the strobe stay low for a moment
  delayMicroseconds(68);

  // put bit 4 on Display Enable 7
  RPU_DataWrite(ADDRESS_U11_A, displayWithSoundBit4);

  // Put sound latch high
  RPU_DataWrite(ADDRESS_U11_B_CONTROL, 0x3C);

  // put the new byte on U11:PortB (the lower nibble is currently loaded)
  RPU_DataWrite(ADDRESS_U11_B, soundLowerNibble);

  // wait 180 microseconds
  delayMicroseconds(180);

  // Restore the original solenoid byte
  RPU_DataWrite(ADDRESS_U11_B, oldSolenoidControlByte);

  // Restore the original display byte
  RPU_DataWrite(ADDRESS_U11_A, oldDisplayByte);

  // Put sound latch low
  RPU_DataWrite(ADDRESS_U11_B_CONTROL, 0x34);

  interrupts();
}

#endif

#if (RPU_OS_HARDWARE_REV>=2 && defined(RPU_OS_USE_SB300))

void RPU_PlaySB300SquareWave(byte soundRegister, byte soundByte) {
  RPU_DataWrite(ADDRESS_SB300_SQUARE_WAVES + soundRegister, soundByte);
}

void RPU_PlaySB300Analog(byte soundRegister, byte soundByte) {
  RPU_DataWrite(ADDRESS_SB300_ANALOG + soundRegister, soundByte);
}

#endif


#if defined(RPU_OS_USE_WTYPE_1_SOUND) || defined(RPU_OS_USE_WTYPE_2_SOUND)
#if defined(RPU_OS_USE_WTYPE_2_SOUND)
unsigned short SoundLowerLimit = 0x0000;
unsigned short SoundUpperLimit = 0x0080;
#else
unsigned short SoundLowerLimit = 0x0100;
unsigned short SoundUpperLimit = 0x1F00;
#endif

// RPU_OS_USE_WTYPE_1_SOUND or RPU_OS_USE_WTYPE_2_SOUND
void RPU_SetSoundValueLimits(unsigned short lowerLimit, unsigned short upperLimit) {
  SoundLowerLimit = lowerLimit;
  SoundUpperLimit = upperLimit;
}

// RPU_OS_USE_WTYPE_1_SOUND or RPU_OS_USE_WTYPE_2_SOUND
int SpaceLeftOnSoundStack() {
  if (SoundStackFirst >= SOUND_STACK_SIZE || SoundStackLast >= SOUND_STACK_SIZE) return 0;
  if (SoundStackLast >= SoundStackFirst) return ((SOUND_STACK_SIZE - 1) - (SoundStackLast - SoundStackFirst));
  return (SoundStackFirst - SoundStackLast) - 1;
}

// RPU_OS_USE_WTYPE_1_SOUND or RPU_OS_USE_WTYPE_2_SOUND
void RPU_PushToSoundStack(unsigned short soundNumber, byte numPushes) {
#if (RPU_OS_HARDWARE_REV==200)
#if (RPU_MPU_ARCHITECTURE<13)
  RPU_LISYSendSoundCommand(soundNumber/256);
#else
  RPU_LISYSendSoundCommand(soundNumber);
#endif
  // If the solenoid stack last index is out of range, then it's an error - return
  if (SpaceLeftOnSoundStack() == 0) return;
  if (soundNumber < SoundLowerLimit || soundNumber > SoundUpperLimit) return;

  for (int count = 0; count < numPushes; count++) {
    SoundStack[SoundStackLast] = soundNumber;

    SoundStackLast += 1;
    if (SoundStackLast == SOUND_STACK_SIZE) {
      // If the end index is off the end, then wrap
      SoundStackLast = 0;
    }
    // If the stack is now full, return
    if (SpaceLeftOnSoundStack() == 0) return;
  }
#endif  
}

// RPU_OS_USE_WTYPE_1_SOUND or RPU_OS_USE_WTYPE_2_SOUND
unsigned short PullFirstFromSoundStack() {
  // If first and last are equal, there's nothing on the stack
  if (SoundStackFirst == SoundStackLast) {
    return SOUND_STACK_EMPTY;
  }

  unsigned short retVal = SoundStack[SoundStackFirst];

  SoundStackFirst += 1;
  if (SoundStackFirst >= SOUND_STACK_SIZE) SoundStackFirst = 0;

  return retVal;
}

// RPU_OS_USE_WTYPE_1_SOUND or RPU_OS_USE_WTYPE_2_SOUND
boolean RPU_PushToTimedSoundStack(unsigned short soundNumber, byte numPushes, unsigned long whenToPlay) {
  for (int count = 0; count < TIMED_SOUND_STACK_SIZE; count++) {
    if (!TimedSoundStack[count].inUse) {
      TimedSoundStack[count].inUse = true;
      TimedSoundStack[count].pushTime = whenToPlay;
      TimedSoundStack[count].soundNumber = soundNumber;
      TimedSoundStack[count].numPushes = numPushes;
      return true;
    }
  }
  return false;
}

// RPU_OS_USE_WTYPE_1_SOUND or RPU_OS_USE_WTYPE_2_SOUND
void RPU_UpdateTimedSoundStack(unsigned long curTime) {
  for (int count = 0; count < TIMED_SOUND_STACK_SIZE; count++) {
    if (TimedSoundStack[count].inUse && TimedSoundStack[count].pushTime < curTime) {
      RPU_PushToSoundStack(TimedSoundStack[count].soundNumber, TimedSoundStack[count].numPushes);
      TimedSoundStack[count].inUse = false;
    }
  }
}
#endif

#ifdef RPU_OS_USE_WTYPE_11_SOUND
void RPU_PlayW11Sound(byte soundNum) {
  RPU_DataWrite(PIA_SOUND_11_PORT_A, soundNum);
  // Strobe CA2
  RPU_DataWrite(PIA_SOUND_11_CONTROL_A, 0x34);
  RPU_DataWrite(PIA_SOUND_11_CONTROL_A, 0x3C);
}

void RPU_PlayW11Music(byte songNum) {
  RPU_DataWrite(PIA_WIDGET_PORT_B, songNum);
  // Strobe CA2
  RPU_DataWrite(PIA_WIDGET_CONTROL_B, 0x34);
  RPU_DataWrite(PIA_WIDGET_CONTROL_B, 0x3C);
}
#endif



/******************************************************
 * 
 * 
 *    EEPROM Helper Functions
 *    
 *    
*******************************************************/

void RPU_WriteByteToEEProm(unsigned short startByte, byte value) {
  EEPROM.write(startByte, value);
}

byte RPU_ReadByteFromEEProm(unsigned short startByte) {
  byte value = EEPROM.read(startByte);

  // If this value is unset, set it
  if (value == 0xFF) {
    value = 0;
    RPU_WriteByteToEEProm(startByte, value);
  }
  return value;
}

unsigned long RPU_ReadULFromEEProm(unsigned short startByte, unsigned long defaultValue) {
  unsigned long value;

  value = (((unsigned long)EEPROM.read(startByte + 3)) << 24) |
          ((unsigned long)(EEPROM.read(startByte + 2)) << 16) |
          ((unsigned long)(EEPROM.read(startByte + 1)) << 8) |
          ((unsigned long)(EEPROM.read(startByte)));

  if (value == 0xFFFFFFFF) {
    value = defaultValue;
    RPU_WriteULToEEProm(startByte, value);
  }
  return value;
}

void RPU_WriteULToEEProm(unsigned short startByte, unsigned long value) {
  EEPROM.write(startByte + 3, (byte)(value >> 24));
  EEPROM.write(startByte + 2, (byte)((value >> 16) & 0x000000FF));
  EEPROM.write(startByte + 1, (byte)((value >> 8) & 0x000000FF));
  EEPROM.write(startByte, (byte)(value & 0x000000FF));
}




/******************************************************
 * 
 * 
 *    Initialization and ISR Functions
 *    
 *    
*******************************************************/
#if (RPU_OS_HARDWARE_REV==102)
boolean CheckForMPUClock() {
  pinMode(RPU_DISABLE_PHI_FROM_MPU, OUTPUT);
  digitalWrite(RPU_DISABLE_PHI_FROM_MPU, 1);
  pinMode(RPU_DISABLE_PHI_FROM_CPU, OUTPUT);
  digitalWrite(RPU_DISABLE_PHI_FROM_CPU, 1);
  pinMode(RPU_PHI2_PIN, INPUT_PULLUP);

  unsigned long startTime = millis();
  int sawClockLow = 0;
  int sawClockHigh = 0;
  while (millis() < (startTime + 10)) {
    if (PING & 0x04) sawClockHigh += 1;
    else sawClockLow += 1;
  }

  if (sawClockLow > 25 && sawClockHigh > 25) {
    return true;
  }

  // At this point, since we didn't see the mpu clock, we
  // can assume that the clock is generated by the CPU,
  // but we can check if we want
  digitalWrite(RPU_DISABLE_PHI_FROM_CPU, 0);

  sawClockLow = 0;
  sawClockHigh = 0;
  startTime = millis();
  byte lastState = 0;
  for (int count = 0; count < 1000; count++) {
    if (PING & 0x04 && !lastState) {
      sawClockHigh += 1;
      lastState = 1;
    } else if (lastState) {
      sawClockLow += 1;
      lastState = 0;
    }
  }

  digitalWrite(RPU_DISABLE_PHI_FROM_CPU, 1);

  return false;
}
#endif

#if (RPU_MPU_ARCHITECTURE==5)
#define RPU400_PART 3      // Bally 6803 (Rev 402)
#include "RPU400.h"
#elif (RPU_MPU_ARCHITECTURE<10)

volatile int numberOfU10Interrupts = 0;
volatile int numberOfU11Interrupts = 0;
volatile byte InsideZeroCrossingInterrupt = 0;

// INTERRUPT SERVICE ROUTINE
// for ARCH 1 (B/S)
// RPU_MPU_ARCHITECTURE < 10
ISR(TIMER1_COMPA_vect) {    //This is the interrupt request

// Intercept the flag before the backup wipes it
  if (RPU_DataRead(ADDRESS_U10_A_CONTROL) & 0x80) {
    PushToSwitchStack(SW_SELF_TEST_SWITCH);
  }
  
  // Backup U10A
  byte backupU10A = RPU_DataRead(ADDRESS_U10_A);

  // Disable lamp decoders & strobe latch
  RPU_DataWrite(ADDRESS_U10_A, 0xFF);
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, RPU_DataRead(ADDRESS_U10_B_CONTROL) | 0x08);
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, RPU_DataRead(ADDRESS_U10_B_CONTROL) & 0xF7);
#ifdef RPU_OS_USE_AUX_LAMPS
  // Also park the aux lamp board
  RPU_DataWrite(ADDRESS_U11_A_CONTROL, RPU_DataRead(ADDRESS_U11_A_CONTROL) | 0x08);
  RPU_DataWrite(ADDRESS_U11_A_CONTROL, RPU_DataRead(ADDRESS_U11_A_CONTROL) & 0xF7);
#endif

  // Blank Displays
  RPU_DataWrite(ADDRESS_U10_A_CONTROL, RPU_DataRead(ADDRESS_U10_A_CONTROL) & 0xF7);
  // Set all 5 display latch strobes high
  RPU_DataWrite(ADDRESS_U11_A, (RPU_DataRead(ADDRESS_U11_A)) | 0x01);
  RPU_DataWrite(ADDRESS_U10_A, 0x0F);

  byte displayStrobeMask = 0x01;
  byte displayDigitsMask;
#ifdef RPU_OS_USE_7_DIGIT_DISPLAYS
  displayDigitsMask = (0x02 << CurrentDisplayDigit);
#else
  displayDigitsMask = RPU_DataRead(ADDRESS_U11_A) & 0x02;
  displayDigitsMask |= (0x04 << CurrentDisplayDigit);
#endif

  // Write current display digits to 5 displays
  for (int displayCount = 0; displayCount < 5; displayCount++) {

    // The BCD for this digit is in b4-b7, and the display latch strobes are in b0-b3 (and U11A:b0)
    byte displayDataByte = ((DisplayDigits[displayCount][CurrentDisplayDigit]) << 4) | 0x0F;
    byte displayEnable = ((DisplayDigitEnable[displayCount]) >> CurrentDisplayDigit) & 0x01;

    // if this digit shouldn't be displayed, then set data lines to 0xFX so digit will be blank
    if (!displayEnable) displayDataByte = 0xFF;

    // Calculate which bit needs to be dropped
    if (displayCount < 4) {
      displayDataByte &= ~(displayStrobeMask);
    }

    // Write out the digit & strobe (if it's 0-3)
    // The current number to display is the upper nibble of displayDataByte,
    // and the lower nibble is the strobe lines for the four score displays.
    // The strobe for the four score displays is high here because then the strobes
    // are NOR'd with U10:CA2 (which mutes the signals during other actions).
    // Only one strobe is low (from the above line.
    RPU_DataWrite(ADDRESS_U10_A, displayDataByte);
    if (displayCount == 4) {
      // Strobe #5 latch on U11A:b0
      RPU_DataWrite(ADDRESS_U11_A, displayDigitsMask & 0xFE);
    }

    // Right now the "Display Latch Strobe" is high

    // Put the latch strobe bits back high (low on the port)
    delayMicroseconds(16);
    if (displayCount < 4) {
      displayDataByte |= 0x0F;
      // Need to delay a little to make sure the strobe is low (high on the port) for long enough
      RPU_DataWrite(ADDRESS_U10_A, displayDataByte);
    } else {
      RPU_DataWrite(ADDRESS_U11_A, displayDigitsMask | 0x01);
    }

    displayStrobeMask *= 2;
  }

  // While the data is being strobed, we need to enable the current digit
  RPU_DataWrite(ADDRESS_U11_A, displayDigitsMask | 0x01);

  CurrentDisplayDigit = CurrentDisplayDigit + 1;
  if (CurrentDisplayDigit >= RPU_OS_NUM_DIGITS) {
    CurrentDisplayDigit = 0;
    DisplayOffCycle ^= true;
  }

  // Stop Blanking (current digits are all latched and ready)
  RPU_DataWrite(ADDRESS_U10_A_CONTROL, RPU_DataRead(ADDRESS_U10_A_CONTROL) | 0x08);

  // Restore 10A from backup
  RPU_DataWrite(ADDRESS_U10_A, backupU10A);

}

// RPU_MPU_ARCHITECTURE < 10
void InterruptService3() {
  byte u10AControl = RPU_DataRead(ADDRESS_U10_A_CONTROL);
  if (u10AControl & 0x80) {
    // self test switch
    if (RPU_DataRead(ADDRESS_U10_A_CONTROL) & 0x80) PushToSwitchStack(SW_SELF_TEST_SWITCH);
    RPU_DataRead(ADDRESS_U10_A);
  }

  // If we get a weird interupt from U11B, clear it
  byte u11BControl = RPU_DataRead(ADDRESS_U11_B_CONTROL);
  if (u11BControl & 0x80) {
    RPU_DataRead(ADDRESS_U11_B);
  }

  byte u11AControl = RPU_DataRead(ADDRESS_U11_A_CONTROL);
  byte u10BControl = RPU_DataRead(ADDRESS_U10_B_CONTROL);

  // If the interrupt bit on the display interrupt is on, do the display refresh
  if (u11AControl & 0x80) {
    RPU_DataRead(ADDRESS_U11_A);
    numberOfU11Interrupts += 1;
  }

  // If the IRQ bit of U10BControl is set, do the Zero-crossing interrupt handler
  if ((u10BControl & 0x80)) {
    // Read U10B to clear interrupt
    RPU_DataRead(ADDRESS_U10_B);
  }
  if ((u10BControl & 0x80) && (InsideZeroCrossingInterrupt == 0)) {

    InsideZeroCrossingInterrupt = InsideZeroCrossingInterrupt + 1;
    // Read U10B to clear interrupt
    RPU_DataRead(ADDRESS_U10_B);

    byte u10BControlLatest = RPU_DataRead(ADDRESS_U10_B_CONTROL);

    // Backup contents of U10A
    byte backup10A = RPU_DataRead(ADDRESS_U10_A);

    // Latch 0xFF separately without interrupt clear
    RPU_DataWrite(ADDRESS_U10_A, 0xFF);
    RPU_DataWrite(ADDRESS_U10_B_CONTROL, RPU_DataRead(ADDRESS_U10_B_CONTROL) | 0x08);
    RPU_DataWrite(ADDRESS_U10_B_CONTROL, RPU_DataRead(ADDRESS_U10_B_CONTROL) & 0xF7);

    // Turn off U10BControl interrupts
    RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x30);

    // Copy old switch values
    byte switchCount;
    byte startingClosures;
    byte validClosures;
    byte tempSwitchesNow[NUM_SWITCH_BYTES];
    
    for (switchCount = 0; switchCount < NUM_SWITCH_BYTES; switchCount++) {
      // Enable switch strobe
#if defined(RPU_USE_EXTENDED_SWITCHES_ON_PB4) or defined(RPU_USE_EXTENDED_SWITCHES_ON_PB7)
      if (switchCount < NUM_SWITCH_BYTES_ON_U10_PORT_A) {
        RPU_DataWrite(ADDRESS_U10_A, 0x01 << switchCount);
      } else {
        RPU_SetContinuousSolenoidBit(true, ST5_CONTINUOUS_SOLENOID_BIT);
      }
#else
      RPU_DataWrite(ADDRESS_U10_A, 0x01 << switchCount);
#endif

      // Turn off U10:CB2 if it's on (because it strobes the last bank of dip switches
      RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x34);

      // Delay for switch capacitors to charge
      delayMicroseconds(RPU_OS_SWITCH_DELAY_IN_MICROSECONDS);

      // Read the switches
      tempSwitchesNow[switchCount] = RPU_DataRead(ADDRESS_U10_B) ^ SwitchInverter[switchCount];

      //Unset the strobe
      RPU_DataWrite(ADDRESS_U10_A, 0x00);
#if defined(RPU_USE_EXTENDED_SWITCHES_ON_PB4) or defined(RPU_USE_EXTENDED_SWITCHES_ON_PB7)
      RPU_SetContinuousSolenoidBit(false, ST5_CONTINUOUS_SOLENOID_BIT);
#endif

      // There are no port reads or writes for the rest of the loop, 
      // so we can allow the display interrupt to fire
      interrupts();
      
      // Wait so total delay will allow lamp SCRs to get to the proper voltage
      delayMicroseconds(RPU_OS_TIMING_LOOP_PADDING_IN_MICROSECONDS);
      
      noInterrupts();
    }
    RPU_DataWrite(ADDRESS_U10_A, backup10A);

#ifndef RPU_STREAMLINED_IMMEDIATE_SOLENOIDS

    for (switchCount = 0; (switchCount < NUM_SWITCH_BYTES); switchCount++) {

      SwitchesMinus2[switchCount] = SwitchesMinus1[switchCount];
      SwitchesMinus1[switchCount] = SwitchesNow[switchCount];
      SwitchesNow[switchCount] = tempSwitchesNow[switchCount];

      // Some switches need to trigger immediate closures (bumpers & slings)
      startingClosures = (SwitchesNow[switchCount]) & (~SwitchesMinus1[switchCount]);
      boolean immediateSolenoidFired = false;
      // If one of the switches is starting to close (off, on)
      if (startingClosures) {
        // Loop on bits of switch byte
        for (byte bitCount = 0; bitCount < 8 && immediateSolenoidFired == false; bitCount++) {
          // If this switch bit is closed
          if (startingClosures & 0x01) {
            byte startingSwitchNum = switchCount * 8 + bitCount;
            // Loop on immediate switch data
            for (int immediateSwitchCount = 0; immediateSwitchCount < NumGamePrioritySwitches && immediateSolenoidFired == false; immediateSwitchCount++) {
              // If this switch requires immediate action
              if (GameSwitches && startingSwitchNum == GameSwitches[immediateSwitchCount].switchNum) {
                // Start firing this solenoid (just one until the closure is validate
                PushToFrontOfSolenoidStack(GameSwitches[immediateSwitchCount].solenoid, 1);
                immediateSolenoidFired = true;
              }
            }
          }
          startingClosures = startingClosures >> 1;
        }
      }

      immediateSolenoidFired = false;
      validClosures = (SwitchesNow[switchCount] & SwitchesMinus1[switchCount]) & ~SwitchesMinus2[switchCount];
      // If there is a valid switch closure (off, on, on)
      if (validClosures) {
        // Loop on bits of switch byte
        for (byte bitCount = 0; bitCount < 8; bitCount++) {
          // If this switch bit is closed
          if (validClosures & 0x01) {
            byte validSwitchNum = switchCount * 8 + bitCount;
            // Loop through all switches and see what's triggered
            for (int validSwitchCount = 0; validSwitchCount < NumGameSwitches; validSwitchCount++) {

              // If we've found a valid closed switch
              if (GameSwitches && GameSwitches[validSwitchCount].switchNum == validSwitchNum) {

                // If we're supposed to trigger a solenoid, then do it
                if (GameSwitches[validSwitchCount].solenoid != SOL_NONE) {
                  if (validSwitchCount < NumGamePrioritySwitches && immediateSolenoidFired == false) {
                    PushToFrontOfSolenoidStack(GameSwitches[validSwitchCount].solenoid, GameSwitches[validSwitchCount].solenoidHoldTime);
                  } else {
                    RPU_PushToSolenoidStack(GameSwitches[validSwitchCount].solenoid, GameSwitches[validSwitchCount].solenoidHoldTime);
                  }
                } // End if this is a real solenoid
              } // End if this is a switch in the switch table
            } // End loop on switches in switch table
            // Push this switch to the game rules stack
            PushToSwitchStack(validSwitchNum);
          }
          validClosures = validClosures >> 1;
        }
      }

#else

    for (switchCount = 0; (switchCount < NUM_SWITCH_BYTES); switchCount++) {

      SwitchesMinus2[switchCount] = SwitchesMinus1[switchCount];
      SwitchesMinus1[switchCount] = SwitchesNow[switchCount];
      SwitchesNow[switchCount] = tempSwitchesNow[switchCount];

      // Streamlined version of solenoid handling
      boolean immediateSolenoidFired = false;
      // Some switches need to trigger immediate closures (bumpers & slings)
      startingClosures = (SwitchesNow[switchCount]) & (~SwitchesMinus1[switchCount]);
      if (startingClosures & ImmediateSolenoidSwitchMask[switchCount]) {
        // This switch requires an immediate solenoid response
        for (byte immediateTrigger = 0; immediateTrigger < NumGamePrioritySwitches; immediateTrigger++) {
          if (ImmediateSolenoidSwitchByte[immediateTrigger] == switchCount && (ImmediateSolenoidSwitchFlag[immediateTrigger]&startingClosures)) {
            // Start firing this solenoid (just one until the closure is validate
            PushToFrontOfSolenoidStack(GameSwitches[immediateTrigger].solenoid, 1);
            immediateSolenoidFired = true;
            break;
          }
        }
      }

      immediateSolenoidFired = false;
      validClosures = (SwitchesNow[switchCount] & SwitchesMinus1[switchCount]) & ~SwitchesMinus2[switchCount];
      // If there is a valid switch closure (off, on, on)
      if (validClosures) {

        // Fire solenoid, if it's registered to this switch
        if (validClosures & ImmediateSolenoidSwitchMask[switchCount]) {
          for (byte immediateTrigger = 0; immediateTrigger < NumGameSwitches; immediateTrigger++) {
            if (ImmediateSolenoidSwitchByte[immediateTrigger] == switchCount && (ImmediateSolenoidSwitchFlag[immediateTrigger]&validClosures)) {
              if (immediateTrigger < NumGamePrioritySwitches && immediateSolenoidFired == false) {
                PushToFrontOfSolenoidStack(GameSwitches[immediateTrigger].solenoid, GameSwitches[immediateTrigger].solenoidHoldTime);
              } else {
                RPU_PushToSolenoidStack(GameSwitches[immediateTrigger].solenoid, GameSwitches[immediateTrigger].solenoidHoldTime);
              }
            }
          }
        }

        // Now push any switches to the stack
        byte validSwitchNum = switchCount * 8;
        for (byte count = 0; count < 8; count++) {
          if (validClosures & 0x01) {
            PushToSwitchStack(validSwitchNum);
          }
          validSwitchNum += 1;
          validClosures /= 2;
        }

      }

#endif

    }

    if (NumCyclesBeforeRevertingSolenoidByte != 0) {
      NumCyclesBeforeRevertingSolenoidByte -= 1;
      if (NumCyclesBeforeRevertingSolenoidByte == 0) {
        CurrentSolenoidByte |= RevertSolenoidBit;
        RevertSolenoidBit = 0x00;
      }
    }

    // If we need to turn off momentary solenoids, do it first
    byte momentarySolenoidAtStart = PullFirstFromSolenoidStack();
    if (momentarySolenoidAtStart != SOLENOID_STACK_EMPTY) {
      CurrentSolenoidByte = (CurrentSolenoidByte & 0xF0) | momentarySolenoidAtStart;
      RPU_DataWrite(ADDRESS_U11_B, CurrentSolenoidByte);
    } else {
      CurrentSolenoidByte = (CurrentSolenoidByte & 0xF0) | SOL_NONE;
      RPU_DataWrite(ADDRESS_U11_B, CurrentSolenoidByte);
    }

    for (int lampByteCount = 0; lampByteCount < 8; lampByteCount++) {
      for (byte nibbleCount = 0; nibbleCount < 2; nibbleCount++) {

        // We skip iteration number 16 because the last position is to park the lamps
        if (lampByteCount == (7) && nibbleCount) continue;

        byte lampData = 0xF0 + (lampByteCount * 2) + nibbleCount;

        interrupts();
        __asm__ __volatile__("nop\n\t");
        noInterrupts();
        RPU_DataWrite(ADDRESS_U10_A, 0xFF);

        // Latch address & strobe
        RPU_DataWrite(ADDRESS_U10_A, lampData);
#ifdef RPU_SLOW_DOWN_LAMP_STROBE
        delayMicroseconds(2);
#endif

        RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x38);
#ifdef RPU_SLOW_DOWN_LAMP_STROBE
        delayMicroseconds(2);
#endif

        RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x30);
#ifdef RPU_SLOW_DOWN_LAMP_STROBE
        delayMicroseconds(2);
#endif

        byte curLampByte = LampStates[lampByteCount];
        // Every other time through the cycle, we OR in the dim variable
        // in order to dim those lights
        if (numberOfU10Interrupts % DimDivisor1) curLampByte |= (LampDim1[lampByteCount]);
        if (numberOfU10Interrupts % DimDivisor2) curLampByte |= (LampDim2[lampByteCount]);

#if defined(RPU_OS_USE_LAMP_OVERLAYS)
        if (UseLampsOffOverlay) curLampByte |= LampsOffOverlay[lampByteCount];
        if (UseLampsOnOverlay) curLampByte &= LampsOnOverlay[lampByteCount];
#endif

        // Use the inhibit lines to set the actual data to the lamp SCRs
        // (here, we don't care about the lower nibble because the address was already latched)
        byte nibbleOffset = (nibbleCount) ? 1 : 16;
        byte lampOutput = (curLampByte * nibbleOffset);

        RPU_DataWrite(ADDRESS_U10_A, lampOutput | 0x0F);
#ifdef RPU_SLOW_DOWN_LAMP_STROBE
        delayMicroseconds(2);
#endif
#if (RPU_OS_HARDWARE_REV==400)
        delayMicroseconds(RPU_400_LAMP_GATE_US);   // hold the gate pulse (see RPU_400_LAMP_GATE_US)
#endif
      } // end loop on nibble
    } // end loop on lamp bytes


#ifdef RPU_OS_USE_AUX_LAMPS
    // Latch 0xFF separately without interrupt clear
    // to park 0xFF in main lamp board
    RPU_DataWrite(ADDRESS_U10_A, 0xFF);
    RPU_DataWrite(ADDRESS_U10_B_CONTROL, RPU_DataRead(ADDRESS_U10_B_CONTROL) | 0x08);
    RPU_DataWrite(ADDRESS_U10_B_CONTROL, RPU_DataRead(ADDRESS_U10_B_CONTROL) & 0xF7);

    // For the first four bits of lamps, we're going to look at LampStates[7] again
    // and use those top 4 bits that we didn't use before. Then we're going
    // to move on with bytes 8, 9, and 10 for the remaining 24 bits of data
    byte auxBankNum = 0;
    for (int lampByteCount = 7; lampByteCount < RPU_NUM_LAMP_BANKS; lampByteCount++) {
      for (byte nibbleCount = 0; nibbleCount < 2; nibbleCount++) {
        if (lampByteCount == 7) nibbleCount = 1; // skip the first nibble of byte 7 because it belongs to primary lamps
        byte nibbleOffset = (nibbleCount) ? 1 : 16;

        byte curLampByte = LampStates[lampByteCount];
        // Every other time through the cycle, we OR in the dim variable
        // in order to dim those lights
        if (numberOfU10Interrupts % DimDivisor1) curLampByte |= (LampDim1[lampByteCount]);
        if (numberOfU10Interrupts % DimDivisor2) curLampByte |= (LampDim2[lampByteCount]);

#if defined(RPU_OS_USE_LAMP_OVERLAYS)
        if (UseLampsOffOverlay) curLampByte |= LampsOffOverlay[lampByteCount];
        if (UseLampsOnOverlay) curLampByte &= LampsOnOverlay[lampByteCount];
#endif

        byte lampOutput = (curLampByte * nibbleOffset);

        // The data will be in the upper nibble, but we need the bank count in the lower
        lampOutput &= 0xF0;
        lampOutput += auxBankNum;

        interrupts();
        __asm__ __volatile__("nop\n\t");
        noInterrupts();
        RPU_DataWrite(ADDRESS_U10_A, 0xFF);

        RPU_DataWrite(ADDRESS_U10_A, lampOutput | 0xF0);
        RPU_DataWrite(ADDRESS_U11_A_CONTROL, RPU_DataRead(ADDRESS_U11_A_CONTROL) | 0x08);
        RPU_DataWrite(ADDRESS_U11_A_CONTROL, RPU_DataRead(ADDRESS_U11_A_CONTROL) & 0xF7);
        RPU_DataWrite(ADDRESS_U10_A, lampOutput);

        auxBankNum += 1;
      }
    }
#endif

    // Latch 0xFF separately without interrupt clear
    RPU_DataWrite(ADDRESS_U10_A, 0xFF);
    RPU_DataWrite(ADDRESS_U10_B_CONTROL, RPU_DataRead(ADDRESS_U10_B_CONTROL) | 0x08);
    RPU_DataWrite(ADDRESS_U10_B_CONTROL, RPU_DataRead(ADDRESS_U10_B_CONTROL) & 0xF7);

    interrupts();
    __asm__ __volatile__("nop\n\t");
    noInterrupts();

    InsideZeroCrossingInterrupt = 0;
    RPU_DataWrite(ADDRESS_U10_A, backup10A);
    RPU_DataWrite(ADDRESS_U10_B_CONTROL, u10BControlLatest);

    // Read U10B to clear interrupt
    RPU_DataRead(ADDRESS_U10_B);
    numberOfU10Interrupts += 1;
  }
}

// RPU_MPU_ARCHITECTURE < 10
#if (RPU_OS_HARDWARE_REV!=400)   // Rev 400: RPU400.h
void RPU_HookInterrupts() {
  // Hook up the interrupt
  /*
    cli();
    TCCR2A|=(1<<WGM21);     //Set the CTC mode
    OCR2A=0xBA;            //Set the value for 3ms
    TIMSK2|=(1<<OCIE2A);   //Set the interrupt request
    TCCR2B|=(1<<CS22);     //Set the prescale 1/64 clock
    sei();                 //Enable interrupt
  */

  cli();
  //set timer1 interrupt at 1Hz
  TCCR1A = 0;// set entire TCCR1A register to 0
  TCCR1B = 0;// same for TCCR1B
  TCNT1  = 0;//initialize counter value to 0
  // set compare match register for selected increment
  OCR1A = RPU_OS_SOFTWARE_DISPLAY_INTERRUPT_INTERVAL;
  // turn on CTC mode
  TCCR1B |= (1 << WGM12);
  // Set CS10 and CS12 bits for 1024 prescaler
  TCCR1B |= (1 << CS12) | (1 << CS10);
  // enable timer compare interrupt
  TIMSK1 |= (1 << OCIE1A);
  sei();

  attachInterrupt(digitalPinToInterrupt(2), InterruptService3, LOW);
}
#endif


// RPU_MPU_ARCHITECTURE < 10
boolean LookFor6800Activity() {
  // Assume Arduino pins all start as input
  unsigned long startTime = millis();
  boolean sawHigh = false;
  boolean sawLow = false;
  // for one second, look for activity on the VMA line (A5)
  // If we see anything, then the MPU is active so we shouldn't run
  while ((millis() - startTime) < 1000) {
#if (RPU_OS_HARDWARE_REV==400)
    if (gpio_get(RPU_VMA_PIN)) sawHigh = true;
#else
    if (PINC & 0x20) sawHigh = true;
#endif
    else sawLow = true;
  }
  // If we saw both a high and low signal, then someone is toggling the
  // VMA line, so we should hang here forever (until reset)
  if (sawHigh && sawLow) {
    return true;
  }
  return false;
}

// RPU_MPU_ARCHITECTURE < 10
void SetupArduinoPorts() {
#if (RPU_OS_HARDWARE_REV==1)
  // Arduino A0 = MPU A0
  // Arduino A1 = MPU A1
  // Arduino A2 = MPU A3
  // Arduino A3 = MPU A4
  // Arduino A4 = MPU A7
  // Arduino A5 = MPU VMA
  // Set up the address lines A0-A7 as output
  DDRC = DDRC | 0x3F;
  // Set up D13 as address line A5 (and set it low)
  DDRB = DDRB | 0x20;
  PORTB = PORTB & 0xDF;
  // Set up control lines & data lines
  DDRD = DDRD & 0xEB;
  DDRD = DDRD | 0xE8;
  // Set VMA OFF
  PORTC = PORTC & 0xDF;
  // Set R/W to HIGH
  PORTD = (PORTD | 0x08);
#elif (RPU_OS_HARDWARE_REV==2)
  // Set up the address lines A0-A7 as output
  DDRC = DDRC | 0x3F;
  // Set up D13 as address line A7 (and set it high)
  DDRB = DDRB | 0x20;
  PORTB = PORTB | 0x20;
  // Set up control lines & data lines
  DDRD = DDRD & 0xEB;
  DDRD = DDRD | 0xE8;
  // Set VMA OFF
  PORTC = PORTC & 0xDF;
  // Set R/W to HIGH
  PORTD = (PORTD | 0x08);
#elif (RPU_OS_HARDWARE_REV==3)
  pinMode(3, INPUT); // CLK
  pinMode(4, OUTPUT); // VMA
  pinMode(5, OUTPUT); // R/W
  for (byte count = 6; count < 13; count++) pinMode(count, INPUT); // D0-D6
  pinMode(13, INPUT); // Switch
  pinMode(14, OUTPUT); // Halt
  pinMode(15, INPUT); // D7
  for (byte count = 16; count < 32; count++) pinMode(count, OUTPUT); // Address lines are output
  digitalWrite(5, HIGH);  // Set R/W line high (Read)
  digitalWrite(4, LOW);  // Set VMA line LOW
#elif (RPU_OS_HARDWARE_REV==4)
#endif

}

// RPU_MPU_ARCHITECTURE < 10
boolean CheckCreditResetSwitchArch1(byte creditResetSwitch) {
  // Check for credit button
  InitializeU10PIA();
  InitializeU11PIA();

  byte strobeNum = 0x01 << (creditResetSwitch / 8);
  byte switchNum = 0x01 << (creditResetSwitch % 8);
  RPU_DataWrite(ADDRESS_U10_A, strobeNum);
  // Turn off U10:CB2 if it's on (because it strobes the last bank of dip switches
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x34);

  // Delay for switch capacitors to charge
  delayMicroseconds(RPU_OS_SWITCH_DELAY_IN_MICROSECONDS);

  // Read the switches
  byte curSwitchByte = RPU_DataRead(ADDRESS_U10_B);

  //Unset the strobe
  RPU_DataWrite(ADDRESS_U10_A, 0x00);

  if (curSwitchByte & switchNum) {
    return true;
  }
  return false;
}

// RPU_MPU_ARCHITECTURE < 10
unsigned long RPU_InitializeMPUArch1(unsigned long initOptions, byte creditResetSwitch) {
  unsigned long retResult = RPU_RET_NO_ERRORS;
#if (RPU_OS_HARDWARE_REV==400)
  // The RP2350 keeps "EEPROM" in flash: a RAM copy, saved by RPU_Update. Open it unless someone
  // already has (PinNode can start first): opening it again would drop changes not yet saved.
  if (EEPROM.length() == 0) EEPROM.begin(4096);
#endif
  // Wait for board to boot
  delayMicroseconds(50000);
  delayMicroseconds(50000);

#if (RPU_OS_HARDWARE_REV==1) or (RPU_OS_HARDWARE_REV==2)
  (void)creditResetSwitch;

  if (initOptions & ( RPU_CMD_BOOT_ORIGINAL | RPU_CMD_BOOT_ORIGINAL_IF_CREDIT_RESET | RPU_CMD_BOOT_ORIGINAL_IF_NOT_CREDIT_RESET |
                      RPU_CMD_BOOT_ORIGINAL_IF_SWITCH_CLOSED | RPU_CMD_AUTODETECT_ARCHITECTURE ) ) {
    retResult |= RPU_RET_OPTION_NOT_SUPPORTED;
  }

  if (LookFor6800Activity()) {
    if (initOptions & RPU_CMD_INIT_AND_RETURN_EVEN_IF_ORIGINAL_CHOSEN) {
      retResult |= RPU_RET_ORIGINAL_CODE_REQUESTED;
      return retResult;
    } else {
      while (1);
    }
  }
#elif (RPU_OS_HARDWARE_REV==3)
  (void)creditResetSwitch;

//  if (DEBUG_MESSAGES) Serial.write("* Starting Setup for Rev 3\n");

  if (initOptions & ( RPU_CMD_BOOT_ORIGINAL_IF_CREDIT_RESET | RPU_CMD_BOOT_ORIGINAL_IF_NOT_CREDIT_RESET |
                      RPU_CMD_AUTODETECT_ARCHITECTURE ) ) {
    retResult |= RPU_RET_OPTION_NOT_SUPPORTED;
  }

  pinMode(13, INPUT);
  boolean switchStateClosed = digitalRead(13) ? false : true;
  boolean bootToOriginal = false;

  if (switchStateClosed) {
    retResult |= RPU_RET_SELECTOR_SWITCH_ON;
  }

  if (  (initOptions & RPU_CMD_BOOT_ORIGINAL) ||
        (switchStateClosed && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_SWITCH_CLOSED)) ||
        (!switchStateClosed && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_NOT_SWITCH_CLOSED)) ) {
    bootToOriginal = true;
  }

  if (bootToOriginal) {

//    if (DEBUG_MESSAGES) Serial.write("* Asked to boot to original\n");
//    if (DEBUG_MESSAGES) delay(100);

    // Let the 680X run
    pinMode(14, OUTPUT); // Halt
    digitalWrite(14, HIGH);
    OriginalCPURunning = true;
    if (initOptions & RPU_CMD_INIT_AND_RETURN_EVEN_IF_ORIGINAL_CHOSEN) {
      retResult |= RPU_RET_ORIGINAL_CODE_REQUESTED;
      return retResult;
    } else {
      while (1);
    }
  } else {
    // Switch indicates the Arduino should run, so HALT the 680X
    pinMode(14, OUTPUT); // Halt
    digitalWrite(14, LOW);
  }


#elif (RPU_OS_HARDWARE_REV==4) || (RPU_OS_HARDWARE_REV>=101)
#if (RPU_OS_HARDWARE_REV==400)
  RPU_InitBusPins();
#endif
  // put the 680X buffers into tri-state
  pinMode(RPU_BUFFER_DISABLE, OUTPUT);
  digitalWrite(RPU_BUFFER_DISABLE, 1);

  // Set /HALT low so the processor doesn't come online
  // (on some hardware, HALT & RESET are combined)
  pinMode(RPU_HALT_PIN, OUTPUT);
  digitalWrite(RPU_HALT_PIN, 0);
  pinMode(RPU_RESET_PIN, OUTPUT);
  digitalWrite(RPU_RESET_PIN, 0);

  // Set VMA, R/W to OUTPUT
  pinMode(RPU_VMA_PIN, OUTPUT);
  pinMode(RPU_RW_PIN, OUTPUT);
  RPU_SetAddressPinsDirection(RPU_PINS_OUTPUT);

#if (RPU_OS_HARDWARE_REV==102)
  if (CheckForMPUClock()) UsesM6800Processor = true;
  else UsesM6800Processor = false;
#endif

  // Set PHI2 depending on processor type
  if (UsesM6800Processor) {
    pinMode(RPU_PHI2_PIN, INPUT);
  } else {
    pinMode(RPU_PHI2_PIN, OUTPUT);
  }

  delay(1000);
  //  RPU_DataWrite(ADDRESS_SB100, 0x01);
  boolean switchStateClosed = false;
#if (RPU_OS_HARDWARE_REV==400)
  // The 400 has no selector switch: it's as if the switch were set to run RPU
  switchStateClosed = true;
  retResult |= RPU_RET_SELECTOR_SWITCH_ON;
#else
  pinMode(RPU_SWITCH_PIN, INPUT);
  if (digitalRead(RPU_SWITCH_PIN)) {
    switchStateClosed = true;
    retResult |= RPU_RET_SELECTOR_SWITCH_ON;
  }
#endif

  boolean creditResetButtonHit = false;
  if ( creditResetSwitch != 0xFF && (initOptions & (RPU_CMD_BOOT_ORIGINAL_IF_CREDIT_RESET | RPU_CMD_BOOT_ORIGINAL_IF_NOT_CREDIT_RESET))) {
    // We have to check the credit/reset button to honor the init request
    creditResetButtonHit = CheckCreditResetSwitchArch1(creditResetSwitch);
    if (creditResetButtonHit) {
      retResult |= RPU_RET_CREDIT_RESET_BUTTON_HIT;
    }
  }

  boolean bootToOriginal = false;
  if (  (initOptions & RPU_CMD_BOOT_ORIGINAL) ||
        (switchStateClosed && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_SWITCH_CLOSED)) ||
        (!switchStateClosed && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_NOT_SWITCH_CLOSED)) ||
        (creditResetButtonHit && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_CREDIT_RESET)) ||
        (!creditResetButtonHit && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_NOT_CREDIT_RESET)) ) {
    bootToOriginal = true;
  }

#if (RPU_OS_HARDWARE_REV==102)
  // We need to make sure the clock direction
  // buffers are set the correct direction
  if (UsesM6800Processor) {
    pinMode(RPU_DISABLE_PHI_FROM_MPU, OUTPUT);
    digitalWrite(RPU_DISABLE_PHI_FROM_MPU, 0);
    pinMode(RPU_DISABLE_PHI_FROM_CPU, OUTPUT);
    digitalWrite(RPU_DISABLE_PHI_FROM_CPU, 1);
    retResult |= RPU_RET_6800_DETECTED;
  } else {
    pinMode(RPU_DISABLE_PHI_FROM_MPU, OUTPUT);
    digitalWrite(RPU_DISABLE_PHI_FROM_MPU, 1);
    pinMode(RPU_DISABLE_PHI_FROM_CPU, OUTPUT);
    digitalWrite(RPU_DISABLE_PHI_FROM_CPU, 0);
    retResult |= RPU_RET_6802_OR_8_DETECTED;
  }
#endif

  if (bootToOriginal) {
    // If the options guide us to original code, boot to original
    pinMode(RPU_BUFFER_DISABLE, OUTPUT); // IRQ
    // Turn on the tri-state buffers
    digitalWrite(RPU_BUFFER_DISABLE, 0);

    pinMode(RPU_PHI2_PIN, INPUT); // CLOCK
    pinMode(RPU_VMA_PIN, INPUT); // VMA
    pinMode(RPU_RW_PIN, INPUT); // R/W

    // Set all the pins to input so they'll stay out of the way
    RPU_SetDataPinsDirection(RPU_PINS_INPUT);
    RPU_SetAddressPinsDirection(RPU_PINS_INPUT);

    // Set /HALT high
#if (RPU_OS_HARDWARE_REV==400)
    // Release by letting go: the MPU's own pull-ups bring HALT and RESET high
    pinMode(RPU_HALT_PIN, INPUT);
    pinMode(RPU_RESET_PIN, INPUT);
#else
    pinMode(RPU_HALT_PIN, OUTPUT);
    digitalWrite(RPU_HALT_PIN, 1);
    pinMode(RPU_RESET_PIN, OUTPUT);
    digitalWrite(RPU_RESET_PIN, 1);
#endif

    OriginalCPURunning = true;
    retResult |= RPU_RET_ORIGINAL_CODE_REQUESTED;
    if (!(initOptions & RPU_CMD_INIT_AND_RETURN_EVEN_IF_ORIGINAL_CHOSEN)) while (1);
    else return retResult;
  }

#endif
/*
  if (DEBUG_MESSAGES) {
    Serial.write("* About to init Arduino ports\n");
    delay(100);
  }
*/  
  SetupArduinoPorts();

  // Prep the address bus (all lines zero)
/*  
  if (DEBUG_MESSAGES) {
    Serial.write("* About to data read\n");
    delay(100);
  }
*/  
  RPU_DataRead(0);

/*
  if (DEBUG_MESSAGES) {
    Serial.write("* DataRead(0) done\n");
    delay(100);
  }
*/
  // Set up the PIAs
  InitializeU10PIA();
  InitializeU11PIA();

  // Read values from MPU dip switches
#ifdef RPU_OS_USE_DIP_SWITCHES
  ReadDipSwitches();
#endif

#if (RPU_OS_HARDWARE_REV==4) || (RPU_OS_HARDWARE_REV>100)
  pinMode(RPU_DIAGNOSTIC_PIN, INPUT);
  if (digitalRead(RPU_DIAGNOSTIC_PIN) == 1) retResult |= RPU_RET_DIAGNOSTIC_REQUESTED;
#endif

  // Reset address bus
  RPU_DataRead(0);
  RPU_ClearVariables();

/*
  if (DEBUG_MESSAGES) {
    Serial.write("* About to hook interrupts\n");
    delay(100);
  }
*/  

  RPU_HookInterrupts();
  RPU_DataRead(0);  // Reset address bus

  // Clear all possible interrupts by reading the registers
  RPU_DataRead(ADDRESS_U11_A);
  RPU_DataRead(ADDRESS_U11_B);
  RPU_DataRead(ADDRESS_U10_A);
  RPU_DataRead(ADDRESS_U10_B);
  if (initOptions & RPU_CMD_PERFORM_MPU_TEST) retResult |= RPU_TestPIAs();
  RPU_DataRead(0);  // Reset address bus

  return retResult;
}

#endif




#if (RPU_MPU_ARCHITECTURE>=10)
// RPU_MPU_ARCHITECTURE >= 10
boolean CheckSwitchStack(byte switchNum) {
  for (byte stackIndex = SwitchStackFirst; stackIndex != SwitchStackLast; stackIndex++) {
    if (stackIndex >= SWITCH_STACK_SIZE) stackIndex = 0;
    if (SwitchStack[stackIndex] == switchNum) return true;
  }
  return false;
}


volatile unsigned long LampPass = 0;
volatile byte LampStrobe = 0;
volatile byte DisplayStrobe = 0;
volatile byte InterruptPass = 0;
boolean NeedToTurnOffTriggeredSolenoids = true;
#if (RPU_OS_NUM_DIGITS==6)
byte BlankingBit[16] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x01, 0x02, 0x01, 0x02, 0x04, 0x08, 0x010, 0x20, 0x01, 0x02};
#elif (RPU_OS_NUM_DIGITS==7)
byte BlankingBit[16] = {0x01, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x02, 0x01, 0x02, 0x04, 0x08, 0x010, 0x20, 0x40};
#endif
volatile byte UpDownPassCounter = 0;

// INTERRUPT HANDLER
// RPU_MPU_ARCHITECTURE >= 10 and RPU_OS_HARDWARE_REV < 200 (and the 400-IC, which drives the PIAs itself)
#if (RPU_OS_HARDWARE_REV<200) || (RPU_OS_HARDWARE_REV==401)
ISR(TIMER1_COMPA_vect) {    //This is the interrupt request (running at 965.3 Hz)

  byte displayControlPortB = RPU_DataRead(PIA_DISPLAY_CONTROL_B);
  if (displayControlPortB & 0x80) {
    UpDownSwitch = true;
    UpDownPassCounter = 0;
    // Clear the interrupt
    RPU_DataRead(PIA_DISPLAY_PORT_B);
  } else {
    UpDownPassCounter += 1;
    if (UpDownPassCounter == 50) {
      UpDownSwitch = false;
      UpDownPassCounter = 0;
    }
  }

#if (RPU_MPU_ARCHITECTURE==15)
  // Create display data
  unsigned int digit1 = 0x0000;
  byte digit2 = 0x00;
  byte blankingBit = BlankingBit[DisplayStrobe];
  if (DisplayStrobe == 0) {
    if (DisplayBIPDigitEnable & blankingBit) digit1 = DisplayBIPDigits[0];
    if (DisplayCreditDigitEnable & blankingBit) digit2 = DisplayCreditDigits[0];
  } else if (DisplayStrobe < 8) {
    if (DisplayDigitEnable[0]&blankingBit) digit1 = FourteenSegmentASCII[DisplayText[0][DisplayStrobe - 1]];
    if (DisplayDigitEnable[2]&blankingBit) digit2 = DisplayDigits[2][DisplayStrobe - 1];
  } else if (DisplayStrobe == 8) {
    if (DisplayBIPDigitEnable & blankingBit) digit1 = DisplayBIPDigits[1];
    if (DisplayCreditDigitEnable & blankingBit) digit2 = DisplayCreditDigits[1];
  } else {
    if (DisplayDigitEnable[1]&blankingBit) digit1 = FourteenSegmentASCII[DisplayText[1][DisplayStrobe - 9]];
    if (DisplayDigitEnable[3]&blankingBit) digit2 = DisplayDigits[3][DisplayStrobe - 9];
  }
  // Show current display digit
  RPU_DataWrite(PIA_DISPLAY_PORT_A, BoardLEDs | DisplayStrobe);
  RPU_DataWrite(PIA_ALPHA_DISPLAY_PORT_A, (digit1 >> 7) & 0x7F);
  RPU_DataWrite(PIA_ALPHA_DISPLAY_PORT_B, digit1 & 0x7F);
  RPU_DataWrite(PIA_DISPLAY_PORT_B, digit2 & 0x7F);
#elif (RPU_MPU_ARCHITECTURE==13)
  // Create display data
  byte digit1 = 0x0F, digit2 = 0x0F;
  byte blankingBit = BlankingBit[DisplayStrobe];
  boolean comma12 = false, comma34 = false;

  if (DisplayStrobe == 0) {
    if (DisplayBIPDigitEnable & blankingBit) digit1 = DisplayBIPDigits[0];
    if (DisplayCreditDigitEnable & blankingBit) digit2 = DisplayCreditDigits[0];
  } else if (DisplayStrobe < 8) {
    if (DisplayDigitEnable[0]&blankingBit) digit1 = DisplayDigits[0][DisplayStrobe - 1];
    if (DisplayDigitEnable[2]&blankingBit) digit2 = DisplayDigits[2][DisplayStrobe - 1];

    if (DisplayStrobe == 1) {
      if (DisplayCommas & 0x02) comma12 = true;
      if (DisplayCommas & 0x20) comma34 = true;
    } else if (DisplayStrobe == 4) {
      if (DisplayCommas & 0x01) comma12 = true;
      if (DisplayCommas & 0x10) comma34 = true;
    }

  } else if (DisplayStrobe == 8) {
    if (DisplayBIPDigitEnable & blankingBit) digit1 = DisplayBIPDigits[1];
    if (DisplayCreditDigitEnable & blankingBit) digit2 = DisplayCreditDigits[1];
  } else {
    if (DisplayDigitEnable[1]&blankingBit) digit1 = DisplayDigits[1][DisplayStrobe - 9];
    if (DisplayDigitEnable[3]&blankingBit) digit2 = DisplayDigits[3][DisplayStrobe - 9];

    if (DisplayStrobe == 9) {
      if (DisplayCommas & 0x08) comma12 = true;
      if (DisplayCommas & 0x80) comma34 = true;
    } else if (DisplayStrobe == 12) {
      if (DisplayCommas & 0x04) comma12 = true;
      if (DisplayCommas & 0x40) comma34 = true;
    }

  }
  // Show current display digit
  RPU_DataWrite(PIA_DISPLAY_PORT_A, BoardLEDs | DisplayStrobe);
  RPU_DataWrite(PIA_DISPLAY_PORT_B, digit1 * 16 | (digit2 & 0x0F));

  // show commas
  byte commaByte = RPU_DataRead(PIA_SOUND_COMMA_PORT_B) & 0x3F;
  if (comma12) commaByte |= 0x80;
  if (comma34) commaByte |= 0x40;
  RPU_DataWrite(PIA_SOUND_COMMA_PORT_B, commaByte);

#else
  // Create display data
  byte digit1 = 0x0F, digit2 = 0x0F;
  byte blankingBit = BlankingBit[DisplayStrobe];
  if (DisplayStrobe < 6) {
    if (DisplayDigitEnable[0]&blankingBit) digit1 = DisplayDigits[0][DisplayStrobe];
    if (DisplayDigitEnable[2]&blankingBit) digit2 = DisplayDigits[2][DisplayStrobe];
  } else if (DisplayStrobe < 8) {
    if (DisplayBIPDigitEnable & blankingBit) digit1 = DisplayBIPDigits[DisplayStrobe - 6];
  } else if (DisplayStrobe < 14) {
    if (DisplayDigitEnable[1]&blankingBit) digit1 = DisplayDigits[1][DisplayStrobe - 8];
    if (DisplayDigitEnable[3]&blankingBit) digit2 = DisplayDigits[3][DisplayStrobe - 8];
  } else {
    if (DisplayCreditDigitEnable & blankingBit) digit1 = DisplayCreditDigits[DisplayStrobe - 14];
  }
  // Show current display digit
  //  if (RPU_DataRead(PIA_DISPLAY_CONTROL_B) & 0x80) SawInterruptOnDisplayPortB1 = true;
  RPU_DataWrite(PIA_DISPLAY_PORT_A, /*BoardLEDs | */DisplayStrobe);
  RPU_DataWrite(PIA_DISPLAY_PORT_B, 0xFF);
  RPU_DataWrite(PIA_DISPLAY_PORT_B, digit1 * 16 | (digit2 & 0x0F));

#endif

  DisplayStrobe += 1;
  if (DisplayStrobe >= 16) DisplayStrobe = 0;

  if (InterruptPass == 0) {

    // Show lamps
    byte curLampByte = LampStates[LampStrobe];
    if (LampPass % DimDivisor1) curLampByte |= LampDim1[LampStrobe];
    if (LampPass % DimDivisor2) curLampByte |= LampDim2[LampStrobe];

#if defined(RPU_OS_USE_LAMP_OVERLAYS)
    if (UseLampsOffOverlay) curLampByte |= LampsOffOverlay[LampStrobe];
    if (UseLampsOnOverlay) curLampByte &= LampsOnOverlay[LampStrobe];
#endif
    
    RPU_DataWrite(PIA_LAMPS_PORT_B, 0x01 << (LampStrobe));
    RPU_DataWrite(PIA_LAMPS_PORT_A, curLampByte);

    LampStrobe += 1;
    if ((LampStrobe) >= RPU_NUM_LAMP_BANKS) {
      LampStrobe = 0;
      LampPass += 1;
    }

    // Check coin door switches
    byte displayControlPortA = RPU_DataRead(PIA_DISPLAY_CONTROL_A);
    if (displayControlPortA & 0x80) {
      // If the diagnostic switch isn't on the stack already, put it there
      if (!CheckSwitchStack(SW_SELF_TEST_SWITCH)) PushToSwitchStack(SW_SELF_TEST_SWITCH);
      // Clear the interrupt
      RPU_DataRead(PIA_DISPLAY_PORT_A);
    }

    // Check switches
    byte switchColStrobe = 1;
    for (byte switchCol = 0; switchCol < 8; switchCol++) {
      // Cycle the debouncing variables
      SwitchesMinus2[switchCol] = SwitchesMinus1[switchCol];
      SwitchesMinus1[switchCol] = SwitchesNow[switchCol];
      // Turn on the strobe
      RPU_DataWrite(PIA_SWITCH_PORT_B, switchColStrobe);
      // Hold it up for 30 us
      delayMicroseconds(12);
      // Read switch input
      SwitchesNow[switchCol] = RPU_DataRead(PIA_SWITCH_PORT_A);
      switchColStrobe *= 2;
    }
    RPU_DataWrite(PIA_SWITCH_PORT_B, 0);

    // If there are any closures, add them to the switch stack
    for (byte switchCol = 0; switchCol < NUM_SWITCH_BYTES; switchCol++) {
      byte validClosures = (SwitchesNow[switchCol] & SwitchesMinus1[switchCol]) & ~SwitchesMinus2[switchCol];
      // If there is a valid switch closure (off, on, on)
      if (validClosures) {
        // Loop on bits of switch byte
        for (byte bitCount = 0; bitCount < 8; bitCount++) {
          // If this switch bit is closed
          if (validClosures & 0x01) {
            byte validSwitchNum = switchCol * 8 + bitCount;
            PushToSwitchStack(validSwitchNum);
          }
          validClosures = validClosures >> 1;
        }
      }
    }

  } else {
    // See if any solenoids need to be switched
    byte solenoidOn = PullFirstFromSolenoidStack();
    byte portA = ContinuousSolenoidBits & 0xFF;
    byte portB = ContinuousSolenoidBits / 256;
    if (solenoidOn != SOLENOID_STACK_EMPTY) {
      if (solenoidOn < 16) {
        unsigned short newSolenoidBytes = (1 << solenoidOn);
        portA |= (newSolenoidBytes & 0xFF);
        portB |= (newSolenoidBytes / 256);
        if (NeedToTurnOffTriggeredSolenoids) {
          RPU_DataWrite(PIA_LAMPS_CONTROL_B, 0x3C);
          RPU_DataWrite(PIA_LAMPS_CONTROL_A, 0x3C);
          RPU_DataWrite(PIA_SWITCH_CONTROL_B, 0x3C);
          RPU_DataWrite(PIA_SWITCH_CONTROL_A, 0x3C);
          RPU_DataWrite(PIA_SOLENOID_CONTROL_A, 0x3C);
          RPU_DataWrite(PIA_DISPLAY_CONTROL_B, 0x3D);
          NeedToTurnOffTriggeredSolenoids = false;
        }
      } else {
        if (solenoidOn == 16) RPU_DataWrite(PIA_LAMPS_CONTROL_B, 0x34);
        if (solenoidOn == 17) RPU_DataWrite(PIA_LAMPS_CONTROL_A, 0x34);
        if (solenoidOn == 18) RPU_DataWrite(PIA_SWITCH_CONTROL_B, 0x34);
        if (solenoidOn == 19) RPU_DataWrite(PIA_SWITCH_CONTROL_A, 0x34);
        if (solenoidOn == 20) RPU_DataWrite(PIA_SOLENOID_CONTROL_A, 0x34);
        if (solenoidOn == 21) RPU_DataWrite(PIA_DISPLAY_CONTROL_B, 0x35);
        NeedToTurnOffTriggeredSolenoids = true;
      }
    } else if (NeedToTurnOffTriggeredSolenoids) {
      NeedToTurnOffTriggeredSolenoids = false;
      RPU_DataWrite(PIA_LAMPS_CONTROL_B, 0x3C);
      RPU_DataWrite(PIA_LAMPS_CONTROL_A, 0x3C);
      RPU_DataWrite(PIA_SWITCH_CONTROL_B, 0x3C);
      RPU_DataWrite(PIA_SWITCH_CONTROL_A, 0x3C);
      RPU_DataWrite(PIA_SOLENOID_CONTROL_A, 0x3C);
      RPU_DataWrite(PIA_DISPLAY_CONTROL_B, 0x3D);
    }


#if defined(RPU_OS_USE_WTYPE_1_SOUND)
    // See if any sounds need to be added
    // (these are handled through solenoid lines)
    unsigned short soundOn = PullFirstFromSoundStack();
    if (soundOn != SOUND_STACK_EMPTY) {
      portA |= (soundOn & 0xFF);
      portB |= (soundOn / 256);
    }
#elif defined(RPU_OS_USE_WTYPE_2_SOUND)
    unsigned short soundOn = PullFirstFromSoundStack();
    if (soundOn != SOUND_STACK_EMPTY) {
      RPU_DataWrite(PIA_SOUND_COMMA_PORT_A, (~soundOn) & 0x7F);
    } else {
      RPU_DataWrite(PIA_SOUND_COMMA_PORT_A, 0x7F);
    }
#endif

    RPU_DataWrite(PIA_SOLENOID_PORT_A, portA);
#if (RPU_MPU_ARCHITECTURE==15)
    RPU_DataWrite(PIA_SOLENOID_11_PORT_B, portB);
#else
    RPU_DataWrite(PIA_SOLENOID_PORT_B, portB);
#endif
  }

  //  RPU_DataWrite(PIA_SOLENOID_11_PORT_B, InterruptPass);
  InterruptPass ^= 1;

}
#endif

// RPU_MPU_ARCHITECTURE >= 10
// This is for Arch >= 10
#if (RPU_OS_HARDWARE_REV!=401)   // Rev 401: RPU400.h
void RPU_SetupInterrupt() {
  cli();
  //set timer1 interrupt at 1Hz
  TCCR1A = 0;// set entire TCCR1A register to 0
  TCCR1B = 0;// same for TCCR1B
  TCNT1  = 0;//initialize counter value to 0
  // set compare match register for selected increment
  // OCR1A = 30000; // very slow test value
  OCR1A = INTERRUPT_OCR1A_COUNTER;
  // turn on CTC mode
  TCCR1B |= (1 << WGM12);
  // Set CS10 and CS12 bits for 1024 prescaler
  TCCR1B |= (0 << CS12) | (0 << CS11) | (1 << CS10);
  // enable timer compare interrupt
  TIMSK1 |= (1 << OCIE1A);
  sei();
}
#endif


boolean RPU_DiagnosticModeRequested() {
  boolean bootToDiagnostics = false;
#if (RPU_OS_HARDWARE_REV==4) || (RPU_OS_HARDWARE_REV>100)
  pinMode(RPU_DIAGNOSTIC_PIN, INPUT);
  if (digitalRead(RPU_DIAGNOSTIC_PIN) == 1) bootToDiagnostics = true;
#endif

  return bootToDiagnostics;
}

// RPU_MPU_ARCHITECTURE >= 10
boolean CheckCreditResetSwitchArch10(byte creditResetButton) {
  byte strobeLine = 0x01 << (creditResetButton / 8);
  byte returnLine = 0x01 << (creditResetButton % 8);

  RPU_DataWrite(PIA_SWITCH_CONTROL_A, 0x38);
  RPU_DataWrite(PIA_SWITCH_PORT_A, 0x00);
  RPU_DataWrite(PIA_SWITCH_CONTROL_A, 0x3C);

  RPU_DataWrite(PIA_SWITCH_CONTROL_B, 0x38);
  RPU_DataWrite(PIA_SWITCH_PORT_B, 0xFF);
  RPU_DataWrite(PIA_SWITCH_CONTROL_B, 0x3C);
  RPU_DataWrite(PIA_SWITCH_PORT_B, 0x00);

  RPU_DataWrite(PIA_SWITCH_PORT_B, strobeLine);
  // Hold it up for 30 us
  delayMicroseconds(12);

  // Read switch input
  byte switchValues = RPU_DataRead(PIA_SWITCH_PORT_A);
/*  
  if (DEBUG_MESSAGES) {
    char buf[128];
    sprintf(buf, "* switch return = 0x%02X\n", switchValues);
    Serial.write(buf);
  }
*/  
  RPU_DataWrite(PIA_SWITCH_PORT_B, 0);

  if (switchValues & returnLine) return true;
  return false;
}

/*****************************************************
 * 
 * 
 *   Initialization for Architecture 10 or greater
 *
 *
 *******************************************************/

// RPU_MPU_ARCHITECTURE >= 10
unsigned long RPU_InitializeMPUArch10(unsigned long initOptions, byte creditResetSwitch) {
  unsigned long retResult = RPU_RET_NO_ERRORS;

//  if (DEBUG_MESSAGES) Serial.write("* Init start\n");

  // put the 680X buffers into tri-state
  pinMode(RPU_BUFFER_DISABLE, OUTPUT);
  digitalWrite(RPU_BUFFER_DISABLE, 1);

  // Set /HALT low so the processor doesn't come online
  // (on some hardware, HALT & RESET are combined)
  pinMode(RPU_HALT_PIN, OUTPUT);
  digitalWrite(RPU_HALT_PIN, 0);
  pinMode(RPU_RESET_PIN, OUTPUT);
  digitalWrite(RPU_RESET_PIN, 0);
  pinMode(RPU_BA_PIN, OUTPUT);
  digitalWrite(RPU_BA_PIN, 0);

#if (RPU_OS_HARDWARE_REV==401)
  // The RP2350 keeps "EEPROM" in flash (see Rev 400), and the bus starts from the MPU's reset
  if (EEPROM.length() == 0) EEPROM.begin(4096);
  RPU_InitBusPins();
  RPU_WaitForMPUReset();
#endif

  // Determine if we can detect a
  // 6800 or 6802/8 and possibly override
  // value for UsesM6800Processor
#if (RPU_OS_HARDWARE_REV==102) || (RPU_OS_HARDWARE_REV==401)
  if (CheckForMPUClock()) UsesM6800Processor = true;
  else UsesM6800Processor = false;
#endif

  // Set VMA, R/W, and PHI2 to OUTPUT
  pinMode(RPU_VMA_PIN, OUTPUT);
  pinMode(RPU_RW_PIN, OUTPUT);
  if (!UsesM6800Processor) {
    pinMode(RPU_PHI2_PIN, OUTPUT);
//    if (DEBUG_MESSAGES) Serial.write("* compiled for 6802 or 6808\n");
  } else {
    pinMode(RPU_PHI2_PIN, INPUT);
//    if (DEBUG_MESSAGES) Serial.write("* compiled for 6800\n");
  }
  // Make sure PIA IV (solenoid) CB2 is off so that solenoids are off
  RPU_SetAddressPinsDirection(RPU_PINS_OUTPUT);
  RPU_DataWrite(PIA_SOLENOID_CONTROL_B, 0x30);
  GameOverLine = true;

  delay(1000);
  boolean switchStateClosed = false;
#if (RPU_OS_HARDWARE_REV==400) || (RPU_OS_HARDWARE_REV==401)
  // The 400 has no selector switch: it's as if the switch were set to run RPU
  switchStateClosed = true;
  retResult |= RPU_RET_SELECTOR_SWITCH_ON;
#else
  pinMode(RPU_SWITCH_PIN, INPUT);
  if (digitalRead(RPU_SWITCH_PIN)) {
    switchStateClosed = true;
    retResult |= RPU_RET_SELECTOR_SWITCH_ON;
  }
#endif

  boolean creditResetButtonHit = false;
  if ( creditResetSwitch != 0xFF && (initOptions & (RPU_CMD_BOOT_ORIGINAL_IF_CREDIT_RESET | RPU_CMD_BOOT_ORIGINAL_IF_NOT_CREDIT_RESET))) {
    // We have to check the credit/reset button to honor the init request
    creditResetButtonHit = CheckCreditResetSwitchArch10(creditResetSwitch);
    if (creditResetButtonHit) {
      retResult |= RPU_RET_CREDIT_RESET_BUTTON_HIT;
    }
  }

  boolean bootToOriginal = false;

  if (  (initOptions & RPU_CMD_BOOT_ORIGINAL) ||
        (switchStateClosed && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_SWITCH_CLOSED))  ||
        (!switchStateClosed && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_NOT_SWITCH_CLOSED))  ||
        (creditResetButtonHit && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_CREDIT_RESET))  ||
        (!creditResetButtonHit && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_NOT_CREDIT_RESET)) ) {
/*
    if (DEBUG_MESSAGES) {
      char buf[128];
      sprintf(buf, "* Booting to original (switch=%d, CR=%d)\n", switchStateClosed, creditResetButtonHit);
      Serial.write(buf);
    }
*/    
    bootToOriginal = true;
  }
#if (RPU_OS_HARDWARE_REV==401)
  // The 400-IC takes the CPU's place, so there's no original game to hand over to: the original needs
  // the CPU back in the socket. Run RPU whatever was asked.
  bootToOriginal = false;
#endif

  if (bootToOriginal) {
    // If the switch is off, allow 6808 to boot
    pinMode(RPU_BUFFER_DISABLE, OUTPUT);
    // Turn on the tri-state buffers
    digitalWrite(RPU_BUFFER_DISABLE, 0);

    pinMode(RPU_PHI2_PIN, INPUT); // CLOCK
    pinMode(RPU_VMA_PIN, INPUT); // VMA
    pinMode(RPU_RW_PIN, INPUT); // R/W
    pinMode(RPU_BA_PIN, INPUT);

#if (RPU_OS_HARDWARE_REV==102)
    // We need to make sure the clock direction
    // buffers are set the correct direction
    if (UsesM6800Processor) {
      pinMode(RPU_DISABLE_PHI_FROM_MPU, OUTPUT);
      digitalWrite(RPU_DISABLE_PHI_FROM_MPU, 0);
      pinMode(RPU_DISABLE_PHI_FROM_CPU, OUTPUT);
      digitalWrite(RPU_DISABLE_PHI_FROM_CPU, 1);
      retResult |= RPU_RET_6800_DETECTED;
    } else {
      pinMode(RPU_DISABLE_PHI_FROM_MPU, OUTPUT);
      digitalWrite(RPU_DISABLE_PHI_FROM_MPU, 1);
      pinMode(RPU_DISABLE_PHI_FROM_CPU, OUTPUT);
      digitalWrite(RPU_DISABLE_PHI_FROM_CPU, 0);
      retResult |= RPU_RET_6802_OR_8_DETECTED;
    }
#endif

    // Set all the pins to input so they'll stay out of the way
    RPU_SetDataPinsDirection(RPU_PINS_INPUT);
    RPU_SetAddressPinsDirection(RPU_PINS_INPUT);

    // Set /HALT high
#if (RPU_OS_HARDWARE_REV==400)
    // Release by letting go: the MPU's own pull-ups bring HALT and RESET high
    pinMode(RPU_HALT_PIN, INPUT);
    pinMode(RPU_RESET_PIN, INPUT);
#else
    pinMode(RPU_HALT_PIN, OUTPUT);
    digitalWrite(RPU_HALT_PIN, 1);
    pinMode(RPU_RESET_PIN, OUTPUT);
    digitalWrite(RPU_RESET_PIN, 1);
#endif

    OriginalCPURunning = true;
    if (initOptions & RPU_CMD_INIT_AND_RETURN_EVEN_IF_ORIGINAL_CHOSEN) {
      retResult |= RPU_RET_ORIGINAL_CODE_REQUESTED;
      return retResult;
    } else {
      while (1);
    }
  }

#if (RPU_OS_HARDWARE_REV>100)
  pinMode(RPU_DIAGNOSTIC_PIN, INPUT);
  if (digitalRead(RPU_DIAGNOSTIC_PIN) == 1) retResult |= RPU_RET_DIAGNOSTIC_REQUESTED;
#endif

  RPU_ClearVariables();
  RPU_SetAddressPinsDirection(RPU_PINS_OUTPUT);
  RPU_InitializePIAs();
  if (initOptions & RPU_CMD_PERFORM_MPU_TEST) {
//    if (DEBUG_MESSAGES) Serial.write("* Going to test PIAs\n");
    retResult |= RPU_TestPIAs();
  } else {
//    if (DEBUG_MESSAGES) Serial.write("* Not asked to test PIAs\n");
  }
  RPU_SetupInterrupt();

  return retResult;
}

#if (RPU_OS_HARDWARE_REV==200)

#define LISY_CMD_RESET                            0x64
#define LISY_CMD_GET_CONNECTED_HW                 0x00
#define LISY_CMD_GET_FIRMWARE_VER                 0x01
#define LISY_CMD_GET_API_VER                      0x02
#define LISY_CMD_GET_SIMPLE_LAMP_COUNT            0x03
#define LISY_CMD_GET_SOLENOID_COUNT               0x04
#define LISY_CMD_GET_SOUND_COUNT                  0x05
#define LISY_CMD_GET_SEGMENT_DISPLAY_COUNT        0x06
#define LISY_CMD_GET_SEGMENT_DISPLAY_DETAILS      0x07
#define LISY_CMD_GET_GAME_INFO                    0x08
#define LISY_CMD_GET_SWITCH_COUNT                 0x09
#define LISY_CMD_SET_SIMPLE_LAMP_ON               0x0B
#define LISY_CMD_SET_SIMPLE_LAMP_OFF              0x0C
#define LISY_CMD_ENABLE_SOLENOID_FULL_POWER       0x15
#define LISY_CMD_DISABLE_SOLENOID                 0x16
#define LISY_CMD_PULSE_SOLENOID                   0x17
#define LISY_CMD_SET_SOLENOID_PULSE_TIME          0x18
#define LISY_CMD_SET_SEGMENT_DISPLAY              0x1E
#define LISY_CMD_GET_STATUS_OF_SWITCH             0x28
#define LISY_CMD_GET_CHANGED_SWITCHES             0x29
#define LISY_CMD_PLAY_SOUND                       0x32
#define LISY_CMD_SET_SOUND_VOLUME                 0x36
#define LISY_CMD_PET_WATCHDOG                     0x65

#define LISY_RESPONSE_IDLE                        0x00
#define LISY_RESPONSE_SWITCHES                    0x01
#define LISY_RESPONSE_WATCHDOG                    0x02

#define LISY_GAME_OVER_SOLENOID                   23

#define LISY_EXPECT_QUEUE_SIZE 16

struct LISYExpectation {
  byte ResponseType;
  unsigned long SendTime;
};

struct LISYExpectation LISYExpectQueue[LISY_EXPECT_QUEUE_SIZE];
byte LISYExpectHead = 0;
byte LISYExpectTail = 0;
unsigned long LISYLastTimeSoundSent = 0;

// Push an expected response type and timestamp onto the queue
void RPU_LISYPushExpectation(byte responseType, unsigned long currentTime) {
  byte nextHead = (LISYExpectHead + 1) % LISY_EXPECT_QUEUE_SIZE;
  if (nextHead != LISYExpectTail) { // Prevent overflow
    LISYExpectQueue[LISYExpectHead].ResponseType = responseType;
    LISYExpectQueue[LISYExpectHead].SendTime = currentTime;
    LISYExpectHead = nextHead;
  }
}

// Pop the oldest expected response type
byte RPU_LISYPopExpectation() {
  if (LISYExpectHead == LISYExpectTail) return LISY_RESPONSE_IDLE; // Queue empty
  byte expected = LISYExpectQueue[LISYExpectTail].ResponseType;
  LISYExpectTail = (LISYExpectTail + 1) % LISY_EXPECT_QUEUE_SIZE;
  return expected;
}



boolean RPU_LISYRequestValue(byte command, byte &value) {
  // Flush the RX buffer to ensure we only read the response to this specific command
  while (LISYOutputSerial.available() > 0) {
    LISYOutputSerial.read();
  }

  // Send the single-byte request
  LISYOutputSerial.write(command);

  unsigned long startTime = millis();
  
  // Block for up to 20ms waiting for the 1-byte reply
  while (millis() - startTime < 20) {
    if (LISYOutputSerial.available() > 0) {
      value = LISYOutputSerial.read();
      return true; // Success, exit early
    }
  }
  
  return false;
}


boolean RPU_LISYRequestString(byte command, char *value, int maxLength) {
  // Flush the RX buffer
  while (LISYOutputSerial.available() > 0) {
    LISYOutputSerial.read();
  }

  // Send the single-byte request
  LISYOutputSerial.write(command);

  unsigned long startTime = millis();
  int currentIndex = 0;

  // Block for up to 50ms waiting for the complete string
  while (millis() - startTime < 50) {
    if (LISYOutputSerial.available() > 0) {
      char c = (char)LISYOutputSerial.read();
      
      // Prevent buffer overflow, leaving room for a forced null terminator
      if (currentIndex < maxLength - 1) {
        value[currentIndex++] = c;
        
        // Check if we hit the end of the string
        if (c == '\0') {
          return true;
        }
      } else {
        // We hit the maximum length without seeing a null terminator
        value[maxLength - 1] = '\0';
        return false;
      }
    }
  }
  
  // Timeout reached before finishing the string
  if (maxLength > 0) {
    value[0] = '\0'; // Safely empty the string on failure
  }
  return false;
}


// RPU_MPU_ARCHITCTURE < 15
void RPU_LISYSendScore(byte displayNumber, byte numDigits) {

#if (RPU_MPU_ARCHITECTURE>=13)
  // The score could have commas
  if (displayNumber<4) {
    // The score is just BCD
    noInterrupts();
    LISYOutputSerial.write(LISY_CMD_SET_SEGMENT_DISPLAY+displayNumber);
    LISYOutputSerial.write(numDigits);
    byte blankMask = 0x01;
    for (byte digit=0; digit<numDigits; digit++) {
      byte outputDigit = 0x0F;
      if (DisplayDigitEnable[displayNumber]&blankMask) outputDigit = DisplayDigits[displayNumber][digit];
      byte commaBit = 0x01 << (2 * displayNumber);
      if (digit==3 && (DisplayCommas&commaBit)) outputDigit |= 0x80;
      if (digit==0 && (DisplayCommas&(commaBit*2))) outputDigit |= 0x80;
      LISYOutputSerial.write(outputDigit);
      blankMask *= 2;
    }
    interrupts();
  } else if (displayNumber==4) {
    noInterrupts();

    LISYOutputSerial.write(LISY_CMD_SET_SEGMENT_DISPLAY+displayNumber);
    LISYOutputSerial.write(numDigits);
    byte blankMask = 0x01;
    for (byte digit=0; digit<numDigits; digit++) {
      if (DisplayCreditDigitEnable&blankMask) LISYOutputSerial.write(DisplayCreditDigits[digit]);
      else LISYOutputSerial.write(0x0F); // display a blank

      blankMask *= 2;
    }
    interrupts();
  } else if (displayNumber==5) {
    noInterrupts();
    LISYOutputSerial.write(LISY_CMD_SET_SEGMENT_DISPLAY+displayNumber);
    LISYOutputSerial.write(numDigits);
    byte blankMask = 0x01;
    for (byte digit=0; digit<numDigits; digit++) {
      if (DisplayBIPDigitEnable&blankMask) LISYOutputSerial.write(DisplayBIPDigits[digit]);
      else LISYOutputSerial.write(0x0F); // display a blank

      blankMask *= 2;
    }
    interrupts();
  }  
#else
  if (displayNumber<4) {
    // The score is just BCD
    noInterrupts();
    LISYOutputSerial.write(LISY_CMD_SET_SEGMENT_DISPLAY+displayNumber);
    LISYOutputSerial.write(numDigits);
    byte blankMask = 0x01;
    for (byte digit=0; digit<numDigits; digit++) {
      if (DisplayDigitEnable[displayNumber]&blankMask) LISYOutputSerial.write(DisplayDigits[displayNumber][digit]);
      else LISYOutputSerial.write(0x0F); // display a blank

      blankMask *= 2;
    }
    interrupts();
  } else if (displayNumber==4) {
    noInterrupts();
    LISYOutputSerial.write(LISY_CMD_SET_SEGMENT_DISPLAY+displayNumber);
    LISYOutputSerial.write(numDigits);
    byte blankMask = 0x01;
    for (byte digit=0; digit<numDigits; digit++) {
      if (DisplayCreditDigitEnable&blankMask) LISYOutputSerial.write(DisplayCreditDigits[digit]);
      else LISYOutputSerial.write(0x0F); // display a blank

      blankMask *= 2;
    }
    interrupts();
  } else if (displayNumber==5) {
    noInterrupts();
    LISYOutputSerial.write(LISY_CMD_SET_SEGMENT_DISPLAY+displayNumber);
    LISYOutputSerial.write(numDigits);
    byte blankMask = 0x01;
    for (byte digit=0; digit<numDigits; digit++) {
      if (DisplayBIPDigitEnable&blankMask) LISYOutputSerial.write(DisplayBIPDigits[digit]);
      else LISYOutputSerial.write(0x0F); // display a blank

      blankMask *= 2;
    }
    interrupts();
  }
#endif

}


void RPU_LISYSetSolenoidPulsetime(byte solNum, byte pulseTime) {
  noInterrupts();
  LISYOutputSerial.write(LISY_CMD_SET_SOLENOID_PULSE_TIME);
  LISYOutputSerial.write(solNum);
  LISYOutputSerial.write(pulseTime);
  interrupts();
}

void RPU_SetSolenoidDefaultPulse(byte solenoidNumber, byte pulseTimeMS) {
  RPU_LISYSetSolenoidPulsetime(solenoidNumber, pulseTimeMS);
}

volatile byte LISYMessageError = 0;

void RPU_LISYSetSimpleLampState(byte lampNum, byte lampOn) {
  if (lampOn) {
    if (LISYOutputSerial.write(LISY_CMD_SET_SIMPLE_LAMP_ON)==0) LISYMessageError += 1;
  } else {
    if (LISYOutputSerial.write(LISY_CMD_SET_SIMPLE_LAMP_OFF)==0) LISYMessageError += 1;
  }
  if (LISYOutputSerial.write(lampNum)==0) LISYMessageError += 1;
}

void RPU_LISYSendSolenoidPulse(byte solNum) {
  if (LISYOutputSerial.write(LISY_CMD_PULSE_SOLENOID)==0) LISYMessageError += 1;
  if (LISYOutputSerial.write(solNum)==0) LISYMessageError += 1;
}


void RPU_LISYSetSolenoid(boolean solOn, byte solNum) {
  noInterrupts();
  if (solOn) {
    LISYOutputSerial.write(LISY_CMD_ENABLE_SOLENOID_FULL_POWER);
    LISYOutputSerial.write(solNum);
  } else {
    LISYOutputSerial.write(LISY_CMD_DISABLE_SOLENOID);
    LISYOutputSerial.write(solNum);
  }
  interrupts();
}

void RPU_LISYSendSoundClearCommand() {
  noInterrupts();
  LISYOutputSerial.write(LISY_CMD_PLAY_SOUND);
  LISYOutputSerial.write(1); // track 1
  LISYOutputSerial.write(0); // Clear sound lines
  LISYLastTimeSoundSent = 0;
  interrupts();  
}

void RPU_LISYSendSoundCommand(byte soundNum) {
  if (soundNum>=LISYNumSounds) return;
  if (LISYLastTimeSoundSent) RPU_LISYSendSoundClearCommand();
  noInterrupts();
  LISYOutputSerial.write(LISY_CMD_PLAY_SOUND);
  LISYOutputSerial.write(1); // track 1
  LISYOutputSerial.write(soundNum); // sound to play on track 1
  LISYLastTimeSoundSent = millis();
  interrupts();  
}

volatile byte CurrentLampByte = 0;
// Rev 200 ISR for passing commands to LISY
ISR(TIMER1_COMPA_vect) {    //This is the interrupt request (running at 965.3 Hz)

  byte curLampState = LampStates[CurrentLampByte];
#if defined(RPU_OS_USE_LAMP_OVERLAYS)
  if (UseLampsOffOverlay) curLampState |= LampsOffOverlay[CurrentLampByte];
  if (UseLampsOnOverlay) curLampState &= LampsOnOverlay[CurrentLampByte];
#endif

  byte changedLamps = OldLampStates[CurrentLampByte] ^ curLampState;
  if (changedLamps) {
    byte curLampBit = 0x01;
    for (byte curBit = 0; curBit < 8; curBit++) {
      if (changedLamps & curLampBit) {
        byte lampNum = curBit + CurrentLampByte*8;
        RPU_LISYSetSimpleLampState(lampNum, (curLampState&curLampBit) ? false : true);
      }
      curLampBit *= 2;
    }
    OldLampStates[CurrentLampByte] = curLampState;
  }
  CurrentLampByte += 1;
  if (CurrentLampByte>=RPU_NUM_LAMP_BANKS) {
    CurrentLampByte = 0;
  }

  byte solenoidOn = PullFirstFromSolenoidStack();
  if (solenoidOn!=SOLENOID_STACK_EMPTY) {
    RPU_LISYSendSolenoidPulse(solenoidOn);
  }

}

void RPU_LISYFlushBuffer() {
  while (LISYOutputSerial.available()) LISYOutputSerial.read();
}

boolean RPU_LISYResetAndGetConnectedHardware(unsigned long numTicksToWait) {
  LISYOutputSerial.write(LISY_CMD_RESET);
  LISYOutputSerial.write(LISY_CMD_GET_CONNECTED_HW);

  unsigned long startTime = millis();
  boolean resetAckSeen = false;
  boolean hwStrSeen = false;
  uint8_t dat;
  while (millis()<(startTime+numTicksToWait)) {
    if (LISYOutputSerial.available() > 0) {
      dat = LISYOutputSerial.read();
      if (!resetAckSeen) {
        resetAckSeen = true;
      } else {
        if (dat==0) hwStrSeen = true;
      }
    }
  }

  // flush the buffer, just in case
  RPU_LISYFlushBuffer();

  return hwStrSeen;
}

void RPU_LISYGetFirmwareVersion() {
  RPU_LISYRequestString(LISY_CMD_GET_FIRMWARE_VER, LISYFirmwareVersion, 32);
}

void RPU_LISYGetAPIVersion() {
  RPU_LISYRequestString(LISY_CMD_GET_API_VER, LISYAPIVersion, 32);
}

void RPU_LISYGetSimpleLamps() {
  if (!RPU_LISYRequestValue(LISY_CMD_GET_SIMPLE_LAMP_COUNT, LISYNumSimpleLamps)) {
    LISYNumSimpleLamps = 64;
  }
}

void RPU_LISYGetNumSwitches() {
  if (!RPU_LISYRequestValue(LISY_CMD_GET_SWITCH_COUNT, LISYNumSwitches)) {
    LISYNumSwitches = 64;
  }
}


void RPU_LISYSetSoundVolume(byte newVolume) {
  if (newVolume>100) newVolume = 100;
    LISYOutputSerial.write(LISY_CMD_SET_SOUND_VOLUME);
    LISYOutputSerial.write(1);
    LISYOutputSerial.write(newVolume);
}


void RPU_LISYGetSoundCount() {
  if (!RPU_LISYRequestValue(LISY_CMD_GET_SOUND_COUNT, LISYNumSounds)) {
    LISYNumSounds = 32;
  }
}


void RPU_LISYSendGameOverState(boolean gameOver) {
  noInterrupts();
  if (!gameOver) {
    LISYOutputSerial.write(LISY_CMD_ENABLE_SOLENOID_FULL_POWER);
    LISYOutputSerial.write(LISY_GAME_OVER_SOLENOID);
  } else {
    LISYOutputSerial.write(LISY_CMD_DISABLE_SOLENOID);
    LISYOutputSerial.write(LISY_GAME_OVER_SOLENOID);
  }
  interrupts();
}



void RPU_LISYReadAllSwitches() {
  // Clear any lingering bytes in the RX buffer before starting
  while (LISYOutputSerial.available() > 0) {
    LISYOutputSerial.read();
  }

  for (byte switchId = 0; switchId < LISYNumSwitches; switchId++) {
    bool success = false;
    byte retries = 3; // Failsafe to prevent an infinite hang on a dead bus

    while (!success && retries > 0) {
      // Send the two-byte command
      LISYOutputSerial.write(LISY_CMD_GET_STATUS_OF_SWITCH);
      LISYOutputSerial.write(switchId);

      unsigned long startTime = millis();
      
      // Block for up to 10ms waiting for the 1-byte reply
      while (millis() - startTime < 10) {
        if (LISYOutputSerial.available() > 0) {
          byte response = LISYOutputSerial.read();
          
          // 0=Off, 1=On, 2=Not existing
          if (response == 1) {
            LISYSwitchStates[switchId] = 1;
          } else {
            LISYSwitchStates[switchId] = 0;
          }
          
          success = true;
          break; // Exit the 10ms wait loop
        }
      }
      
      if (!success) {
        retries--;
      }
    }
  }
}


void RPU_LISYProcessIncoming(unsigned long currentTime) {
  // 1. Prune dead expectations older than 50ms to recover from lost bytes
  while (LISYExpectHead != LISYExpectTail) {
    if (currentTime - LISYExpectQueue[LISYExpectTail].SendTime > 50) {
      LISYExpectTail = (LISYExpectTail + 1) % LISY_EXPECT_QUEUE_SIZE;
    } else {
      // The oldest item is valid, so all subsequent ones are too
      break; 
    }
  }

  // 2. Process all available bytes in the hardware buffer
  while (LISYOutputSerial.available() > 0) {
    uint8_t response = LISYOutputSerial.read();
    
    // Discard unexpected bytes immediately to keep the queue aligned
    if (LISYExpectHead == LISYExpectTail) {
      continue;
    }
    
    byte currentExpectation = RPU_LISYPopExpectation();
    
    if (currentExpectation == LISY_RESPONSE_SWITCHES) {
      if (response != 127) {
        // A switch changed state; update game logic
        uint8_t switchId = response & 0x7F;
        bool isClosed = (response & 0x80) != 0;

//        char buf[128];
//        sprintf(buf, "SW=0x%02X\n", switchID);
//        Serial.write(buf);

        if (isClosed) {
          if (switchId<64) PushToSwitchStack(switchId);
          else if (switchId==64) PushToSwitchStack(SW_SELF_TEST_SWITCH);
          LISYSwitchStates[switchId] = 1;
        } else {
          LISYSwitchStates[switchId] = 0;
        }
      }
    } 
    // LISY_RESPONSE_WATCHDOG is implicitly handled by simply popping it
  }
}

void RPU_LISYUpdate(unsigned long currentTime) {
  RPU_LISYProcessIncoming(currentTime);
  
  if (currentTime > (LISYLastWatchdog + 250)) {
    LISYLastWatchdog = currentTime;
    LISYOutputSerial.write(LISY_CMD_PET_WATCHDOG);
    RPU_LISYPushExpectation(LISY_RESPONSE_WATCHDOG, currentTime);
  } else if (LISYLastTimeSoundSent && (currentTime-LISYLastTimeSoundSent)>100) {
    RPU_LISYSendSoundClearCommand();
  } else {
    // Burst requests to clear out any backlog on Pete's board
    noInterrupts();
    for (byte i = 0; i < 3; i++) {
      LISYOutputSerial.write(LISY_CMD_GET_CHANGED_SWITCHES);
      RPU_LISYPushExpectation(LISY_RESPONSE_SWITCHES, currentTime);
    }
    interrupts();
  }
}



// RPU_MPU_ARCHITECTURE >= 10 (through LISY)
unsigned long RPU_InitializeMPUArch10ThroughLISY(unsigned long initOptions, byte creditResetSwitch) {
  unsigned long retResult = RPU_RET_NO_ERRORS;
  GameOverLine = true;

  boolean switchStateClosed = false;
  pinMode(RPU_SWITCH_PIN, INPUT_PULLUP);
  if (digitalRead(RPU_SWITCH_PIN)) {
    switchStateClosed = true;
    retResult |= RPU_RET_SELECTOR_SWITCH_ON;
  }

  boolean creditResetButtonHit = false;
/*  
  if ( creditResetSwitch != 0xFF && (initOptions & (RPU_CMD_BOOT_ORIGINAL_IF_CREDIT_RESET | RPU_CMD_BOOT_ORIGINAL_IF_NOT_CREDIT_RESET))) {
    // We have to check the credit/reset button to honor the init request
    creditResetButtonHit = CheckCreditResetSwitchArch10(creditResetSwitch);
    if (creditResetButtonHit) {
      retResult |= RPU_RET_CREDIT_RESET_BUTTON_HIT;
    }
  }
*/

  boolean bootToOriginal = false;

  // LISY version doesn't have a way to check credit/reset switch during
  // boot yet, so we're not going to honor that
  if (  (initOptions & RPU_CMD_BOOT_ORIGINAL) ||
        (switchStateClosed && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_SWITCH_CLOSED))  ||
        (!switchStateClosed && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_NOT_SWITCH_CLOSED))  /* ||
        (creditResetButtonHit && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_CREDIT_RESET))  ||
        (!creditResetButtonHit && (initOptions & RPU_CMD_BOOT_ORIGINAL_IF_NOT_CREDIT_RESET)) */ ) {
/*
    if (DEBUG_MESSAGES) {
      char buf[128];
      sprintf(buf, "* Booting to original (switch=%d, CR=%d)\n", switchStateClosed, creditResetButtonHit);
      Serial.write(buf);
    }
*/    
    bootToOriginal = true;
  }

  if (bootToOriginal) {
    OriginalCPURunning = true;
    if (initOptions & RPU_CMD_INIT_AND_RETURN_EVEN_IF_ORIGINAL_CHOSEN) {
      retResult |= RPU_RET_ORIGINAL_CODE_REQUESTED;
      return retResult;
    } else {
      while (1);
    }
  }

  pinMode(RPU_DIAGNOSTIC_PIN, INPUT);
  if (digitalRead(RPU_DIAGNOSTIC_PIN) == 1) retResult |= RPU_RET_DIAGNOSTIC_REQUESTED;

  for (byte count=0; count<127; count++) {
    LISYSwitchStates[count] = 0;
  }

  // Init LISY serial port
  LISYOutputSerial.begin(115200);
  if (!RPU_LISYResetAndGetConnectedHardware(3000)) {
    retResult |= RPU_RET_HOST_NOT_DETECTED;
  } else {
    RPU_LISYGetFirmwareVersion();
    RPU_LISYGetAPIVersion();
    RPU_LISYGetFirmwareVersion();
    RPU_LISYGetSimpleLamps();
    RPU_LISYGetNumSwitches();
    RPU_LISYGetSoundCount();
    RPU_LISYSetSoundVolume(100);

    // Read the current switch states
    RPU_LISYReadAllSwitches();

    LISYOutputSerial.write(LISY_CMD_GET_CHANGED_SWITCHES);
    RPU_LISYPushExpectation(LISY_RESPONSE_SWITCHES, millis());
  }

  RPU_ClearVariables();
  RPU_SetupInterrupt();
  return retResult;

}
#endif // RPU_OS_HARDWARE_REV==200

#endif // (RPU_MPU_ARCHITECTURE>=10)

#if (DEBUG_MESSAGES==1)
unsigned long LastSwitchReport = 0;
#endif

boolean RPU_GetDiagnosticsPin() {

#ifdef RPU_DIAGNOSTIC_PIN  
  if (RPU_DIAGNOSTIC_PIN!=0xFF) {
    pinMode(RPU_DIAGNOSTIC_PIN, INPUT);
    if (digitalRead(RPU_DIAGNOSTIC_PIN) == 1) return true;
  }
#endif

  return false;
}


static void AcquireBusFromOriginalCPU() {
#if (RPU_OS_HARDWARE_REV == 3)
  // Assert /HALT and wait 20 PHI2 cycles for 6800 to finish current instruction
  digitalWrite(14, LOW);
  for (uint8_t i = 0; i < 20; i++) {
    while (!(PINE & 0x20));
    while ((PINE & 0x20));
  }
  pinMode(4, OUTPUT); // VMA
  pinMode(5, OUTPUT); // R/W
  for (byte count = 16; count < 32; count++) pinMode(count, OUTPUT);
#elif (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 101) || (RPU_OS_HARDWARE_REV == 102)
  // Assert /HALT (leave /RESET HIGH)
  digitalWrite(RPU_HALT_PIN, LOW);

  #if (RPU_OS_HARDWARE_REV == 101) || (RPU_OS_HARDWARE_REV == 102)
    // Wait for Bus Available (BA) HIGH, with a ~200 us failsafe
    uint8_t timeout = 200;
    while (!digitalRead(RPU_BA_PIN) && timeout--) {
      delayMicroseconds(1);
    }
  #else
    // Rev 4 has no BA pin: wait 20 PHI2 cycles for 6800 to tri-state the bus
    for (uint8_t i = 0; i < 20; i++) {
      while (!(PING & 0x04));
      while ((PING & 0x04));
    }
  #endif

  // Tri-state 680X buffers and take ownership of control + address lines
  digitalWrite(RPU_BUFFER_DISABLE, HIGH);
  pinMode(RPU_VMA_PIN, OUTPUT);
  pinMode(RPU_RW_PIN, OUTPUT);
  RPU_SetAddressPinsDirection(RPU_PINS_OUTPUT);
#endif
}

static void ReleaseBusToOriginalCPU() {
#if (RPU_OS_HARDWARE_REV == 3)
  // Return all bus and control pins to INPUT before releasing /HALT
  pinMode(4, INPUT); // VMA
  pinMode(5, INPUT); // R/W
  for (byte count = 6; count < 13; count++) pinMode(count, INPUT);
  pinMode(15, INPUT);
  for (byte count = 16; count < 32; count++) pinMode(count, INPUT);
  digitalWrite(14, HIGH);
#elif (RPU_OS_HARDWARE_REV == 4) || (RPU_OS_HARDWARE_REV == 101) || (RPU_OS_HARDWARE_REV == 102)
  // Return all bus and control pins to INPUT
  pinMode(RPU_VMA_PIN, INPUT);
  pinMode(RPU_RW_PIN, INPUT);
  RPU_SetDataPinsDirection(RPU_PINS_INPUT);
  RPU_SetAddressPinsDirection(RPU_PINS_INPUT);

  // Re-enable 680X buffers and release /HALT
  digitalWrite(RPU_BUFFER_DISABLE, LOW);
  digitalWrite(RPU_HALT_PIN, HIGH);
#endif
}


byte RPU_SafeDataRead(int address) {
  uint8_t oldSREG = SREG;
  cli();
  if (OriginalCPURunning) {
    AcquireBusFromOriginalCPU();
  }
  byte val = RPU_DataReadSlow(address);
  if (OriginalCPURunning) {
    ReleaseBusToOriginalCPU();
  }
  SREG = oldSREG;
  return val;
}

void RPU_SafeDataWrite(int address, byte data) {
  uint8_t oldSREG = SREG;
  cli();
  if (OriginalCPURunning) {
    AcquireBusFromOriginalCPU();
  }
  RPU_DataWrite(address, data);
  if (OriginalCPURunning) {
    ReleaseBusToOriginalCPU();
  }
  SREG = oldSREG;
}



void RPU_Update(unsigned long currentTime) {

  if (RPU_MPU_ARCHITECTURE == 1) {
//    RPU_DataRead(0);
  }

  RPU_ApplyFlashToLamps(currentTime);
  RPU_UpdateTimedSolenoidStack(currentTime);
#if (RPU_MPU_ARCHITECTURE>=10) && (defined(RPU_OS_USE_WTYPE_1_SOUND) || defined(RPU_OS_USE_WTYPE_2_SOUND))
  RPU_UpdateTimedSoundStack(currentTime);
#endif

#if (RPU_OS_HARDWARE_REV==200)
  RPU_LISYUpdate(currentTime);
#endif

}





// This function should eventually support auto-detect and initialize the appropriate
// ISRs for the detected architecture.
unsigned long RPU_InitializeMPU(unsigned long initOptions, byte creditResetSwitch) {

  unsigned long retVal = 0;

#if (RPU_OS_HARDWARE_REV==200)
  retVal = RPU_InitializeMPUArch10ThroughLISY(initOptions, creditResetSwitch);
#elif (RPU_MPU_ARCHITECTURE==5)
  retVal = RPU_InitializeMPU6803(initOptions, creditResetSwitch);
#elif (RPU_MPU_ARCHITECTURE<10)
  retVal = RPU_InitializeMPUArch1(initOptions, creditResetSwitch);
#else
  retVal = RPU_InitializeMPUArch10(initOptions, creditResetSwitch);
#endif

  return retVal;
}
