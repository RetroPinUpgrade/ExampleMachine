// RPU400.h: the PinNode 400 boards in RPU (RPU_OS_HARDWARE_REV 400, 401 and 402: an RP2350 on J5, or in the
// CPU socket of a Williams System 4/6 or a Bally 6803 MPU). Not a header of its own: RPU_Config.h and RPU.cpp
// include it where these parts go, each after #define RPU400_PART n, so RPU.cpp holds only hooks.
// Nothing here is compiled for the other boards.
// Copyright (c) 2026 John Turner (wifijt), for RPU (RetroPinUpgrade): the same terms as RPU.cpp.

#if (RPU400_PART==0)
// ---------------------------------------------------------------- RPU_Config.h: RPU_MPU_ARCHITECTURE 5
/*******************************************************
 * This section is only for the Bally 6803 MPU (A084-91786)
 * with two 14-character alphanumeric display modules
 */
// Four 7-character player displays: the left module holds 0 and 1, the right one 2 and 3.
// There is no credit / ball-in-play display (RPU_SetDisplayCredits and RPU_SetDisplayBallInPlay
// keep their values, but nothing shows them).
#define RPU_OS_MAX_DISPLAY_SCORE  9999999
#define RPU_OS_NUM_DIGITS         7
#define RPU_OS_ALL_DIGITS_MASK    0x7F
#define RPU_OS_MASK_SHIFT_1       0x30
#define RPU_OS_MASK_SHIFT_2       0x06

// PIA1 PB4-7, low = on: PB5 neon, PB6 flipper relay, PB7 backbox lights (PB4 is switch strobe 6)
#define CONTSOL_DISABLE_FLIPPERS      0x40
#define CONTSOL_DISABLE_COIN_LOCKOUT  0x20
#define CONTSOL_6803_NEON_OFF         0x20
#define CONTSOL_6803_BACKBOX_OFF      0x80

// Not used by the 6803 code (it reads one switch column per 1 ms interrupt), but RPU wants them
#define RPU_OS_SWITCH_DELAY_IN_MICROSECONDS 200
#define RPU_OS_TIMING_LOOP_PADDING_IN_MICROSECONDS  70

// 90 lamps: 3 banks x 15 per AC phase. Lamp n = phase * 48 + bank * 16 + column
// (phase B/D adds 48; columns 15 don't exist). That's PinMAME's lamp number minus one.
#define RPU_NUM_LAMP_BANKS 12
#define RPU_MAX_LAMPS      96

#elif (RPU400_PART==1)
// ---------------------------------------------------------------- RPU.cpp: after the includes
#if (RPU_OS_HARDWARE_REV==400) || (RPU_OS_HARDWARE_REV==401) || (RPU_OS_HARDWARE_REV==402)
// RP2350 (Rev 400 = 400-J5, Rev 401/402 = 400-IC): the AVR timer interrupt becomes an ordinary function,
// called from a repeating hardware alarm (see RPU_HookInterrupts and RPU_SetupInterrupt)
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/structs/sio.h"
#include "hardware/sync.h"
#include "pico/time.h"
#define ISR(vector) void RPU_TimerService_##vector()
// Games keep negative states in a char (Williams self-test: MachineState -1 to -8), as on the AVR, where
// char is signed. On the RP2350 it's unsigned, so -6 became 250 and "MachineState < 0" never held: the
// Scorpion's self-test ran as game play (found 2026-11-08). Build with -fsigned-char (and -Wno-narrowing:
// arduino-pico's TinyUSB tables then narrow; the bytes are the same). The PinNode 400 board sets both.
#include <limits.h>
#if CHAR_MIN == 0
#error "RPU Rev 400/401: build with -fsigned-char -Wno-narrowing (char must be signed, as on the Mega)"
#endif
// arduino-pico's delayMicroseconds() is sleep_us(), which waits for a timer alarm: inside the display
// timer's own interrupt that alarm never comes, and the RP hangs (found on the Star Trek, 2026-10-19).
// RPU's handlers need the AVR's behaviour, a plain busy wait.
#include "hardware/timer.h"
#define delayMicroseconds(us) busy_wait_us_32(us)
// The RP runs the code between bus cycles far faster than the Mega, so its lamp strobes come out
// shorter: on the Star Trek, one lamp address (the center BALLY letters) flickered in attract. RPU's
// own setting for fast boards slows the lamp strobe down.
#ifndef RPU_SLOW_DOWN_LAMP_STROBE
#define RPU_SLOW_DOWN_LAMP_STROBE
#endif
// Each lamp group's gate pulse is held this long after its data is written. The Mega's code between
// bus cycles makes its pulses longer than the RP's; LED bulbs on the SCR lamp drivers need the longer
// pulse to stay lit (the Star Trek's LED A and Y flickered or went out, 2026-10-19).
#ifndef RPU_400_LAMP_GATE_US
#define RPU_400_LAMP_GATE_US  20
#endif
#endif

#if (RPU_MPU_ARCHITECTURE==5)
// Bally 6803: switch strobes 1-5 on PIA0 PA0-4, strobe 6 on PIA1 PB4. PB0-3 = 15 (the 74LS154's unused
// output), PB4 low, PB5-7 high: neon, flipper relay and backbox lights off (they're on when low)
#define NUM_SWITCH_BYTES                6
#define NUM_SWITCH_BYTES_ON_U10_PORT_A  5
#define MAX_NUM_SWITCHES                48
#define DEFAULT_SOLENOID_STATE          0xEF
#define ST5_CONTINUOUS_SOLENOID_BIT     0x10

// Each 6803 player display shows either a number (DisplayDigits) or text (RPU_SetDisplayText)
volatile char DisplayText6803[4][RPU_OS_NUM_DIGITS];
volatile boolean DisplayIsText6803[4];

// The 6803's switch strobe 6 shares PIA1 PB with the solenoids: only the interrupt writes PB, so code
// outside it sets CurrentSolenoidByte and this flag
volatile boolean SolenoidByteChanged = false;
#define RPU_WRITE_SOLENOID_BYTE() (SolenoidByteChanged = true)
#endif

#if (RPU_OS_HARDWARE_REV==402)
#if (RPU_MPU_ARCHITECTURE!=5)
#error "RPU_OS_HARDWARE_REV 402 (the 400-IC on a Bally 6803 MPU) needs RPU_MPU_ARCHITECTURE 5"
#endif
// The 6803 board's PIA0 (U8) does U10's jobs and PIA1 (U7) U11's: switches, lamps and display strobes on
// PIA0, display segments and solenoids on PIA1
#define ADDRESS_U10_A           0x20
#define ADDRESS_U10_A_CONTROL   0x21
#define ADDRESS_U10_B           0x22
#define ADDRESS_U10_B_CONTROL   0x23
#define ADDRESS_U11_A           0x40
#define ADDRESS_U11_A_CONTROL   0x41
#define ADDRESS_U11_B           0x42
#define ADDRESS_U11_B_CONTROL   0x43
#endif

#elif (RPU400_PART==2)
// ---------------------------------------------------------------- RPU.cpp: the bus, and the RP2350's timers and flash
#if (RPU_OS_HARDWARE_REV==400)

// PinNode 400-J5: RP2350B (Waveshare Core2350B) on J5 of a Bally/Stern 6800 MPU, Rev 4 style:
// the MPU's 6800 is held in HALT and the RP runs the bus cycles, timed from J5's phi2.
// GPIO0-7 = D0-D7, GPIO8-22 = A0-A14, GPIO24 = R/W, GPIO25 = VMA, GPIO26 = HALT (low = halted),
// GPIO27 = phi2, GPIO28 = IRQ, GPIO29 = RESET. Only HALT is held low while RPU runs: RESET is never driven,
// because on the J5 boards it also resets the PIAs (held low, they ignore every write and read 00: found on
// the Star Trek's Alltek, 2026-10-19). HALT is released by making it an input (its pull-up goes to 5 V).
// GPIO0-39 are 5 V tolerant; the bus pins keep their internal pulls off (RP2350 erratum E9).

#if !defined(ARDUINO_ARCH_RP2040)
#error "RPU_OS_HARDWARE_REV 400 is the RP2350 (PinNode 400): build for a Raspberry Pi RP2350 board"
#endif

#define RPU_DATA_MASK                 0x000000FFUL
#define RPU_ADDRESS_SHIFT             8
#define RPU_ADDRESS_MASK              (0x7FFFUL << RPU_ADDRESS_SHIFT)
#define RPU_RW_PIN                    24
#define RPU_VMA_PIN                   25
#define RPU_HALT_PIN                  26
#define RPU_PHI2_PIN                  27
#define RPU_IRQ_PIN                   28
#define RPU_RW_MASK                   (1UL << RPU_RW_PIN)
#define RPU_VMA_MASK                  (1UL << RPU_VMA_PIN)
#define RPU_PHI2_MASK                 (1UL << RPU_PHI2_PIN)
#define RPU_SWITCH_PIN                255   // no boot selector switch on the 400
#define RPU_BUFFER_DISABLE            255   // no buffers on the 400-J5
#define RPU_RESET_PIN                 255   // never driven: see above
#define RPU_DIAGNOSTIC_PIN            255
#define RPU_PINS_OUTPUT true
#define RPU_PINS_INPUT false

static inline uint32_t RPU_BusIn() { return sio_hw->gpio_in; }
static inline void RPU_WaitPhi2High() { while (!(sio_hw->gpio_in & RPU_PHI2_MASK)); }
static inline void RPU_WaitPhi2Low() { while (sio_hw->gpio_in & RPU_PHI2_MASK); }
// The bus cycles run from RAM: code fetched from the external flash can stall the RP for about a
// microsecond (a cache miss), about half a phi2 cycle at Bally's ~540 kHz. A read that stalls past
// the end of phi2-high samples a bus nobody drives ($FF): on the Star Trek that read as the
// self-test button and dropped the game into the operator menu (2026-10-19).
#define RPU_BUS_FUNC(name) __not_in_flash_func(name)

// REVISION 400 HARDWARE
// Halt the 6800 the moment the RP starts, before the sketch's setup() runs: GPIO26 low pulls /HALT
// down through 1k. RPU_InitializeMPU releases it again if the original game is chosen.
// Also: GPIO38 is the XIAO's D2 (its ATTN line to us). Pull it up, off the RP's reset pull-down, so
// it never sits low while the XIAO boots.
static struct RPU_EarlyHalt {
  RPU_EarlyHalt() {
    gpio_init(RPU_HALT_PIN); gpio_put(RPU_HALT_PIN, 0); gpio_set_dir(RPU_HALT_PIN, true);
    gpio_init(38); gpio_pull_up(38);
  }
} RPU_EarlyHaltAtStart;

// REVISION 400 HARDWARE
void RPU_SetAddressPinsDirection(boolean pinsOutput) {
  if (pinsOutput) sio_hw->gpio_oe_set = RPU_ADDRESS_MASK;
  else sio_hw->gpio_oe_clr = RPU_ADDRESS_MASK;
}

// REVISION 400 HARDWARE
void RPU_SetDataPinsDirection(boolean pinsOutput) {
  if (pinsOutput) sio_hw->gpio_oe_set = RPU_DATA_MASK;
  else sio_hw->gpio_oe_clr = RPU_DATA_MASK;
}

// REVISION 400 HARDWARE
// One-time setup of every bus pin: SIO function, no pulls, inputs to start with
void RPU_InitBusPins() {
  for (int pin = 0; pin <= RPU_IRQ_PIN; pin++) {
    if (pin == 23 || pin == RPU_HALT_PIN) continue;      // GPIO23 unused; HALT is already driven low
    gpio_init(pin);
    gpio_disable_pulls(pin);
    gpio_set_drive_strength(pin, GPIO_DRIVE_STRENGTH_8MA);  // the Mega drove this bus at 5 V; the RP's default is 4 mA
  }
}

// REVISION 400 HARDWARE
// Each bus cycle runs with interrupts held off (about 3 us): an interrupt that lands mid-cycle would
// run its own cycles while this one has VMA up, and glitch it. (Games call RPU_DataRead(0) from loop().)
void RPU_BUS_FUNC(RPU_DataWrite)(int address, byte data) {
  uint32_t irqState = save_and_disable_interrupts();
  // R/W low, data and address out
  sio_hw->gpio_clr = RPU_RW_MASK;
  sio_hw->gpio_oe_set = RPU_DATA_MASK;
  sio_hw->gpio_out = (sio_hw->gpio_out & ~(RPU_DATA_MASK | RPU_ADDRESS_MASK)) |
                     data | (((uint32_t)address << RPU_ADDRESS_SHIFT) & RPU_ADDRESS_MASK);

  // Wait until the clock is high, then move on after the falling edge
  RPU_WaitPhi2High();
  RPU_WaitPhi2Low();

  // Pulse VMA over one clock cycle
  sio_hw->gpio_set = RPU_VMA_MASK;
  RPU_WaitPhi2High();
  RPU_WaitPhi2Low();
  RPU_WaitPhi2High();
  sio_hw->gpio_clr = RPU_VMA_MASK;

  // Unset address lines, R/W back high, data pins to input
  sio_hw->gpio_clr = RPU_ADDRESS_MASK;
  sio_hw->gpio_set = RPU_RW_MASK;
  sio_hw->gpio_oe_clr = RPU_DATA_MASK;
  restore_interrupts(irqState);
}

// REVISION 400 HARDWARE
byte RPU_BUS_FUNC(RPU_DataRead)(int address) {
  uint32_t irqState = save_and_disable_interrupts();
  uint32_t sample;
  for (;;) {
  // Data pins in, R/W high, address out
  sio_hw->gpio_oe_clr = RPU_DATA_MASK;
  sio_hw->gpio_set = RPU_RW_MASK;
  sio_hw->gpio_out = (sio_hw->gpio_out & ~RPU_ADDRESS_MASK) | (((uint32_t)address << RPU_ADDRESS_SHIFT) & RPU_ADDRESS_MASK);

  // Wait for a falling edge of the clock
  RPU_WaitPhi2High();
  RPU_WaitPhi2Low();

  // Pulse VMA over one clock cycle. The RP is fast enough to read before the PIA drives the bus
  // (Rev 4 reads just after the rising edge), so sample continuously while phi2 is high and keep
  // the last sample taken before the falling edge, when the data is sure to be valid.
  sio_hw->gpio_set = RPU_VMA_MASK;
  RPU_WaitPhi2High();
  sample = RPU_BusIn();
  uint32_t now, highSamples = 0;
  while ((now = RPU_BusIn()) & RPU_PHI2_MASK) { sample = now; highSamples++; }
  RPU_WaitPhi2High();
  // Fewer than a handful of samples while phi2 was high: we arrived late, and the sample may be
  // from after the PIA let go of the bus. Finish this cycle and read again.
  if (highSamples >= 8) break;
  sio_hw->gpio_clr = RPU_VMA_MASK;
  sio_hw->gpio_clr = RPU_ADDRESS_MASK;
  sio_hw->gpio_out = (sio_hw->gpio_out & ~RPU_ADDRESS_MASK) | (((uint32_t)address << RPU_ADDRESS_SHIFT) & RPU_ADDRESS_MASK);
  RPU_WaitPhi2Low();
  }

  byte inputData = (byte)(sample & RPU_DATA_MASK);

  // VMA off, R/W low (as Rev 4 leaves it), address lines cleared
  sio_hw->gpio_clr = RPU_VMA_MASK;
  sio_hw->gpio_clr = RPU_RW_MASK;
  sio_hw->gpio_clr = RPU_ADDRESS_MASK;
  restore_interrupts(irqState);

  return inputData;
}

#elif (RPU_OS_HARDWARE_REV==401)

// PinNode 400-IC: RP2350B (Waveshare Core2350B) in the CPU socket of a Williams System 3-7 MPU, Rev 102
// style, with no CPU on the board at all: the RP is the bus master. Socket pin n goes to its own GPIO:
// GPIO0 = IRQ (pin 4), GPIO1 = VMA (5), GPIO2 = NMI (6), GPIO4-19 = A0-A15 (9-20, 22-25),
// GPIO20-27 = D7-D0 (26-33, reversed), GPIO28 = R/W (34), GPIO31 = E / phi2 (37), GPIO34 = RESET (40).
// On a 6802/6808 board nothing else makes a clock, so each bus cycle drives E itself, as Rev 102 does;
// on a 6800 board the MPU's own phi2 runs and the cycles follow it (CheckForMPUClock decides at boot).
// RESET is the MPU's own power-on reset, which also resets the PIAs: the RP only reads it.
// GPIO0-39 are 5 V tolerant; the bus pins keep their internal pulls off (RP2350 erratum E9).

#if !defined(ARDUINO_ARCH_RP2040)
#error "RPU_OS_HARDWARE_REV 401 is the RP2350 (PinNode 400-IC): build for a Raspberry Pi RP2350 board"
#endif
#if (RPU_MPU_ARCHITECTURE<10)
#error "RPU_OS_HARDWARE_REV 401 (the 400-IC) is for Williams MPUs so far: Bally and Stern use the 400-J5 (Rev 400)"
#endif

#define RPU_VMA_PIN                   1
#define RPU_ADDRESS_SHIFT             4
#define RPU_ADDRESS_MASK              (0xFFFFUL << RPU_ADDRESS_SHIFT)
#define RPU_DATA_MASK                 (0xFFUL << 20)
#define RPU_RW_PIN                    28
#define RPU_PHI2_PIN                  31
#define RPU_MPU_RESET_PIN             34
#define RPU_VMA_MASK                  (1UL << RPU_VMA_PIN)
#define RPU_RW_MASK                   (1UL << RPU_RW_PIN)
#define RPU_PHI2_MASK                 (1UL << RPU_PHI2_PIN)
#define RPU_SWITCH_PIN                255   // no boot selector switch on the 400
#define RPU_BUFFER_DISABLE            255   // no buffers
#define RPU_HALT_PIN                  255   // no CPU to halt
#define RPU_RESET_PIN                 255   // never driven: see above
#define RPU_BA_PIN                    255
#define RPU_DIAGNOSTIC_PIN            255
#define RPU_PINS_OUTPUT true
#define RPU_PINS_INPUT false

// E's half periods when the RP makes the clock: the MC6821's minimums are 450 ns high and 430 ns low
// at 1 MHz, so 500 ns each (the 6808's own E is about 560 ns each, from its 3.58 MHz crystal)
#ifndef RPU_401_E_HALF_NS
#define RPU_401_E_HALF_NS             500
#endif
#define RPU_401_CYCLES(ns)            ((uint32_t)((uint64_t)F_CPU * (ns) / 1000000000ULL))

// D7-D0 are on GPIO20-27, D0 on GPIO27: a bit reverse lines them up
static inline uint32_t RPU_Reverse32(uint32_t v) {
#if defined(__thumb__)
  uint32_t r;
  asm("rbit %0, %1" : "=r"(r) : "r"(v));
  return r;
#else
  uint32_t r = 0;                                       // the host test rig
  for (int i = 0; i < 32; i++) r |= ((v >> i) & 1) << (31 - i);
  return r;
#endif
}
static inline uint32_t RPU_DataToPins(byte data) { return RPU_Reverse32(data) >> 4; }
static inline byte RPU_PinsToData(uint32_t pins) { return (byte)RPU_Reverse32(pins << 4); }

static inline uint32_t RPU_BusIn() { return sio_hw->gpio_in; }
static inline void RPU_WaitPhi2High() { while (!(sio_hw->gpio_in & RPU_PHI2_MASK)); }
static inline void RPU_WaitPhi2Low() { while (sio_hw->gpio_in & RPU_PHI2_MASK); }
static inline void RPU_EHalf() { busy_wait_at_least_cycles(RPU_401_CYCLES(RPU_401_E_HALF_NS)); }
// The bus cycles run from RAM, as on Rev 400: a flash cache miss mid-cycle would stretch E
#define RPU_BUS_FUNC(name) __not_in_flash_func(name)

// REVISION 401 HARDWARE
// Quiet the bus the moment the RP starts, before the sketch's setup() runs: VMA low (nothing on the MPU
// board is selected), E low, R/W high (read). GPIO39 is the XIAO's ATTN line to us: pulled up, off the RP's
// reset pull-down, so it never sits low while the XIAO boots.
static struct RPU_EarlyQuiet {
  RPU_EarlyQuiet() {
    gpio_init(RPU_VMA_PIN); gpio_put(RPU_VMA_PIN, 0); gpio_set_dir(RPU_VMA_PIN, true);
    gpio_init(RPU_RW_PIN); gpio_put(RPU_RW_PIN, 1); gpio_set_dir(RPU_RW_PIN, true);
    gpio_init(RPU_PHI2_PIN); gpio_disable_pulls(RPU_PHI2_PIN);
    gpio_init(39); gpio_pull_up(39);
  }
} RPU_EarlyQuietAtStart;

// REVISION 401 HARDWARE
// Tells the PinNode library it's on the 400-IC, whose link to the XIAO uses different pins from the 400-J5's
extern "C" int PinNode400_Board() { return 401; }

// REVISION 401 HARDWARE
void RPU_SetAddressPinsDirection(boolean pinsOutput) {
  if (pinsOutput) sio_hw->gpio_oe_set = RPU_ADDRESS_MASK;
  else sio_hw->gpio_oe_clr = RPU_ADDRESS_MASK;
}

// REVISION 401 HARDWARE
void RPU_SetDataPinsDirection(boolean pinsOutput) {
  if (pinsOutput) sio_hw->gpio_oe_set = RPU_DATA_MASK;
  else sio_hw->gpio_oe_clr = RPU_DATA_MASK;
}

// REVISION 401 HARDWARE
// One-time setup of every bus pin: SIO function, no pulls, inputs to start with (VMA and R/W are already
// driven). GPIO3 (socket pin 8, 5 V) and GPIO29/30 (pins 35/36, through 1k) are left alone.
void RPU_InitBusPins() {
  static const byte busPins[] = {0, 2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19,
                                 20, 21, 22, 23, 24, 25, 26, 27, RPU_PHI2_PIN, RPU_MPU_RESET_PIN};
  for (byte pin : busPins) {
    gpio_init(pin);
    gpio_disable_pulls(pin);
    gpio_set_drive_strength(pin, GPIO_DRIVE_STRENGTH_8MA);
  }
  gpio_set_drive_strength(RPU_VMA_PIN, GPIO_DRIVE_STRENGTH_8MA);
  gpio_set_drive_strength(RPU_RW_PIN, GPIO_DRIVE_STRENGTH_8MA);
}

// REVISION 401 HARDWARE
// A running clock on pin 37 means a 6800 board (its clock chip makes phi2); none means a 6802/6808 board,
// where the CPU made E and now the RP does
boolean CheckForMPUClock() {
  sio_hw->gpio_oe_clr = RPU_PHI2_MASK;
  unsigned long startTime = millis();
  int sawClockLow = 0, sawClockHigh = 0;
  while (millis() < (startTime + 10)) {
    if (RPU_BusIn() & RPU_PHI2_MASK) sawClockHigh += 1;
    else sawClockLow += 1;
  }
  return sawClockLow > 25 && sawClockHigh > 25;
}

// REVISION 401 HARDWARE
// The MPU's power-on reset holds the PIAs in reset: wait for it to let go (up to 2 s)
void RPU_WaitForMPUReset() {
  unsigned long startTime = millis();
  while (!gpio_get(RPU_MPU_RESET_PIN) && (millis() - startTime) < 2000);
}

// REVISION 401 HARDWARE
// Each bus cycle runs with interrupts held off, as on Rev 400, and is one 6800 bus cycle: address, R/W
// and VMA set up while E is low, the access while E is high, latched as E falls, then VMA down while E is
// low again. (Rev 102 gives the PIAs a second E pulse and drops VMA inside it; one whole cycle is the
// datasheet's.) The 6802/6808 board has no clock of its own, so here the RP makes this one E pulse.
void RPU_BUS_FUNC(RPU_DataWrite)(int address, byte data) {
  uint32_t irqState = save_and_disable_interrupts();
  // R/W low, data and address out
  sio_hw->gpio_clr = RPU_RW_MASK;
  sio_hw->gpio_oe_set = RPU_DATA_MASK;
  sio_hw->gpio_out = (sio_hw->gpio_out & ~(RPU_DATA_MASK | RPU_ADDRESS_MASK)) |
                     RPU_DataToPins(data) | (((uint32_t)address << RPU_ADDRESS_SHIFT) & RPU_ADDRESS_MASK);

  if (UsesM6800Processor) {
    // After a falling edge, VMA up for one whole phi2 cycle
    RPU_WaitPhi2High();
    RPU_WaitPhi2Low();
    sio_hw->gpio_set = RPU_VMA_MASK;
    RPU_WaitPhi2High();
    RPU_WaitPhi2Low();                                  // the write is latched on this falling edge
  } else {
    sio_hw->gpio_set = RPU_VMA_MASK; RPU_EHalf();
    sio_hw->gpio_set = RPU_PHI2_MASK; RPU_EHalf();
    sio_hw->gpio_clr = RPU_PHI2_MASK;                   // the write is latched on this falling edge
  }
  sio_hw->gpio_clr = RPU_VMA_MASK;

  // Unset address lines, R/W back high, data pins to input
  sio_hw->gpio_clr = RPU_ADDRESS_MASK;
  sio_hw->gpio_set = RPU_RW_MASK;
  sio_hw->gpio_oe_clr = RPU_DATA_MASK;
  restore_interrupts(irqState);
}

// REVISION 401 HARDWARE
byte RPU_BUS_FUNC(RPU_DataRead)(int address) {
  uint32_t irqState = save_and_disable_interrupts();
  uint32_t sample;
  // Data pins in, R/W high, address out
  sio_hw->gpio_oe_clr = RPU_DATA_MASK;
  sio_hw->gpio_set = RPU_RW_MASK;
  sio_hw->gpio_out = (sio_hw->gpio_out & ~RPU_ADDRESS_MASK) | (((uint32_t)address << RPU_ADDRESS_SHIFT) & RPU_ADDRESS_MASK);

  if (UsesM6800Processor) {
    // As Rev 400: keep the last sample taken before phi2 falls, and go round again if we arrived late
    for (;;) {
      RPU_WaitPhi2High();
      RPU_WaitPhi2Low();
      sio_hw->gpio_set = RPU_VMA_MASK;
      RPU_WaitPhi2High();
      sample = RPU_BusIn();
      uint32_t now, highSamples = 0;
      while ((now = RPU_BusIn()) & RPU_PHI2_MASK) { sample = now; highSamples++; }
      if (highSamples >= 8) break;
      sio_hw->gpio_clr = RPU_VMA_MASK;
    }
  } else {
    sio_hw->gpio_set = RPU_VMA_MASK; RPU_EHalf();
    sio_hw->gpio_set = RPU_PHI2_MASK; RPU_EHalf();
    sample = RPU_BusIn();                               // the end of E high: the PIA's data is valid
    sio_hw->gpio_clr = RPU_PHI2_MASK;
  }

  // VMA off, R/W low (as Rev 102 leaves it), address lines cleared
  sio_hw->gpio_clr = RPU_VMA_MASK;
  sio_hw->gpio_clr = RPU_RW_MASK;
  sio_hw->gpio_clr = RPU_ADDRESS_MASK;
  restore_interrupts(irqState);

  return RPU_PinsToData(sample);
}

#elif (RPU_OS_HARDWARE_REV==402)

// PinNode 400-IC in the CPU socket of a Bally 6803 MPU (A084-91786, Strange Science and later), with the
// 6803 out and the 400-IC set for a 6803 socket (JP-A bridged 2-3, JP-B bridged). The RP is the bus master
// and runs the 6803's multiplexed bus (mode 2): A15-A8 on their own pins, A7-A0 on AD7-AD0 latched by the
// board's 74LS373 on AS, then data on AD7-AD0 while E is high (E enables the '245, the ROMs, the RAM and
// the PIAs). Socket pin n -> GPIO: 4 NMI = 0, 5 IRQ1 = 1, 6 RST~ = 2, 8 P20 = 3 (through 1k), 9-12 P21-P24
// = 4-7, 13-20 P10-P17 = 8-15, 22-29 A15-A8 = 16-23, 30-37 AD7-AD0 = 24-31, 38 R/W = 32, 39 AS = 33,
// 40 E = 34. Both A15-A8 and AD7-AD0 come out bit-reversed: rbit lines them up.
// RST~ is the board's power-on reset, which also resets both PIAs: the RP only reads it.

#if !defined(ARDUINO_ARCH_RP2040)
#error "RPU_OS_HARDWARE_REV 402 is the RP2350 (PinNode 400-IC): build for a Raspberry Pi RP2350 board"
#endif

#define RPU_6803_NMI_PIN              0
#define RPU_6803_IRQ1_PIN             1
#define RPU_MPU_RESET_PIN             2
#define RPU_6803_P20_PIN              3     // zero-cross phase A, while P21 is low
#define RPU_6803_P21_PIN              4
#define RPU_6803_P24_PIN              7     // sound strobe (J5-15)
#define RPU_6803_P10_PIN              8     // P10-P17 on GPIO8-15: sound data (J5-7 to J5-14)
#define RPU_RW_PIN                    32
#define RPU_6803_AS_PIN               33
#define RPU_6803_E_PIN                34
#define RPU_6803_HI_MASK              (0xFFUL << 16)
#define RPU_6803_AD_MASK              (0xFFUL << 24)
#define RPU_PINS_OUTPUT true
#define RPU_PINS_INPUT false

static inline uint32_t RPU_Reverse32(uint32_t v) {
#if defined(__thumb__)
  uint32_t r;
  asm("rbit %0, %1" : "=r"(r) : "r"(v));
  return r;
#else
  uint32_t r = 0;                                       // the host test rig
  for (int i = 0; i < 32; i++) r |= ((v >> i) & 1) << (31 - i);
  return r;
#endif
}
static inline uint32_t RPU_6803_ADPins(byte v) { return RPU_Reverse32(v); }
static inline uint32_t RPU_6803_HiPins(byte v) { return RPU_Reverse32(v) >> 8; }
static inline byte RPU_6803_PinsToData(uint32_t pins) { return (byte)RPU_Reverse32(pins & RPU_6803_AD_MASK); }
static inline void RPU_6803_WaitNs(uint32_t ns) { busy_wait_at_least_cycles((uint32_t)((uint64_t)F_CPU * ns / 1000000000ULL)); }
#define RPU_BUS_FUNC(name) __not_in_flash_func(name)

// REVISION 402 HARDWARE
// Quiet the bus the moment the RP starts: R/W high (read), AS and E low. GPIO39 is the XIAO's ATTN line.
static struct RPU_EarlyQuiet {
  RPU_EarlyQuiet() {
    gpio_init(RPU_RW_PIN); gpio_put(RPU_RW_PIN, 1); gpio_set_dir(RPU_RW_PIN, true);
    gpio_init(RPU_6803_AS_PIN); gpio_put(RPU_6803_AS_PIN, 0); gpio_set_dir(RPU_6803_AS_PIN, true);
    gpio_init(RPU_6803_E_PIN); gpio_put(RPU_6803_E_PIN, 0); gpio_set_dir(RPU_6803_E_PIN, true);
    gpio_init(39); gpio_pull_up(39);
  }
} RPU_EarlyQuietAtStart;

// REVISION 402 HARDWARE
// The same 400-IC as Rev 401: the PinNode library's link to the XIAO uses its pins
extern "C" int PinNode400_Board() { return 401; }

// REVISION 402 HARDWARE
// Every socket pin a plain input, no pulls (erratum E9), then the bus outputs: A15-A8 driven, AD driven
// only inside a cycle, R/W, AS and E; P21 low so phase A reaches P20; the sound port (Port 1, P24) as the
// game leaves it. P22 (the LED) stays an input.
void RPU_InitBusPins() {
  for (int pin = 0; pin <= 31; pin++) {
    if (pin == RPU_6803_P21_PIN) continue;
    gpio_init(pin);
    gpio_set_dir(pin, false);
    gpio_disable_pulls(pin);
  }
  for (int pin = 16; pin <= 31; pin++) {
    gpio_put(pin, 0);
    gpio_set_drive_strength(pin, GPIO_DRIVE_STRENGTH_8MA);
  }
  sio_hw->gpio_oe_set = RPU_6803_HI_MASK;
  gpio_set_drive_strength(RPU_RW_PIN, GPIO_DRIVE_STRENGTH_8MA);
  gpio_set_drive_strength(RPU_6803_AS_PIN, GPIO_DRIVE_STRENGTH_8MA);
  gpio_set_drive_strength(RPU_6803_E_PIN, GPIO_DRIVE_STRENGTH_8MA);
  gpio_init(RPU_6803_P21_PIN); gpio_put(RPU_6803_P21_PIN, 0); gpio_set_dir(RPU_6803_P21_PIN, true);
  // The sound port, as the game leaves it between commands: Port 1 (P10-P17) at 0, P24 high
  for (int pin = RPU_6803_P10_PIN; pin < RPU_6803_P10_PIN + 8; pin++) {
    gpio_init(pin); gpio_put(pin, 0); gpio_set_dir(pin, true);
  }
  gpio_init(RPU_6803_P24_PIN); gpio_put(RPU_6803_P24_PIN, 1); gpio_set_dir(RPU_6803_P24_PIN, true);
}

// REVISION 402 HARDWARE
// A command to the sound board on J5 (a Turbo Cheap Squeak on Strange Science), sent as the game ROM sends
// it: the byte on Port 1, P24 low ~35 us then high (the strobe), ~150 us, the high nibble on Port 1, ~150 us.
// The board reads the command a nibble at a time. 0 isn't a command.
void RPU_PlaySound6803(byte soundByte) {
  if (!soundByte) return;
  const uint32_t port1Mask = 0xFFUL << RPU_6803_P10_PIN;
  // Interrupts off for the whole command, as the ROM does: RPU's 1 ms interrupt landing inside it stretched
  // the strobe or the gap before the high nibble, and the board sometimes played another sound
  uint32_t irqState = save_and_disable_interrupts();
  sio_hw->gpio_out = (sio_hw->gpio_out & ~port1Mask) | ((uint32_t)soundByte << RPU_6803_P10_PIN);
  gpio_put(RPU_6803_P24_PIN, 0);
  busy_wait_us_32(35);
  gpio_put(RPU_6803_P24_PIN, 1);
  busy_wait_us_32(150);
  sio_hw->gpio_out = (sio_hw->gpio_out & ~port1Mask) | ((uint32_t)(soundByte >> 4) << RPU_6803_P10_PIN);
  busy_wait_us_32(150);
  restore_interrupts(irqState);
}

// REVISION 402 HARDWARE
void RPU_SetAddressPinsDirection(boolean pinsOutput) {
  if (pinsOutput) sio_hw->gpio_oe_set = RPU_6803_HI_MASK;
  else sio_hw->gpio_oe_clr = RPU_6803_HI_MASK;
}

// REVISION 402 HARDWARE
void RPU_SetDataPinsDirection(boolean pinsOutput) {
  if (pinsOutput) sio_hw->gpio_oe_set = RPU_6803_AD_MASK;
  else sio_hw->gpio_oe_clr = RPU_6803_AD_MASK;
}

// REVISION 402 HARDWARE
// The board's power-on reset holds the PIAs in reset: wait for it to let go (up to 2 s)
void RPU_WaitForMPUReset() {
  unsigned long startTime = millis();
  while (!gpio_get(RPU_MPU_RESET_PIN) && (millis() - startTime) < 2000);
}

// REVISION 402 HARDWARE
// One mode-2 bus cycle, with interrupts held off: R/W, then the address out with AS high 150 ns, AS falls
// (the '373 latches A7-A0), AD turns round (a write puts its data out), E high 500 ns (the 6803's own E
// is about 560 ns), the read sampled at the end of it, E falls (the PIA latches a write), then let go.
// Measured on Strange Science 2026-11-09: 0 bad reads in 2988.
static byte RPU_BUS_FUNC(RPU_6803_BusCycle)(int address, boolean write, byte data) {
  uint32_t irqState = save_and_disable_interrupts();
  gpio_put(RPU_RW_PIN, !write);
  sio_hw->gpio_out = (sio_hw->gpio_out & ~(RPU_6803_AD_MASK | RPU_6803_HI_MASK)) |
                     RPU_6803_ADPins(address & 0xFF) | RPU_6803_HiPins((address >> 8) & 0xFF);
  sio_hw->gpio_oe_set = RPU_6803_AD_MASK;
  gpio_put(RPU_6803_AS_PIN, 1); RPU_6803_WaitNs(150);
  gpio_put(RPU_6803_AS_PIN, 0); RPU_6803_WaitNs(60);
  if (write) sio_hw->gpio_out = (sio_hw->gpio_out & ~RPU_6803_AD_MASK) | RPU_6803_ADPins(data);
  else sio_hw->gpio_oe_clr = RPU_6803_AD_MASK;
  RPU_6803_WaitNs(250);
  gpio_put(RPU_6803_E_PIN, 1); RPU_6803_WaitNs(500);
  uint32_t sample = sio_hw->gpio_in;
  gpio_put(RPU_6803_E_PIN, 0); RPU_6803_WaitNs(60);
  sio_hw->gpio_oe_clr = RPU_6803_AD_MASK;
  gpio_put(RPU_RW_PIN, 1);
  restore_interrupts(irqState);
  return RPU_6803_PinsToData(sample);
}

// REVISION 402 HARDWARE
// An address below $1000 with A5 and A6 both set selects both PIAs at once (they'd fight on a read): such
// a cycle is never run, and a read of it returns $FF
static inline boolean RPU_6803_BothPIAs(int address) { return (address & 0xF000) == 0 && (address & 0x60) == 0x60; }

void RPU_DataWrite(int address, byte data) {
  if (RPU_6803_BothPIAs(address)) return;
  RPU_6803_BusCycle(address, true, data);
}

// REVISION 402 HARDWARE
byte RPU_DataRead(int address) {
  if (RPU_6803_BothPIAs(address)) return 0xFF;
  return RPU_6803_BusCycle(address, false, 0);
}
#endif

extern "C" uint8_t _EEPROM_start;                                       // the EEPROM sector in flash
extern "C" void PinNode400_AudioHold(bool hold) __attribute__((weak));  // RPU400Audio: silence around it

// Saves EEPROM changes to flash: called from RPU_UpdateTimedSolenoidStack
void RPU400_SaveEEPROM(unsigned long curTime) {
  // Save EEPROM changes to flash every 5 s at most (commit() does nothing when nothing changed).
  // Writing flash stops interrupts for tens of ms, so only while no coil is firing. Here because
  // every game calls this each loop, through RPU_Update or (older games) directly.
  static unsigned long lastEEPROMCommit = 0;
  if ((curTime - lastEEPROMCommit) > 5000 && SolenoidStackFirst == SolenoidStackLast &&
      (CurrentSolenoidByte & 0x0F) == SOL_NONE) {
    lastEEPROMCommit = curTime;
    // Only when something changed (commit() would skip it anyway): writing flash pauses the core that
    // plays the sound, and a paused DAC pops, so the player goes silent around it
    if (EEPROM.length() && memcmp(EEPROM.getConstDataPtr(), &_EEPROM_start, EEPROM.length())) {
      if (PinNode400_AudioHold) PinNode400_AudioHold(true);
      EEPROM.commit();
      if (PinNode400_AudioHold) PinNode400_AudioHold(false);
    }
  }
}

#if (RPU_OS_HARDWARE_REV==400)
void InterruptService3();
// On the AVR an interrupt starts with interrupts masked, and RPU's handlers open a window with
// interrupts()/noInterrupts() where the IRQ may run. Arduino-pico's interrupts() is a stack, so each
// handler is wrapped in noInterrupts()/interrupts() to start masked the same way.
void RPU_TimerService_TIMER1_COMPA_vect();
static repeating_timer_t RPU_DisplayTimer;
static bool RPU_DisplayTimerCallback(repeating_timer_t *) {
  noInterrupts();
  RPU_TimerService_TIMER1_COMPA_vect();
  interrupts();
  return true;
}
static void RPU_IRQService() {
  noInterrupts();
  InterruptService3();
  interrupts();
}
void RPU_HookInterrupts() {
  // Timer1 on the Mega: 16 MHz / 1024 prescaler, compare match every (OCR1A + 1) ticks of 64 us
  add_repeating_timer_us(-64L * (RPU_OS_SOFTWARE_DISPLAY_INTERRUPT_INTERVAL + 1), RPU_DisplayTimerCallback, NULL, &RPU_DisplayTimer);
  // The MPU's IRQ (zero crossing, displays) may preempt the timer handler inside its windows, as on the AVR
  irq_set_priority(IO_IRQ_BANK0, PICO_HIGHEST_IRQ_PRIORITY);
  attachInterrupt(digitalPinToInterrupt(RPU_IRQ_PIN), RPU_IRQService, LOW);
}
#endif

#if (RPU_OS_HARDWARE_REV==401)
// Timer1 on the Mega: 16 MHz, no prescaler, compare match every (OCR1A + 1) ticks: 965.3 Hz for 16574.
// The handler starts with interrupts masked, as an AVR ISR does (see Rev 400's RPU_HookInterrupts).
void RPU_TimerService_TIMER1_COMPA_vect();
static repeating_timer_t RPU_WilliamsTimer;
static bool RPU_WilliamsTimerCallback(repeating_timer_t *) {
  noInterrupts();
  RPU_TimerService_TIMER1_COMPA_vect();
  interrupts();
  return true;
}
void RPU_SetupInterrupt() {
  add_repeating_timer_us(-(int64_t)(((INTERRUPT_OCR1A_COUNTER + 1) * 1000000ULL) / 16000000ULL), RPU_WilliamsTimerCallback, NULL, &RPU_WilliamsTimer);
}
#endif

#elif (RPU400_PART==3)
// ---------------------------------------------------------------- RPU.cpp: RPU_MPU_ARCHITECTURE 5 (Bally 6803, Rev 402)

// RPU_MPU_ARCHITECTURE == 5 (Bally 6803)
// The order and values come from the bring-up on Strange Science (2026-11-09) and the game's own reset
void RPU_6803_InitializePIAs() {
  // PIA1 (U11's place): PB solenoids out, CB2 high (the 74LS154 off until a solenoid fires);
  // PA display segments out, blank (bit 0 is the inverted h+j), CA2 low as the game sets it
  RPU_DataWrite(ADDRESS_U11_B_CONTROL, 0x3C);
  RPU_DataWrite(ADDRESS_U11_B, DEFAULT_SOLENOID_STATE);
  RPU_DataWrite(ADDRESS_U11_B_CONTROL, 0x38);
  RPU_DataWrite(ADDRESS_U11_B, 0xFF);
  RPU_DataWrite(ADDRESS_U11_B_CONTROL, 0x3C);
  CurrentSolenoidByte = DEFAULT_SOLENOID_STATE;
  RPU_DataWrite(ADDRESS_U11_A_CONTROL, 0x34);
  RPU_DataWrite(ADDRESS_U11_A, 0x01);
  RPU_DataWrite(ADDRESS_U11_A_CONTROL, 0x30);
  RPU_DataWrite(ADDRESS_U11_A, 0xFF);
  RPU_DataWrite(ADDRESS_U11_A_CONTROL, 0x34);
  // PIA0 (U10's place): PB switch returns in. CB2 (the lamp 4514s' strobe) goes low while PA is still an
  // input pulled high, latching lamp column 15 (unconnected)
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x30);
  RPU_DataWrite(ADDRESS_U10_B, 0x00);
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x34);
  // PA out: lamp banks inhibited (PA5-7 high), no switch strobe; CA2 high (displays shown);
  // CA1 flags the self-test switch (no IRQ: nothing pulls the 6803's IRQ1 line)
  RPU_DataWrite(ADDRESS_U10_A_CONTROL, 0x3C);
  RPU_DataWrite(ADDRESS_U10_A, 0xEF);
  RPU_DataWrite(ADDRESS_U10_A_CONTROL, 0x38);
  RPU_DataWrite(ADDRESS_U10_A, 0xFF);
  RPU_DataWrite(ADDRESS_U10_A_CONTROL, 0x3C);
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x3C);
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x34);
  RPU_DataRead(ADDRESS_U10_A);
  RPU_DataRead(ADDRESS_U10_B);
}

// RPU_MPU_ARCHITECTURE == 5
unsigned long RPU_TestPIAs() {
  unsigned long piaErrors = 0;
  // Bits 6-7 are the interrupt flags (CA1 self-test, CB1 zero crossing)
  if ((RPU_DataRead(ADDRESS_U10_A_CONTROL) & 0x3F) != 0x3C) piaErrors |= RPU_RET_U10_PIA_ERROR;
  if ((RPU_DataRead(ADDRESS_U10_B_CONTROL) & 0x3F) != 0x34) piaErrors |= RPU_RET_U10_PIA_ERROR;
  if ((RPU_DataRead(ADDRESS_U11_A_CONTROL) & 0x3F) != 0x34) piaErrors |= RPU_RET_U11_PIA_ERROR;
  if ((RPU_DataRead(ADDRESS_U11_B_CONTROL) & 0x3F) != 0x3C) piaErrors |= RPU_RET_U11_PIA_ERROR;
  return piaErrors;
}

// Bally 6803 displays: 7 segments plus a centre bar (its top and bottom halves, h and j, are one PIA line).
// a=0x01 b=0x02 c=0x04 d=0x08 e=0x10 f=0x20 g=0x40, bar=0x80. The characters the Bally 6803 games
// draw, recorded from Strange Science's own program (2026-11-10; owner: match the original). Lower case shows as upper case.
static const byte RPU_6803_Font[64] = {
  0x00, 0x00, 0x22, 0x00, 0x6D, 0x00, 0x00, 0x02, 0x39, 0x0F, 0x00, 0xC0, 0x00, 0x40, 0x00, 0x00,   //  !"#$%&'()*+,-./
  0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x67, 0x00, 0x00, 0x00, 0x48, 0x00, 0x53,   // 0123456789:;<=>?
  0x00, 0x77, 0xCF, 0x39, 0x8F, 0x79, 0x71, 0x6F, 0x76, 0x89, 0x1E, 0xF4, 0x38, 0xB7, 0x87, 0x3F,   // @ABCDEFGHIJKLMNO
  0x73, 0xEB, 0xC7, 0x6D, 0x81, 0x3E, 0x8E, 0xBE, 0xD2, 0x6E, 0x5B, 0x39, 0x00, 0x0F, 0x00, 0x08};  // PQRSTUVWXYZ[\]^_

static inline byte RPU_6803_Glyph(char c) {
  if (c >= 'a' && c <= 'z') c -= 32;
  if (c < 0x20 || c > 0x5F) return 0;
  return RPU_6803_Font[c - 0x20];
}

// RPU_MPU_ARCHITECTURE = 5
// Up to 7 characters on a player display (0-1 the left module, 2-3 the right one). With blankByLength,
// spaces and the positions after the text are dark.
byte RPU_SetDisplayText(int displayNumber, char *text, boolean blankByLength) {
  if (displayNumber < 0 || displayNumber > 3) return 0;
  byte length = 0, blank = 0;
  boolean ended = false;
  for (byte place = 0; place < RPU_OS_NUM_DIGITS; place++) {
    if (!ended && !text[place]) ended = true;   // never read past the end of a short string
    char c = ended ? ' ' : text[place];
    if (!ended) length++;
    DisplayText6803[displayNumber][place] = c;
    if (c != ' ') blank |= (0x01 << place);
  }
  DisplayIsText6803[displayNumber] = true;
  if (blankByLength) DisplayDigitEnable[displayNumber] = blank;
  else DisplayDigitEnable[displayNumber] = RPU_OS_ALL_DIGITS_MASK;
  return length;
}


// RPU_MPU_ARCHITECTURE == 5 (Bally 6803, the 400-IC: Rev 402)
// Everything runs from one 1 ms interrupt. Found on Strange Science, 2026-11-09 (firmware/rp400/ss-hwtest):
//  - switches: one column per interrupt: strobe it, wait RPU_6803_SWITCH_SETTLE_US for the returns
//    (56k / 390 pF) to let go of the other columns' charge, read; closed = 1. Column 6's strobe is PIA1 PB4.
//    (Strobing at the end of one interrupt and reading at the start of the next gave phantom closures
//    once many lamps were lit: the interrupt then runs long and the gap between the two shrinks.)
//  - lamps: at each AC half-cycle (phase A = P20 high) each lamp column is latched into the three 4514s
//    (PIA0 CB2) and the SCRs of the banks that are on are gated by dropping their INH (PA5-7). LED bulbs
//    draw too little to keep an SCR on, so the gating repeats every interrupt for the first 6.5 ms of the
//    8.3 ms half (never into the next half: the other phase's lamp shares the driver)
//  - solenoids: as on the -35, one solenoid stack entry per half-cycle, its number on PB0-3 (74LS154)
//  - displays: one digit of both modules per interrupt, in the game's own order, ~6 us between writes
//    (shorter strobes don't survive the cable to the displays)
#define RPU_6803_LAMP_GATE_US       20
#define RPU_6803_REGATE_US          6500
#define RPU_6803_DISPLAY_STEP_US    6
#define RPU_6803_SWITCH_SETTLE_US   120

volatile byte SwitchColumn6803 = 0;
volatile byte DisplayDigit6803 = 0;
volatile unsigned long ZeroCrossPasses6803 = 0;
volatile boolean PhaseA6803 = false;
volatile uint32_t PhaseEdgeUs6803 = 0;
volatile uint32_t RPU_6803_MaxTickUs = 0;    // the longest interrupt so far (for tuning)

// RPU_MPU_ARCHITECTURE == 5
// One switch column's debouncing and its solenoids, as the -35 code does for all of them at a zero crossing
static void RPU_6803_ProcessSwitchColumn(byte column, byte returns) {
  SwitchesMinus2[column] = SwitchesMinus1[column];
  SwitchesMinus1[column] = SwitchesNow[column];
  SwitchesNow[column] = returns;

  // A closure starting (off, on): fire its solenoid once now (bumpers, slings)
  byte startingClosures = SwitchesNow[column] & ~SwitchesMinus1[column];
  boolean immediateSolenoidFired = false;
  for (byte bitCount = 0; bitCount < 8 && startingClosures && !immediateSolenoidFired; bitCount++) {
    if (!(startingClosures & (0x01 << bitCount))) continue;
    byte switchNum = column * 8 + bitCount;
    for (int count = 0; count < NumGamePrioritySwitches; count++) {
      if (GameSwitches && GameSwitches[count].switchNum == switchNum) {
        PushToFrontOfSolenoidStack(GameSwitches[count].solenoid, 1);
        immediateSolenoidFired = true;
        break;
      }
    }
  }

  // A valid closure (off, on, on): the switch's solenoid, then the switch to the game
  immediateSolenoidFired = false;
  byte validClosures = SwitchesNow[column] & SwitchesMinus1[column] & ~SwitchesMinus2[column];
  for (byte bitCount = 0; bitCount < 8 && validClosures; bitCount++) {
    if (!(validClosures & (0x01 << bitCount))) continue;
    byte switchNum = column * 8 + bitCount;
    for (int count = 0; count < NumGameSwitches; count++) {
      if (GameSwitches && GameSwitches[count].switchNum == switchNum && GameSwitches[count].solenoid != SOL_NONE) {
        if (count < NumGamePrioritySwitches && !immediateSolenoidFired) {
          PushToFrontOfSolenoidStack(GameSwitches[count].solenoid, GameSwitches[count].solenoidHoldTime);
        } else {
          RPU_PushToSolenoidStack(GameSwitches[count].solenoid, GameSwitches[count].solenoidHoldTime);
        }
      }
    }
    PushToSwitchStack(switchNum);
  }
}

// RPU_MPU_ARCHITECTURE == 5
// Gate this half-cycle's lamps, column by column, then park the 4514s on column 15
static void RPU_6803_FireLamps(boolean phaseB) {
  byte firstByte = phaseB ? 6 : 0;
  unsigned long lampCycles = ZeroCrossPasses6803 / 2;   // each lamp gets one half of each AC cycle
  for (byte column = 0; column < 15; column++) {
    byte banksOn = 0;
    byte lampBit = 0x01 << (column & 0x07);
    for (byte bank = 0; bank < 3; bank++) {
      byte lampByte = firstByte + bank * 2 + (column >> 3);
      byte state = LampStates[lampByte];   // a 1 is off
      if (lampCycles % DimDivisor1) state |= LampDim1[lampByte];
      if (lampCycles % DimDivisor2) state |= LampDim2[lampByte];
#if defined(RPU_OS_USE_LAMP_OVERLAYS)
      if (UseLampsOffOverlay) state |= LampsOffOverlay[lampByte];
      if (UseLampsOnOverlay) state &= LampsOnOverlay[lampByte];
#endif
      if (!(state & lampBit)) banksOn |= (0x01 << bank);
    }
    if (!banksOn) continue;
    RPU_DataWrite(ADDRESS_U10_A, 0xE0 | column);
    RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x3C);
    RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x34);
    RPU_DataWrite(ADDRESS_U10_A, ((~banksOn & 0x07) << 5) | column);
    delayMicroseconds(RPU_6803_LAMP_GATE_US);
    RPU_DataWrite(ADDRESS_U10_A, 0xE0 | column);
  }
  RPU_DataWrite(ADDRESS_U10_A, 0xEF);
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x3C);
  RPU_DataWrite(ADDRESS_U10_B_CONTROL, 0x34);
}

// RPU_MPU_ARCHITECTURE == 5
// At each zero crossing: the next momentary solenoid (or none), and a continuous bit's timed revert
static void RPU_6803_ZeroCrossSolenoids() {
  if (NumCyclesBeforeRevertingSolenoidByte != 0) {
    NumCyclesBeforeRevertingSolenoidByte -= 1;
    if (NumCyclesBeforeRevertingSolenoidByte == 0) {
      CurrentSolenoidByte |= RevertSolenoidBit;
      RevertSolenoidBit = 0x00;
    }
  }
  byte solenoid = PullFirstFromSolenoidStack();
  if (solenoid == SOLENOID_STACK_EMPTY || solenoid > SOL_NONE) solenoid = SOL_NONE;
  CurrentSolenoidByte = (CurrentSolenoidByte & 0xE0) | solenoid;
  // CB2 low enables the 74LS154: high before the number goes back to 15, low after a new number is out
  if (solenoid == SOL_NONE) RPU_DataWrite(ADDRESS_U11_B_CONTROL, 0x3C);
  RPU_DataWrite(ADDRESS_U11_B, CurrentSolenoidByte);
  if (solenoid != SOL_NONE) RPU_DataWrite(ADDRESS_U11_B_CONTROL, 0x34);
  SolenoidByteChanged = false;
}

// RPU_MPU_ARCHITECTURE == 5
// The segments for one place of a module (row 0 = left), in PIA1 PA's form: bits 1-7 = a-g, bit 0 = the
// centre bar, inverted
static byte RPU_6803_Segments(byte row, byte place) {
  byte display = row * 2 + place / 7, digit = place % 7;
  if (!((DisplayDigitEnable[display] >> digit) & 0x01)) return 0x01;
  char c = DisplayIsText6803[display] ? DisplayText6803[display][digit] : ('0' + DisplayDigits[display][digit] % 10);
  byte glyph = RPU_6803_Glyph(c);
  return ((glyph & 0x7F) << 1) | ((glyph & 0x80) ? 0x00 : 0x01);
}

static inline void RPU_6803_DisplayWrite(int address, byte data) {
  RPU_DataWrite(address, data);
  delayMicroseconds(RPU_6803_DISPLAY_STEP_US);
}

// RPU_MPU_ARCHITECTURE == 5
// The game's order (its timer interrupt): blank (CA2 low lets the 4502 pass PA0/PA1), clear both modules'
// latches, the right module on PA1, the left one and the digit select on PA0, the commas (PIA1 PA again,
// unlatched: none), show. Digit select d shows place (20 - d) % 14 counting from the left (measured).
static void RPU_6803_ShowDigit(byte digitSelect) {
  byte place = (20 - digitSelect) % 14, high = digitSelect << 4;
  RPU_6803_DisplayWrite(ADDRESS_U10_A, 0xEF);
  RPU_6803_DisplayWrite(ADDRESS_U10_A_CONTROL, 0x34);
  RPU_6803_DisplayWrite(ADDRESS_U11_A, 0x01);
  RPU_6803_DisplayWrite(ADDRESS_U10_A, 0xFC);
  RPU_6803_DisplayWrite(ADDRESS_U10_A, 0xFF);
  RPU_6803_DisplayWrite(ADDRESS_U11_A, RPU_6803_Segments(1, place));
  RPU_6803_DisplayWrite(ADDRESS_U10_A, 0x0D);
  RPU_6803_DisplayWrite(ADDRESS_U10_A, 0x0F);
  RPU_6803_DisplayWrite(ADDRESS_U11_A, RPU_6803_Segments(0, place));
  RPU_6803_DisplayWrite(ADDRESS_U10_A, high | 0x0E);
  RPU_6803_DisplayWrite(ADDRESS_U10_A, high | 0x0F);
  RPU_6803_DisplayWrite(ADDRESS_U11_A, 0x00);
  RPU_6803_DisplayWrite(ADDRESS_U10_A_CONTROL, 0x3C);
  RPU_DataWrite(ADDRESS_U10_A, 0xE0);
}

// INTERRUPT SERVICE ROUTINE
// RPU_MPU_ARCHITECTURE == 5, every 1 ms
ISR(TIMER1_COMPA_vect) {
  // Nothing while the board's reset holds the PIAs
  if (!gpio_get(RPU_MPU_RESET_PIN)) return;

  uint32_t tickStart = time_us_32();

  // 1. One switch column: strobe, settle, read, strobe off
  byte column = SwitchColumn6803;
  if (column < NUM_SWITCH_BYTES_ON_U10_PORT_A) {
    RPU_DataWrite(ADDRESS_U10_A, 0xE0 | (0x01 << column));
  } else {
    RPU_DataWrite(ADDRESS_U10_A, 0xE0);
    RPU_DataWrite(ADDRESS_U11_B, (CurrentSolenoidByte & 0xEF) | ST5_CONTINUOUS_SOLENOID_BIT);
  }
  delayMicroseconds(RPU_6803_SWITCH_SETTLE_US);
  byte returns = RPU_DataRead(ADDRESS_U10_B) ^ SwitchInverter[column];
  if (column == 5 || SolenoidByteChanged) {
    RPU_DataWrite(ADDRESS_U11_B, CurrentSolenoidByte & 0xEF);
    SolenoidByteChanged = false;
  }
  RPU_DataWrite(ADDRESS_U10_A, 0xE0);
  RPU_6803_ProcessSwitchColumn(column, returns);
  SwitchColumn6803 = (column + 1) % NUM_SWITCH_BYTES;

  // 2. The self-test switch (PIA0 CA1's flag; reading PA clears it)
  if (RPU_DataRead(ADDRESS_U10_A_CONTROL) & 0x80) {
    PushToSwitchStack(SW_SELF_TEST_SWITCH);
    RPU_DataRead(ADDRESS_U10_A);
  }

  // 3. Zero crossings (P20 changes): solenoids and this half's lamps; the lamps again inside the half
  boolean phaseA = gpio_get(RPU_6803_P20_PIN);
  uint32_t now = time_us_32();
  if (phaseA != PhaseA6803) {
    PhaseA6803 = phaseA;
    PhaseEdgeUs6803 = now;
    ZeroCrossPasses6803 += 1;
    RPU_6803_ZeroCrossSolenoids();
    RPU_6803_FireLamps(!phaseA);
  } else if ((now - PhaseEdgeUs6803) < RPU_6803_REGATE_US) {
    RPU_6803_FireLamps(!phaseA);
  }

  // 4. One display digit
  RPU_6803_ShowDigit(DisplayDigit6803);
  DisplayDigit6803 = (DisplayDigit6803 + 1) % 14;

  uint32_t tickUs = time_us_32() - tickStart;
  if (tickUs > RPU_6803_MaxTickUs) RPU_6803_MaxTickUs = tickUs;
}

// RPU_MPU_ARCHITECTURE == 5
// As Rev 401: the AVR's timer interrupt becomes a repeating alarm, the handler masked as an AVR ISR
static repeating_timer_t RPU_6803Timer;
static bool RPU_6803TimerCallback(repeating_timer_t *) {
  noInterrupts();
  RPU_TimerService_TIMER1_COMPA_vect();
  interrupts();
  return true;
}

// RPU_MPU_ARCHITECTURE == 5
unsigned long RPU_InitializeMPU6803(unsigned long initOptions, byte creditResetSwitch) {
  (void)creditResetSwitch;
  // The 400-IC takes the 6803's place, so there's no original game to hand over to (that needs the 6803
  // back in its socket): RPU runs whatever was asked, as if a selector switch were set to RPU
  unsigned long retResult = RPU_RET_SELECTOR_SWITCH_ON;

  // The RP2350 keeps "EEPROM" in flash (see Rev 400)
  if (EEPROM.length() == 0) EEPROM.begin(4096);
  RPU_InitBusPins();
  RPU_WaitForMPUReset();
  delay(100);

  RPU_ClearVariables();
  RPU_6803_InitializePIAs();
  if (initOptions & RPU_CMD_PERFORM_MPU_TEST) retResult |= RPU_TestPIAs();

  PhaseA6803 = gpio_get(RPU_6803_P20_PIN);
  PhaseEdgeUs6803 = time_us_32();
  add_repeating_timer_us(-1000, RPU_6803TimerCallback, NULL, &RPU_6803Timer);
  return retResult;
}

#endif
#undef RPU400_PART
