// RPU400Audio: the RPU Rev 400 WAV player (RP2350, SD card, I2S DAC).
// Copyright (c) 2026 John Turner (wifijt)
// SPDX-License-Identifier: MIT (the full text is in LICENSE-RPU400Audio.txt)
//
// It speaks Dick Hamill's RPU Sound Player serial protocol (RPU-SP), a superset of the WAV Trigger's:
// RetroPinUpgrade/RPU-Sound-Player, "RPU-SP API.md", WFPSerial.c and WAVFilePlayer.c (commit ad25dc7).
// The command and reply layouts, the constants and the playback rules here follow that code, which is
// Copyright (c) 2026 RetroPinUpgrade, MIT licensed; its notice is in LICENSE-RPU400Audio.txt as well.
#include "RPU_Config.h"
#include "RPU400Audio.h"

#if ((RPU_OS_HARDWARE_REV==400) || (RPU_OS_HARDWARE_REV==401) || (RPU_OS_HARDWARE_REV==402)) && defined(ARDUINO_ARCH_RP2040) && !defined(PINNODE_HOST_BUILD)
#include <SPI.h>
#include <SdFat.h>
#include <I2S.h>
#include <pico/util/queue.h>
#include "hardware/structs/qmi.h"     // the game slot we were started from (launchedSlot)
#include <algorithm>
#include <stdarg.h>
#include <vector>

namespace {
const int SD_MISO = 40, SD_CS = 41, SD_SCK = 42, SD_MOSI = 43;
const int I2S_BCK = 44, I2S_DIN = 46;   // WSEL is BCK + 1
const uint32_t OUT_RATE = 44100;
// The WAV Trigger plays every file at 44.1 kHz whatever its header says, and games' sounds were tuned by
// ear on it (a 48 kHz file plays a little slow, a 22 kHz one twice as fast). Same here, unless a game
// defines RPU400_AUDIO_USE_FILE_RATE to play each file at its own rate. (RPU-SP refuses files that
// aren't 44.1 kHz; the 400 plays them.)
// A file op's reply data (LIST, READ): the link's bulk frame, from the PinNode library when it's there
#if __has_include(<PinNodeBulk.h>)
#include <PinNodeBulk.h>
const unsigned FILE_CHUNK = BULK_DATA;
#else
const unsigned FILE_CHUNK = 4096;
#endif
const int VOICES = 14;                   // as the WAV Trigger and RPU-SP
const int BUF_FRAMES = 4096;             // per voice, stereo: 93 ms
const int READ_FRAMES = 1024;
const int BLOCK = 64;                    // frames mixed at a time
const int MAX_TRACKS = 4096;             // as RPU-SP (MAX_SUPPORTED_TRACKS)

// ---------------------------------------------------------------- the protocol (RPU-SP, WFPSerial.c)
// Packets: SOM1 SOM2 length(the whole packet) command data... EOM, little-endian
const uint8_t SOM1 = 0xF0, SOM2 = 0xAA, EOM = 0x55;
enum {
  CMD_GET_VERSION = 0x01, CMD_GET_SYS_INFO = 0x02, CMD_TRACK_CONTROL = 0x03, CMD_STOP_ALL = 0x04,
  CMD_MAIN_VOLUME = 0x05, CMD_GET_STATUS = 0x07, CMD_TRACK_VOLUME = 0x08, CMD_AMP_POWER = 0x09,
  CMD_TRACK_FADE = 0x0A, CMD_RESUME_ALL_SYNC = 0x0B, CMD_SAMPLERATE_OFFSET = 0x0C, CMD_TRACK_CONTROL_EX = 0x0D,
  CMD_SET_REPORTING = 0x0E, CMD_SET_TRIGGER_BANK = 0x0F,
  CMD_PLAY_EX = 0x60, CMD_CLASS_GAIN = 0x61, CMD_DUCK_RULE = 0x62, CMD_LOOP_POINTS = 0x63, CMD_GET_SOUNDTRACK_FOLDERS = 0x64,
  CMD_STOP_CLASS = 0x65, CMD_SET_EVENTS_FLAGS = 0x66, CMD_SET_SOUNDTRACK_FOLDER = 0x67, CMD_GET_NUM_LOOPS = 0x68,
  CMD_GET_LOOP_POINTS = 0x69, CMD_SYNTH_CONTROL = 0x70,
};
enum { RSP_VERSION_STRING = 0x81, RSP_SYSTEM_INFO = 0x82, RSP_STATUS = 0x83, RSP_TRACK_REPORT = 0x84, RSP_EVENT = 0x8A,
       RSP_SOUNDTRACK = 0x8B, RSP_LOOP_REPORT = 0x8C, RSP_SYNTH_RESPONSE = 0x8F };
const uint8_t EXAMPLE_PRIORITY = 200;    // RPU-SP plays a soundtrack's example as an SFX at 200
// Track Control codes (0x03 / 0x0D)
enum { TRK_PLAY_SOLO, TRK_PLAY_POLY, TRK_PAUSE, TRK_RESUME, TRK_STOP, TRK_LOOP_ON, TRK_LOOP_OFF, TRK_LOAD };
// Sound classes (RPU-SP numbering). A WAV Trigger play is an SFX at priority 128.
enum { CLASS_SFX = 0, CLASS_CALLOUT = 1, CLASS_MUSIC = 2, NUM_CLASSES = 3, CLASS_NONE = 0xFF };
const uint8_t WT_PRIORITY = 128;
// Play Ex flags (0x60)
enum { PX_LOOP = 0x01, PX_LOCK = 0x02, PX_SOLO_IN_CLASS = 0x04, PX_WAIT_FOR_BAR = 0x08, PX_CROSSFADE = 0x10,
       PX_REPLACE_EARLIER = 0x20, PX_PAUSE = 0x40 };
const uint16_t CROSSFADE_MS = 500;       // RPU-SP's crossfade, out and in
// Loop Points flags (0x63)
enum { LP_START_PLAYBACK = 0x01, LP_START_AT_TOP = 0x02, LP_PLAY_THROUGH_END = 0x04, LP_ALERT_EACH_LOOP = 0x08,
       LP_USE_TUID = 0x10, LP_UPDATE_COUNT_ONLY = 0x20, LP_UPDATE_NEXT_ONLY = 0x40, LP_NEXT_IS_TUID = 0x80 };
const uint8_t LOOP_FOREVER = 0xFF;
const uint32_t NO_POINT = 0xFFFFFFFF;
// Events (0x8A) and their bits in 0x66's mask
enum { EVT_TRACK_FINISHED = 1, EVT_LOOPING, EVT_MUSIC_CHANGED, EVT_DUCKING_CHANGE, EVT_STARTED, EVT_STAGED_PAUSED };
const uint8_t EVT_MASK[7] = {0, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20};
const int CALLOUT_QUEUE = 8;
const uint32_t TUID_BASE = 0x00010000UL;
const int GAIN_MIN_DB = -70, GAIN_MAX_DB = 10;

// Splits a byte stream into packets of 5 to 128 bytes, as RPU-SP does
struct Framer {
  uint8_t pkt[128];
  int got = 0, len = 0;
  bool take(uint8_t b) {                 // true: pkt holds a whole packet, len long
    if (got == 0) { if (b == SOM1) pkt[got++] = b; return false; }
    if (got == 1) {
      if (b == SOM2) pkt[got++] = b;
      else got = b == SOM1 ? 1 : 0;      // F0 F0 AA: the second F0 starts the packet
      return false;
    }
    if (got == 2) {
      if (b < 5 || b > sizeof pkt) { got = 0; return false; }
      len = b; pkt[got++] = b; return false;
    }
    pkt[got++] = b;
    if (got < len) return false;
    got = 0;
    return b == EOM;
  }
};

// ---------------------------------------------------------------- between the cores
// Core 0 (the game's side) decides everything a game can ask about: which voice, its class, priority and
// TUID, what's queued. Core 1 (the player) is told what to play on which voice, and says when a voice ends.
enum { M_START = 1, M_STOP, M_PAUSE, M_RESUME, M_LOOP, M_VOLUME, M_FADE, M_MASTER, M_PIP, M_CLASS_GAIN, M_DUCK_RULE,
       M_LOOP_POINTS };
// M_START's flag bits
enum { START_PAUSED = 1, START_LOOP = 2, START_WAIT_FOR_BAR = 4 };
// 0x63's numbers, for M_LOOP_POINTS (A and B in 1/44100 s; the margins and fades in ms)
struct LoopSet { uint8_t flags, loops, lpp; uint16_t fadeInMs, fadeOutMs, marginMs; uint32_t a, b, next; };
// M_FADE's flag bits
enum { FADE_STOP = 1, FADE_STEP_DOWN = 2 };   // stop at the end; a step of at least -1 (stop-class and crossfade)
struct Msg {
  uint8_t op, v, gen;                    // the voice, and core 0's number for this start of it
  uint8_t flag;                          // M_START: START_ bits; M_LOOP: on; M_FADE: FADE_ bits; M_DUCK_RULE: ducking class
  uint8_t cls;                           // M_START, M_CLASS_GAIN; M_DUCK_RULE: the ducked class
  uint16_t track;
  uint16_t ms;                           // M_FADE, M_CLASS_GAIN; M_START: fade in from silence; M_DUCK_RULE: attack
  uint16_t ms2;                          // M_DUCK_RULE: release
  int32_t gainQ16;                       // dB in Q16: M_START, M_VOLUME, M_FADE (target), M_MASTER, M_PIP, M_CLASS_GAIN;
                                         // M_DUCK_RULE: whole dB
  uint32_t tuid;                         // M_START
  LoopSet loop;                          // M_LOOP_POINTS
  char path[48];                         // M_START: a file by its path (the app's preview), else ""
};
// a voice ended; a class's ducking changed (v = the class, data = on); a voice's loop alert (data = loops left);
// a paused voice started at the music's bar or as the next track
enum { N_ENDED = 1, N_DUCK, N_LOOPING, N_STARTED };
struct Note { uint8_t kind, v, gen, data; };

queue_t toPlayer;                        // core 0 -> 1: Msg
queue_t fromPlayer;                      // core 1 -> 0: Note
volatile bool started = false;
volatile bool indexReady = false;        // core 1 has listed the card: present[] is good
uint8_t present[MAX_TRACKS / 8 + 1];     // the card's tracks
volatile uint8_t altCount = 0;           // AltSoundtrack folders (0x64 says one more: soundtrack 0)
// soundtrack.ini's loops for the soundtrack playing (0x68 / 0x69)
struct StoredLoop { uint16_t track; uint8_t loopNum, lpp; uint32_t a, b; };
const int MAX_STORED_LOOPS = 128;
StoredLoop loopTable[2][MAX_STORED_LOOPS];  // core 1 fills one while core 0 may read the other
volatile uint16_t loopCount[2];
volatile uint8_t loopLive = 0;           // the table core 0 reads (0x68 / 0x69)
// 0x67 from core 0, which waits for it: switch soundtracks and/or find the soundtrack's preview
struct FolderJob {
  volatile uint8_t state;                // 0 idle, 1 for core 1, 2 done
  uint8_t action, folder;
  bool rebuild;                          // switch to it (core 0 has stopped every voice)
  uint8_t kind;                          // the preview: 0 none, 1 track (play it as usual), 2 a file by its path
  uint16_t track;
  char path[48];
};
FolderJob folderJob;
enum { ST_SWITCH = 0x01, ST_PASSTHROUGH = 0x02, ST_PREVIEW = 0x80 };
volatile uint16_t trackCount = 0;        // how many (0x82)
volatile uint32_t dropsIn = 0;

// Files on the card (PinNode 400 bulk mode, the owner's own sounds over the LAN): the link on core 0
// hands each op to core 1, which owns the card, and waits for it
struct FileJob {
  volatile uint8_t state;                // 0 idle, 1 for core 1, 2 done
  uint8_t op;
  char name[48];
  uint32_t a0, a1;
  const uint8_t *data;
  unsigned len;
  uint8_t *out;
  unsigned outLen;
  uint32_t r0, r1;
  int status;
};
FileJob job;
volatile bool fileSession = false;       // sounds paused while files change
volatile bool silenced = false;          // the node is about to halt the RP (an update): no more sound

// ---------------------------------------------------------------- core 0: the game's side
// Core 0 hands out the voices and answers the game's questions itself, so "is it playing?" is right the
// moment the game has asked for a track. Asked over to core 1, the game's loop sees "not playing" before
// core 1 has started it, and starts it again, thousands of times (the WAV Trigger has the same race; the
// Mega's loop is slow enough to hide it). The voice table, classes, priorities, TUIDs and the callout queue
// all live here, following RPU-SP's WAVFilePlayer.c; core 1 only plays.
struct Slot {
  bool active, locked, paused;
  bool waitBar;                          // staged for the music's next bar
  bool reportedOn;                       // the game has had its 0x84 "playing"
  bool justFreed;                        // stopped by this packet: RPU-SP's STOPPING, not free until the packet is done
  uint16_t track;
  uint8_t gen, cls, prio;
  uint32_t order, tuid;
};
// The app's preview (PinNode400_Preview): a file from the card by its path, on a voice of its own,
// never reported to the game
const uint16_t PREVIEW_TRACK = 0xFFFF;
volatile bool previewFailed = false;     // core 1: the preview's file didn't open
volatile bool previewOpened = false;     // core 1: it opened and plays (reported once)
volatile int previewEnd = 0;             // core 0: PINNODE_PREVIEW_ENDED / _NO_FILE once it's over
Slot slot[VOICES];
uint32_t slotOrder = 0;
uint32_t nextTuid = TUID_BASE;
bool reporting = false;
uint8_t eventMask[NUM_CLASSES];          // 0x66, per class
struct Callout { bool inUse; uint16_t track; uint8_t flags; int16_t gainDb; uint8_t prio; };
Callout calloutQueue[CALLOUT_QUEUE];     // callouts waiting for the one playing
bool calloutEnded = false;               // a callout voice stopped: the next may start (after this packet)
uint8_t outBuf[1024];                    // replies for the game to read
int outHead = 0, outCount = 0;
Framer fromGame;

uint32_t newTuid() {
  uint32_t id = nextTuid++;
  if (nextTuid < TUID_BASE) nextTuid = TUID_BASE;
  return id;
}

void reply(const uint8_t *msg, uint8_t n) {           // msg = code + data
  if (outCount + n + 4 > (int)sizeof outBuf) return;
  uint8_t pkt[132] = {SOM1, SOM2, (uint8_t)(n + 4)};
  memcpy(pkt + 3, msg, n);
  pkt[n + 3] = EOM;
  for (int i = 0; i < n + 4; i++) outBuf[(outHead + outCount++) % sizeof outBuf] = pkt[i];
}

// 0x84: the track counted from 0, the voice, 1 playing / 0 stopped
void report(int v, bool on) {
  Slot &s = slot[v];
  if (on) s.reportedOn = true;
  if (!reporting || s.track == PREVIEW_TRACK || s.track == 0) return;   // the app's preview isn't the game's
  uint16_t t = s.track - 1;
  uint8_t m[5] = {RSP_TRACK_REPORT, (uint8_t)t, (uint8_t)(t >> 8), (uint8_t)v, (uint8_t)on};
  reply(m, 5);
}

// 0x8A: event, track, TUID, class, [data], when the game asked for it in that class (0x66)
void event(uint8_t id, uint16_t track, uint32_t tuid, uint8_t cls, bool hasData = false, uint8_t data = 0) {
  if (cls >= NUM_CLASSES || !(eventMask[cls] & EVT_MASK[id])) return;
  uint8_t m[10] = {RSP_EVENT, id, (uint8_t)track, (uint8_t)(track >> 8), (uint8_t)tuid, (uint8_t)(tuid >> 8),
                   (uint8_t)(tuid >> 16), (uint8_t)(tuid >> 24), cls, data};
  reply(m, hasData ? 10 : 9);
}
void slotEvent(uint8_t id, int v) { event(id, slot[v].track, slot[v].tuid, slot[v].cls); }

void post(Msg &m) {
  if (!queue_try_add(&toPlayer, &m)) dropsIn++;      // core 1 stuck
}
void postVoice(uint8_t op, int v, uint8_t flag = 0, int32_t gainQ16 = 0, uint16_t ms = 0) {
  Msg m = {};
  m.op = op; m.v = v; m.gen = slot[v].gen; m.flag = flag; m.gainQ16 = gainQ16; m.ms = ms;
  post(m);
}

// A voice is over, as far as the game is concerned, and core 1 stops it. How RPU-SP tells the game
// depends on why: most stops send the 0x84 "stopped" and a FINISHED event, a few only the 0x84, and a
// voice taken by a higher priority sound goes without a word.
enum { TELL_FINISHED, TELL_REPORT, TELL_NOTHING };
void freeSlot(int v, int tell = TELL_FINISHED, bool tellPlayer = true, bool now = false) {
  Slot &s = slot[v];
  if (!s.active) return;
  if (tell != TELL_NOTHING) report(v, false);
  if (tell == TELL_FINISHED) slotEvent(EVT_TRACK_FINISHED, v);
  s.active = false;
  s.justFreed = !now;
  if (s.cls == CLASS_CALLOUT) calloutEnded = true;
  if (s.track == PREVIEW_TRACK) previewEnd = previewFailed ? 6 : 5;   // NO_FILE : ENDED
  if (tellPlayer) postVoice(M_STOP, v);
}

bool onCard(uint16_t track) {
  return track && (!indexReady || (track <= MAX_TRACKS && (present[track / 8] & (1 << (track % 8)))));
}

int32_t dbQ16(int db) {
  if (db < GAIN_MIN_DB) db = GAIN_MIN_DB;
  if (db > GAIN_MAX_DB) db = GAIN_MAX_DB;
  return (int32_t)db * 65536;
}

// sounding: on a voice and not held (paused or staged)
bool classPlaying(uint8_t cls) {
  for (auto &s : slot) if (s.active && s.cls == cls && !s.paused && !s.waitBar) return true;
  return false;
}

// Starts a track (or the preview's file) on voice v: core 0's record first, then core 1 is told
void startOn(int v, uint16_t track, uint8_t cls, uint8_t prio, uint8_t flags, int gainDb, const char *path,
             uint16_t fadeInMs = 0) {
  Slot &s = slot[v];
  bool paused = flags & (PX_PAUSE | PX_WAIT_FOR_BAR);
  s.active = true; s.locked = flags & PX_LOCK; s.paused = paused; s.reportedOn = false; s.justFreed = false;
  s.waitBar = flags & PX_WAIT_FOR_BAR;
  s.track = track; s.cls = cls; s.prio = prio; s.gen++; s.order = slotOrder++;
  s.tuid = newTuid();
  Msg m = {};
  m.op = M_START; m.v = v; m.gen = s.gen; m.cls = cls; m.track = track; m.gainQ16 = dbQ16(gainDb);
  m.ms = fadeInMs; m.tuid = s.tuid;
  m.flag = (flags & PX_PAUSE ? START_PAUSED : 0) | (flags & PX_LOOP ? START_LOOP : 0) |
           (flags & PX_WAIT_FOR_BAR ? START_WAIT_FOR_BAR : 0);
  if (path) strlcpy(m.path, path, sizeof m.path);
  post(m);
  if (paused) { slotEvent(EVT_STAGED_PAUSED, v); return; }
  report(v, true);
  slotEvent(EVT_STARTED, v);
  if (cls == CLASS_MUSIC) slotEvent(EVT_MUSIC_CHANGED, v);
}

// 0x04, and RPU-SP's play-solo: every voice now, and the callout queue
void stopAll() {
  for (int v = 0; v < VOICES; v++) freeSlot(v, TELL_FINISHED, true, true);
  for (auto &c : calloutQueue) c.inUse = false;
}

// RPU-SP's voice choice (AllocateVoiceSlot): a free voice; else an SFX takes the unlocked SFX voice of the
// lowest priority below its own; a callout or music takes any unlocked SFX voice. -1: none.
int voiceFor(uint8_t cls, uint8_t prio) {
  for (int i = 0; i < VOICES; i++) if (!slot[i].active && !slot[i].justFreed) return i;
  int victim = -1;
  if (cls == CLASS_SFX) {
    uint8_t lowest = prio;
    for (int i = 0; i < VOICES; i++)
      if (slot[i].active && slot[i].cls == CLASS_SFX && !slot[i].locked && slot[i].prio < lowest) { lowest = slot[i].prio; victim = i; }
  } else {
    for (int i = 0; i < VOICES && victim < 0; i++)
      if (slot[i].active && slot[i].cls == CLASS_SFX && !slot[i].locked) victim = i;
  }
  if (victim >= 0) freeSlot(victim, TELL_NOTHING, true, true);   // taken over: no report (as RPU-SP)
  return victim;
}

// A WAV Trigger play (0x03 / 0x0D): an SFX at priority 128. When every voice is busy the oldest unlocked one
// gives way, as on the WAV Trigger (RPU-SP drops the new sound instead).
void startTrack(uint8_t code, uint16_t track, bool lock, const char *path = nullptr) {
  if (track != PREVIEW_TRACK && !onCard(track)) return;
  if (code == TRK_PLAY_SOLO) stopAll();
  int v = -1;
  for (int i = 0; i < VOICES && v < 0; i++) if (!slot[i].active && !slot[i].justFreed) v = i;
  if (v < 0) {
    for (int i = 0; i < VOICES; i++)
      if (slot[i].active && !slot[i].locked && (v < 0 || slot[i].order < slot[v].order)) v = i;
    if (v < 0) return;
    freeSlot(v, TELL_REPORT, true, true);
  }
  uint8_t flags = (lock ? PX_LOCK : 0) | (code == TRK_LOAD ? PX_PAUSE : 0);
  startOn(v, track, track == PREVIEW_TRACK ? CLASS_NONE : CLASS_SFX, WT_PRIORITY, flags, 0, path);
}

void enqueueCallout(uint16_t track, uint8_t flags, int16_t gainDb, uint8_t prio) {
  int at = -1;
  for (int i = 0; i < CALLOUT_QUEUE && at < 0; i++) if (!calloutQueue[i].inUse) at = i;
  if (at < 0) {                                        // full: the lowest below this one gives way
    uint8_t lowest = prio;
    for (int i = 0; i < CALLOUT_QUEUE; i++) if (calloutQueue[i].prio < lowest) { lowest = calloutQueue[i].prio; at = i; }
  }
  if (at >= 0) calloutQueue[at] = {true, track, flags, gainDb, prio};
}

// 0x60 Play Ex, RPU-SP's WAVFile_PlayEx
void playEx(uint16_t track, uint8_t cls, uint8_t flags, int16_t gainDb, uint8_t prio) {
  if (cls >= NUM_CLASSES) return;
  // a callout waits for one of the same or higher priority, and replaces a lower one
  if (cls == CLASS_CALLOUT && !(flags & PX_PAUSE)) {
    for (int v = 0; v < VOICES; v++) {
      Slot &s = slot[v];
      if (!s.active || s.cls != CLASS_CALLOUT || s.paused) continue;
      if (s.prio >= prio) { enqueueCallout(track, flags, gainDb, prio); return; }
      freeSlot(v, TELL_REPORT);
    }
  }
  if (flags & PX_REPLACE_EARLIER)
    for (int v = 0; v < VOICES; v++) if (slot[v].active && slot[v].track == track) freeSlot(v, TELL_REPORT);
  // music replaces music (unless it's staged or waits for the bar); solo-in-class clears its class
  bool crossfade = false;
  if ((flags & PX_SOLO_IN_CLASS) || (cls == CLASS_MUSIC && !(flags & (PX_PAUSE | PX_WAIT_FOR_BAR)))) {
    for (int v = 0; v < VOICES; v++) {
      Slot &s = slot[v];
      if (!s.active || s.cls != cls || s.paused) continue;
      if ((flags & PX_CROSSFADE) && (flags & PX_SOLO_IN_CLASS)) {
        postVoice(M_FADE, v, FADE_STOP | FADE_STEP_DOWN, GAIN_MIN_DB * 65536, CROSSFADE_MS);
        crossfade = true;
      } else {
        freeSlot(v, TELL_REPORT);
      }
    }
  }
  if (!onCard(track)) return;
  int v = voiceFor(cls, prio);
  if (v < 0) return;
  startOn(v, track, cls, prio, flags, gainDb, nullptr, crossfade && !(flags & PX_PAUSE) ? CROSSFADE_MS : 0);
}

// The next queued callout, best priority first, once no callout sounds (RPU-SP's PopNextCallout)
void popNextCallout() {
  calloutEnded = false;
  if (classPlaying(CLASS_CALLOUT)) return;
  int best = -1;
  for (int i = 0; i < CALLOUT_QUEUE; i++)
    if (calloutQueue[i].inUse && (best < 0 || calloutQueue[i].prio > calloutQueue[best].prio)) best = i;
  if (best < 0) return;
  Callout c = calloutQueue[best];
  calloutQueue[best].inUse = false;
  if (!onCard(c.track)) return;
  int v = voiceFor(CLASS_CALLOUT, c.prio);
  if (v >= 0) startOn(v, c.track, CLASS_CALLOUT, c.prio, c.flags, c.gainDb, nullptr);
}

// what's left once a packet (or core 1's news) has been dealt with: the stopped voices are free (RPU-SP
// frees its STOPPING voices in WAVFile_RefillVoices), then the next callout may start
void settle() {
  for (auto &s : slot) s.justFreed = false;
  if (calloutEnded) popNextCallout();
}

// a paused or staged voice plays now: core 1 started it (the bar, a next track), or 0x63 did
void slotStarted(int v) {
  Slot &s = slot[v];
  if (!s.paused && !s.waitBar) return;
  s.paused = s.waitBar = false;
  report(v, true);
  slotEvent(EVT_STARTED, v);
  if (s.cls == CLASS_MUSIC) slotEvent(EVT_MUSIC_CHANGED, v);
}

void takeNotes() {
  Note n;
  bool any = false;
  while (queue_try_remove(&fromPlayer, &n)) {
    any = true;
    if (n.kind == N_DUCK) { event(EVT_DUCKING_CHANGE, 0, 0, n.v, true, n.data); continue; }
    if (n.v >= VOICES || !slot[n.v].active || slot[n.v].gen != n.gen) continue;   // an old start of that voice
    Slot &s = slot[n.v];
    if (n.kind == N_ENDED) freeSlot(n.v, TELL_FINISHED, false);
    else if (n.kind == N_LOOPING) event(EVT_LOOPING, s.track, s.tuid, s.cls, true, n.data);
    else if (n.kind == N_STARTED) slotStarted(n.v);
  }
  if (any) settle();
}

// Pause, resume, stop and loop: every voice playing the track
void trackControl(uint8_t code, uint16_t track) {
  for (int v = 0; v < VOICES; v++) {
    Slot &s = slot[v];
    if (!s.active || s.track != track) continue;
    switch (code) {
      case TRK_PAUSE: s.paused = true; postVoice(M_PAUSE, v); break;
      case TRK_RESUME:
        s.paused = false;
        postVoice(M_RESUME, v);
        if (!s.reportedOn && !s.waitBar) report(v, true);   // a loaded track starts now
        break;
      case TRK_STOP: freeSlot(v); break;
      case TRK_LOOP_ON: postVoice(M_LOOP, v, 1); break;
      case TRK_LOOP_OFF: postVoice(M_LOOP, v, 0); break;
    }
  }
}

// 0x65: every voice of a class, at once or faded out; a callout stop empties the queue too
void stopClass(uint8_t cls, uint16_t ms) {
  if (cls >= NUM_CLASSES) return;
  if (cls == CLASS_CALLOUT) for (auto &c : calloutQueue) c.inUse = false;
  for (int v = 0; v < VOICES; v++) {
    Slot &s = slot[v];
    if (!s.active || s.cls != cls) continue;
    if (!ms || s.paused) freeSlot(v);
    else postVoice(M_FADE, v, FADE_STOP | FADE_STEP_DOWN, GAIN_MIN_DB * 65536, ms);
  }
}

// 0x67, RPU-SP's WAVFile_SetSoundtrackFolder. Core 1 reads the card, so core 0 hands it the job and waits for it
// (a folder listing, at most a couple of seconds): the game's next packet sees the new soundtrack's tracks.
uint8_t stFolder = 0;                    // core 0's idea of the soundtrack playing, and its passthrough
bool stPassthrough = false;
void setSoundtrack(uint8_t action, uint8_t folder) {
  if (!indexReady || folder > altCount) return;
  bool sw = action & ST_SWITCH, pass = action & ST_PASSTHROUGH;
  bool rebuild = sw && (folder != stFolder || (folder && pass != stPassthrough));
  if (sw) { stFolder = folder; stPassthrough = pass; }
  if (!rebuild && !(action & ST_PREVIEW)) return;
  if (rebuild) stopAll();                             // every voice, with its report, before the tracks change
  folderJob.action = action; folderJob.folder = folder; folderJob.rebuild = rebuild;
  __dmb();
  folderJob.state = 1;
  uint32_t t0 = millis();
  while (folderJob.state != 2 && millis() - t0 < 2000) tight_loop_contents();
  if (folderJob.state != 2) return;                   // core 1 is stuck: it'll finish it when it can
  folderJob.state = 0;
  takeNotes();                                        // the old voices' ends (all stale now)
  if (folderJob.kind == 1) playEx(folderJob.track, CLASS_SFX, 0, 0, EXAMPLE_PRIORITY);
  else if (folderJob.kind == 2) {
    int v = voiceFor(CLASS_SFX, EXAMPLE_PRIORITY);
    if (v >= 0) startOn(v, 0, CLASS_SFX, EXAMPLE_PRIORITY, 0, 0, folderJob.path);
  }
}

// 0x63 Loop Points: to every voice of the track, or the one with the TUID (RPU-SP's WAVFile_SetLoopPoints)
void loopPoints(const LoopSet &ls, uint32_t target) {
  bool byTuid = ls.flags & LP_USE_TUID;
  for (int v = 0; v < VOICES; v++) {
    Slot &s = slot[v];
    if (!s.active || (byTuid ? s.tuid != target : s.track != (uint16_t)target)) continue;
    Msg m = {};
    m.op = M_LOOP_POINTS; m.v = v; m.gen = s.gen; m.loop = ls;
    post(m);
    if (!(ls.flags & (LP_UPDATE_COUNT_ONLY | LP_UPDATE_NEXT_ONLY)) && s.paused && (ls.flags & LP_START_PLAYBACK))
      slotStarted(v);
    if (byTuid) break;
  }
}

// 0x68 / 0x69: soundtrack.ini's loops for a track
void loopReport(uint16_t track, bool points, uint8_t index) {
  const StoredLoop *table = loopTable[loopLive];
  int n = loopCount[loopLive], count = 0;
  for (int i = 0; i < n; i++) {
    if (table[i].track != track) continue;
    if (points && count == index) {
      const StoredLoop &l = table[i];
      uint8_t r[15] = {RSP_LOOP_REPORT, (uint8_t)track, (uint8_t)(track >> 8), 1, index, l.loopNum,
                       (uint8_t)l.a, (uint8_t)(l.a >> 8), (uint8_t)(l.a >> 16), (uint8_t)(l.a >> 24),
                       (uint8_t)l.b, (uint8_t)(l.b >> 8), (uint8_t)(l.b >> 16), (uint8_t)(l.b >> 24), l.lpp};
      reply(r, 15);
      return;
    }
    count++;
  }
  if (points) return;                                 // no such loop: no answer (as RPU-SP)
  uint8_t r[5] = {RSP_LOOP_REPORT, (uint8_t)track, (uint8_t)(track >> 8), 0, (uint8_t)count};
  reply(r, 5);
}

void fromGamePacket(const uint8_t *pkt, int len) {
  const uint8_t *m = pkt + 3;                         // command, then its data
  auto u16 = [&](int i) { return (uint16_t)(m[i] | m[i + 1] << 8); };
  switch (m[0]) {
    case CMD_GET_VERSION: {
      uint8_t r[21] = {RSP_VERSION_STRING};
      memcpy(r + 1, "RPU-SP 400  v1.00   ", 20);   // RPU-SP's prefix, so games use its features; 20 as the WAV Trigger
      reply(r, 21);
      break;
    }
    case CMD_GET_SYS_INFO: {
      uint16_t nt = trackCount;
      uint8_t r[4] = {RSP_SYSTEM_INFO, VOICES, (uint8_t)nt, (uint8_t)(nt >> 8)};
      reply(r, 4);
      break;
    }
    case CMD_GET_STATUS: {                            // every track on a voice, counted from 1
      uint8_t r[1 + 2 * VOICES] = {RSP_STATUS};
      int n = 1;
      for (auto &s : slot)
        if (s.active && s.track && s.track != PREVIEW_TRACK) { r[n++] = (uint8_t)s.track; r[n++] = s.track >> 8; }
      reply(r, n);
      break;
    }
    case CMD_MAIN_VOLUME:
      if (len == 7) { Msg mm = {}; mm.op = M_MASTER; mm.gainQ16 = dbQ16((int16_t)u16(1)); post(mm); }
      break;
    case CMD_AMP_POWER: break;                        // nothing to switch: the DAC is always on
    case CMD_SET_REPORTING: if (len == 6) reporting = m[1] != 0; break;
    case CMD_TRACK_CONTROL:
    case CMD_TRACK_CONTROL_EX: {
      if (len != (m[0] == CMD_TRACK_CONTROL ? 8 : 9)) break;
      uint8_t code = m[1];
      uint16_t track = u16(2);
      if (code == TRK_PLAY_SOLO || code == TRK_PLAY_POLY || code == TRK_LOAD)
        startTrack(code, track, m[0] == CMD_TRACK_CONTROL_EX && m[4]);
      else trackControl(code, track);
      break;
    }
    case CMD_STOP_ALL: stopAll(); break;
    case CMD_RESUME_ALL_SYNC:                         // the WAV Trigger's: every paused voice plays (RPU-SP ignores it)
      for (int v = 0; v < VOICES; v++)
        if (slot[v].active && slot[v].paused && !slot[v].waitBar) {
          slot[v].paused = false;
          postVoice(M_RESUME, v);
          if (!slot[v].reportedOn) report(v, true);
        }
      break;
    case CMD_TRACK_VOLUME:
      if (len == 9)
        for (int v = 0; v < VOICES; v++)
          if (slot[v].active && slot[v].track == u16(1)) postVoice(M_VOLUME, v, 0, dbQ16((int16_t)u16(3)));
      break;
    case CMD_TRACK_FADE:
      if (len == 12)
        for (int v = 0; v < VOICES; v++) {
          if (!slot[v].active || slot[v].track != u16(1)) continue;
          bool stop = m[7] != 0;
          if (u16(5) == 0 && stop) freeSlot(v, TELL_REPORT);   // at once: stopped now
          else postVoice(M_FADE, v, stop ? FADE_STOP : 0, dbQ16((int16_t)u16(3)), u16(5));
        }
      break;
    case CMD_PLAY_EX:
      if (len == 12) {
        playEx(u16(1), m[3], m[4], (int16_t)u16(5), m[7]);
      }
      break;
    case CMD_CLASS_GAIN:
      if (len == 10 && m[1] < NUM_CLASSES) {
        Msg mm = {};
        mm.op = M_CLASS_GAIN; mm.cls = m[1]; mm.gainQ16 = dbQ16((int16_t)u16(2)); mm.ms = u16(4);
        post(mm);
      }
      break;
    case CMD_DUCK_RULE:
      if (len == 12 && m[1] < NUM_CLASSES && m[2] < NUM_CLASSES) {
        Msg mm = {};
        mm.op = M_DUCK_RULE; mm.cls = m[1]; mm.flag = m[2]; mm.gainQ16 = (int8_t)m[3]; mm.ms = u16(4); mm.ms2 = u16(6);
        post(mm);
      }
      break;
    case CMD_STOP_CLASS: if (len == 8) stopClass(m[1], u16(2)); break;
    case CMD_LOOP_POINTS: {                           // at least 26 bytes, 2 more for each 32-bit id (as RPU-SP)
      if (len < 26) break;
      LoopSet ls;
      ls.flags = m[1];
      bool nextTuid = ls.flags & LP_NEXT_IS_TUID, useTuid = ls.flags & LP_USE_TUID;
      if (len < 26 + 2 * nextTuid + 2 * useTuid) break;
      auto u32 = [&](int i) { return (uint32_t)u16(i) | (uint32_t)u16(i + 2) << 16; };
      ls.loops = m[2]; ls.a = u32(3); ls.b = u32(7); ls.fadeInMs = u16(11); ls.fadeOutMs = u16(13); ls.lpp = m[15];
      ls.marginMs = u16(16);
      int i = 18;
      ls.next = u16(i); i += 2;
      if (nextTuid) { ls.next |= (uint32_t)u16(i) << 16; i += 2; }
      uint32_t target = u16(i); i += 2;
      if (useTuid) target |= (uint32_t)u16(i) << 16;
      loopPoints(ls, target);
      break;
    }
    case CMD_GET_SOUNDTRACK_FOLDERS:
      if (len == 5) { uint8_t r[2] = {RSP_SOUNDTRACK, (uint8_t)(altCount + 1)}; reply(r, 2); }
      break;
    case CMD_SET_SOUNDTRACK_FOLDER: if (len == 7) setSoundtrack(m[1], m[2]); break;
    case CMD_GET_NUM_LOOPS: if (len == 7) loopReport(u16(1), false, 0); break;
    case CMD_GET_LOOP_POINTS: if (len == 8) loopReport(u16(1), true, m[3]); break;
    case CMD_SET_EVENTS_FLAGS: if (len == 7 && m[2] < NUM_CLASSES) eventMask[m[2]] = m[1]; break;
    case CMD_SYNTH_CONTROL:                           // no synth: 0x80/0x81 asked are answered "not supported" (as RPU-SP)
      if ((m[1] == 0x80 && len == 8) || (m[1] == 0x81 && len == 9)) {
        uint8_t r[5] = {RSP_SYNTH_RESPONSE, m[1], m[2], m[3], 0};
        reply(r, 5);
      }
      break;
    case CMD_SAMPLERATE_OFFSET:                       // not used (as RPU-SP)
    case CMD_SET_TRIGGER_BANK:
    default: break;
  }
  settle();
}

// ---------------------------------------------------------------- core 1: the player
// opened by its place in its folder (the root, or this slot's folder): no name search

// Loops (RPU-SP's 0x63): the file is read ahead into the ring, so the read side and the mixer each keep the loop's
// state, as in RPU-SP's FillVoiceHalf and MixBlock. The read side cuts the seam: at B it seeks back to A, so the
// ring holds the frames in the order they're heard. The mixer follows the same rules on the frames it takes from the
// ring, to know where it is (fades, the alert, the end and the music's bar). Positions are file frames.
struct LoopState {
  uint32_t a, b;                         // b: NO_POINT for the file's end
  uint8_t loops;                         // loops left; LOOP_FOREVER
  uint8_t lpp, phraseLeft;               // loops per phrase, and left in this phrase
  bool playThrough;                      // after the last loop, on to the file's end
};
struct Voice {
  bool active, paused, eof, stopAfterFade;
  bool waitBar;                          // waits for the music's next bar
  uint8_t cls;
  uint16_t track;
  uint8_t gen;                           // core 0's number for this start
  uint32_t tuid;
  FsFile f;
  uint32_t dataStart, frames;            // the samples, and how many frames
  uint16_t channels;
  uint32_t readPos, mixPos;              // the next frame read, and the frame at the ring's head
  LoopState rd, mx;                      // the read side's and the mixer's
  bool pendRd, pendMx;                   // a 0x63 waits for the end of the phrase (each side)
  LoopState pend;
  uint32_t pendFadeIn, pendFadeOut, pendMargin, pendNext;
  bool pendAlertEach;
  uint32_t fadeIn, fadeOut, margin;      // frames
  bool alertEach, alertSent, loopFadeIn;
  uint32_t next;                         // the track or TUID to start when this ends
  uint32_t step, frac;                   // source frames per output frame, Q16
  int16_t buf[BUF_FRAMES * 2];
  uint16_t head, count;
  int32_t gainQ16, targetQ16, fadeStepQ16;   // the voice's own level in dB (Q16), and its fade per ms
  bool stepDown;                         // the fade steps by at least -1 (RPU-SP's stop-class and crossfade)
  int32_t curQ14;                        // the level it's at: eased to the new level across a block, so no clicks
};
Voice voice[VOICES];
int32_t masterQ16 = 0;                   // 0x05
// classes (RPU-SP's ClassState and DuckRule): a gain each, with its fade, and how far each is ducked now
struct ClassState { int32_t gainQ16, targetQ16, stepQ16, duckQ16; bool ducked; };
struct DuckRule { bool on; int8_t db; uint16_t attackMs, releaseMs; };
ClassState classes[NUM_CLASSES];
DuckRule duckRules[NUM_CLASSES][NUM_CLASSES];    // [ducked][ducking]
I2S i2s(OUTPUT);
SdFs sd;
FsFile root;
bool cardOk = false;
uint32_t cardMHz = 0;
// the whole output's level: eased to 0 and back around a flash write (PinNode400_AudioHold), so the
// pause it causes on this core doesn't pop
volatile int32_t masterTarget = 16384;
int32_t masterQ14 = 16384;
volatile uint32_t silentBlocks = 0;      // blocks sent at level 0 since the hold began
volatile bool ringSilence = false, ringSilent = false;   // core 0 asks core 1 to zero the whole ring

// a status line for the node log (PinNode400_AudioStatus): core 1 writes it, core 0 hands it over
char statusLine[60];
volatile uint32_t statusSeq = 0;
uint32_t statusSent = 0;
void setStatus(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(statusLine, sizeof statusLine, fmt, ap);
  va_end(ap);
  __dmb();
  statusSeq++;
}

// the volume pip: a 1 kHz tone, 80 ms, with 5 ms ramps so it doesn't click
const int PIP_FRAMES = OUT_RATE * 80 / 1000, PIP_RAMP = OUT_RATE * 5 / 1000;
int pipLeft = 0;
int32_t pipAmp = 0;
uint32_t pipPhase = 0;

// what the player has been through, on USB serial every few seconds when it changes
struct { uint32_t plays, missing, badFile, underruns, readErrs, maxOpenUs, maxReadUs, maxVoices; } st;

void note(uint8_t kind, int v, uint8_t gen, uint8_t data = 0) {
  Note n = {kind, (uint8_t)v, gen, data};
  queue_try_add(&fromPlayer, &n);
}

// dB (Q16) to a linear level (Q14, 16384 = 0 dB): RPU-SP's table, -70 to +10 dB in 1 dB steps, interpolated
const uint16_t GAIN_Q14[81] = {
  5, 6, 7, 7, 8, 9, 10, 12, 13, 15, 16, 18, 21, 23, 26, 29, 33, 37, 41, 46,
  52, 58, 65, 73, 82, 92, 103, 116, 130, 146, 164, 184, 206, 231, 260, 291, 327, 367, 412, 462,
  518, 581, 652, 732, 821, 921, 1034, 1160, 1301, 1460, 1638, 1838, 2063, 2314, 2597, 2914, 3269, 3668, 4115, 4618,
  5181, 5813, 6523, 7318, 8211, 9213, 10338, 11599, 13014, 14602, 16384, 18383, 20626, 23143, 25967, 29135, 32690, 36679,
  41155, 46176, 51811};
int32_t q16ToQ14(int32_t dbQ16) {
  if (dbQ16 <= GAIN_MIN_DB * 65536) return 0;
  if (dbQ16 >= GAIN_MAX_DB * 65536) return GAIN_Q14[80];
  int32_t shifted = dbQ16 - GAIN_MIN_DB * 65536, idx = shifted >> 16, frac = shifted & 0xFFFF;
  int32_t g0 = GAIN_Q14[idx], g1 = GAIN_Q14[idx + 1];
  return g0 + (((g1 - g0) * frac) >> 16);
}
int32_t clampQ16(int32_t q) {
  return q < GAIN_MIN_DB * 65536 ? GAIN_MIN_DB * 65536 : q > GAIN_MAX_DB * 65536 ? GAIN_MAX_DB * 65536 : q;
}
// the level a voice should be at now
int32_t voiceQ14(const Voice &vc) {
  if (vc.cls >= NUM_CLASSES) return q16ToQ14(vc.gainQ16);   // the app's preview: its own level only
  const ClassState &c = classes[vc.cls];
  return q16ToQ14(vc.gainQ16 + c.gainQ16 - c.duckQ16 + masterQ16);   // as RPU-SP's mixer
}

// PinNode game slots (owner, 2026-11-20): a game launched from slot N plays its sounds from the card's folder
// "slotN" (any case), each track that isn't there from the root as before. The starter maps the slot at the
// start of flash with QMI ATRANS0, whose base says which slot (pinnode-rpboot slots.h: games 1-6 at 0x300000 +
// (N - 1) MB). A board without slots has ATRANS0 at its reset value (base 0): the root only.
FsFile slotDir;
char slotName[12];                       // "slot2" as on the card, "" without a slot folder
int launchedSlot() {
  uint32_t base = (qmi_hw->atrans[0] & 0xFFFu) << 12;
  return base >= 0x300000 && base < 0x900000 ? 1 + (int)((base - 0x300000) >> 20) : 0;
}
void openSlotDir() {
  slotDir.close();
  slotName[0] = 0;
  int s = launchedSlot();
  if (!s) return;
  char name[8];
  snprintf(name, sizeof name, "slot%d", s);
  if (!slotDir.open(&root, name, O_RDONLY) || !slotDir.isDir()) { slotDir.close(); return; }
  slotDir.getName(slotName, sizeof slotName);
}

// Soundtracks (RPU-SP's 0x64/0x67): soundtrack 0 is the usual set (this slot's folder, then the root);
// soundtrack N is the Nth "AltSoundtrackNNN" folder (1-255, by number, not name). They're looked for in the
// slot's folder first: a slot with AltSoundtrack folders of its own uses only those, else the root's are used
// (owner, 2026-12-09). With passthrough, a track the soundtrack lacks comes from the slot's folder, then the root.
uint8_t altNums[255];                    // the AltSoundtrack folders' numbers, ascending
bool altInSlot = false;                  // they're in the slot's folder
uint8_t curFolder = 0;                   // the soundtrack playing (core 1's copy)
bool passthrough = false;
FsFile altDir;                           // soundtrack curFolder's folder, when it isn't 0
char altPath[48];                        // its path on the card

bool altFolderNum(const char *n, int &num) {           // "AltSoundtrack005" -> 5
  if (strncasecmp(n, "AltSoundtrack", 13) || !isdigit((unsigned char)n[13])) return false;
  num = atoi(n + 13);
  return num >= 1 && num <= 255;
}
void listAltFolders() {
  altCount = 0;
  for (int pass = 0; pass < 2 && !altCount; pass++) {  // the slot's folder first, then the root
    FsFile &dir = pass ? root : slotDir;
    if (!dir) continue;
    altInSlot = !pass;
    dir.rewind();
    FsFile f;
    char n[64];
    int num, count = 0;
    while (f.openNext(&dir, O_RDONLY)) {
      f.getName(n, sizeof n);
      if (f.isDir() && altFolderNum(n, num) && count < 255) altNums[count++] = num;
      f.close();
    }
    std::sort(altNums, altNums + count);
    altCount = count;
  }
}
// soundtrack n's folder: its path on the card, and opened in `dir`
bool openSoundtrack(int n, FsFile &dir, char *path, size_t size) {
  dir.close();
  if (n < 1 || n > altCount) return false;
  FsFile &base = altInSlot ? slotDir : root;
  base.rewind();
  FsFile f;
  char name[64];
  int num;
  while (f.openNext(&base, O_RDONLY)) {
    f.getName(name, sizeof name);
    bool hit = f.isDir() && altFolderNum(name, num) && num == altNums[n - 1];
    f.close();
    if (!hit) continue;
    snprintf(path, size, "%s%s%s", altInSlot ? slotName : "", altInSlot ? "/" : "", name);
    return dir.open(&base, name, O_RDONLY);
  }
  return false;
}

// soundtrack.ini (RPU-SP's LoadSoundtrackIni): "[Track N]" then "Loop k = A, B[, loops per phrase]", and
// "[Metadata]" "Preview = example.wav" (or a track number). Read from the soundtrack's folder; for soundtrack 0,
// the slot's folder's if it has one, else the root's.

bool readIni(FsFile &dir, char *buf, size_t size) {
  FsFile f;
  if (!dir || !f.open(&dir, "soundtrack.ini", O_RDONLY) || f.isDir()) return false;
  int n = f.read((uint8_t *)buf, size - 1);
  f.close();
  buf[n > 0 ? n : 0] = 0;
  return true;
}
char *trimmed(char *s) {
  while (*s && isspace((unsigned char)*s)) s++;
  char *e = s + strlen(s);
  while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
  return s;
}
// Parses an ini: its loops into `loops` (may be null), its preview into `preview`. Returns the loop count.
int parseIni(char *text, StoredLoop *loops, char *preview, size_t previewSize) {
  int count = 0;
  uint16_t track = 0;
  bool meta = false;
  if (preview) preview[0] = 0;
  for (char *line = text; line && *line;) {
    char *next = strchr(line, '\n');
    if (next) *next++ = 0;
    char *c = strpbrk(line, ";#");                     // comments
    if (c) *c = 0;
    char *s = trimmed(line);
    line = next;
    if (!*s) continue;
    if (*s == '[') {
      char *close = strchr(s, ']');
      if (!close) continue;
      *close = 0;
      char *sec = trimmed(s + 1);
      meta = !strncasecmp(sec, "Metadata", 8);
      long t = !strncasecmp(sec, "Track", 5) ? strtol(sec + 5, nullptr, 10) : 0;
      track = t >= 1 && t <= MAX_TRACKS ? t : 0;
      continue;
    }
    char *eq = strchr(s, '=');
    if (!eq) continue;
    *eq = 0;
    char *key = trimmed(s), *val = trimmed(eq + 1);
    if (meta && !strncasecmp(key, "Preview", 7)) {
      if (preview) snprintf(preview, previewSize, "%.63s", val);
    } else if (track && !strncasecmp(key, "Loop", 4) && loops && count < MAX_STORED_LOOPS) {
      long num = strtol(key + 4, nullptr, 10);
      unsigned long a = 0, b = 0, lpp = 1;
      if (num < 0 || num > 255 || sscanf(val, "%lu , %lu , %lu", &a, &b, &lpp) < 2) continue;
      if (lpp < 1) lpp = 1;
      if (lpp > 255) lpp = 255;
      loops[count++] = {track, (uint8_t)num, (uint8_t)lpp, (uint32_t)a, (uint32_t)b};
    }
  }
  return count;
}
// the folder whose soundtrack.ini counts for soundtrack n
FsFile *iniFolder(int n, FsFile &alt) {
  if (n) return &alt;
  FsFile f;
  if (slotDir && f.open(&slotDir, "soundtrack.ini", O_RDONLY)) { f.close(); return &slotDir; }
  return &root;
}
char iniText[8192];
void loadLoops() {
  uint8_t spare = !loopLive;
  int n = 0;
  if (readIni(*iniFolder(curFolder, altDir), iniText, sizeof iniText)) n = parseIni(iniText, loopTable[spare], nullptr, 0);
  loopCount[spare] = n;
  __dmb();
  loopLive = spare;
}

// Where a track plays from: the soundtrack's folder, the slot's folder or the root
enum { D_ALT, D_SLOT, D_ROOT };
struct TrackFile { uint16_t track; uint32_t dirIndex; uint8_t dir; };
std::vector<TrackFile> tracks;           // sorted by track
FsFile &dirOf(uint8_t d) { return d == D_ALT ? altDir : d == D_SLOT ? slotDir : root; }

void indexFolder(FsFile &dir, uint8_t d) {
  dir.rewind();
  FsFile f;
  char n[64];
  while (f.openNext(&dir, O_RDONLY)) {
    f.getName(n, sizeof n);
    size_t len = strlen(n);
    int t = atoi(n);
    if (!f.isDir() && isdigit(n[0]) && len > 4 && !strcasecmp(n + len - 4, ".wav") && t >= 1 && t <= MAX_TRACKS)
      tracks.push_back({(uint16_t)t, (uint32_t)f.dirIndex(), d});
    f.close();
  }
}

void indexCard() {
  tracks.clear();
  openSlotDir();
  listAltFolders();
  if (curFolder > altCount) curFolder = 0;            // its folder has gone
  if (curFolder && !openSoundtrack(curFolder, altDir, altPath, sizeof altPath)) curFolder = 0;
  if (!curFolder) altDir.close();
  if (curFolder) indexFolder(altDir, D_ALT);
  if (!curFolder || passthrough) {
    if (slotDir) indexFolder(slotDir, D_SLOT);
    indexFolder(root, D_ROOT);
  }
  // the first place's track wins: the soundtrack's, then the slot's, then the root's
  std::stable_sort(tracks.begin(), tracks.end(), [](const TrackFile &a, const TrackFile &b) {
    return a.track < b.track || (a.track == b.track && a.dir < b.dir);
  });
  tracks.erase(std::unique(tracks.begin(), tracks.end(),
                           [](const TrackFile &a, const TrackFile &b) { return a.track == b.track; }),
               tracks.end());
  loadLoops();
}

// what core 0 needs from the index: which tracks there are, and how many
void publishIndex() {
  memset(present, 0, sizeof present);
  for (auto &t : tracks) present[t.track / 8] |= 1 << (t.track % 8);
  trackCount = tracks.size();
}

void stopAllVoices();

// a file in one of the folders, by its track number or its name: its path on the card
bool findIn(FsFile &dir, const char *dirPath, uint16_t track, const char *name, char *out, size_t size) {
  if (!dir) return false;
  dir.rewind();
  FsFile f;
  char n[64];
  while (f.openNext(&dir, O_RDONLY)) {
    f.getName(n, sizeof n);
    bool hit = !f.isDir() && (name ? !strcasecmp(n, name) : isdigit((unsigned char)n[0]) && atoi(n) == track);
    f.close();
    if (hit) { snprintf(out, size, "%s%s%s", dirPath, *dirPath ? "/" : "", n); return true; }
  }
  return false;
}

// 0x67 on core 1 (core 0 waits for it)
void folderJobRun(FolderJob &j) {
  if (j.rebuild) {
    stopAllVoices();
    curFolder = j.folder;
    passthrough = j.action & ST_PASSTHROUGH;
    indexCard();
    publishIndex();
  }
  j.kind = 0;
  if (!(j.action & ST_PREVIEW)) return;
  FsFile alt;
  char altP[48] = "";
  if (j.folder && !openSoundtrack(j.folder, alt, altP, sizeof altP)) return;
  char preview[64] = "";
  if (readIni(*iniFolder(j.folder, alt), iniText, sizeof iniText)) parseIni(iniText, nullptr, preview, sizeof preview);
  bool viaSlot = !j.folder || (j.action & ST_PASSTHROUGH);   // the slot's folder and the root count too
  if (isdigit((unsigned char)preview[0])) {
    long t = strtol(preview, nullptr, 10);
    if (t < 1 || t > MAX_TRACKS) return;
    j.track = t;
    if (j.action & ST_SWITCH) { j.kind = 1; return; }  // the soundtrack is now the one playing
    if ((j.folder && findIn(alt, altP, t, nullptr, j.path, sizeof j.path)) ||
        (viaSlot && (findIn(slotDir, slotName, t, nullptr, j.path, sizeof j.path) ||
                     findIn(root, "", t, nullptr, j.path, sizeof j.path))))
      j.kind = 2;
    return;
  }
  const char *name = preview[0] ? preview : "example.wav";
  j.track = 0;
  if (j.folder ? findIn(alt, altP, 0, name, j.path, sizeof j.path)
               : (findIn(slotDir, slotName, 0, name, j.path, sizeof j.path) || findIn(root, "", 0, name, j.path, sizeof j.path)))
    j.kind = 2;
}
void takeFolderJob() {
  if (folderJob.state != 1) return;
  folderJobRun(folderJob);
  __dmb();
  folderJob.state = 2;
}

// Names the node can't reach: the link carries a path of at most 47 characters (BULK_NAME_MAX), so a file or folder
// copied onto the card by a computer with a longer path can't be moved, deleted or played from the app or the
// board's page (owner, 2026-11-20: Star Trek 2025's sounds). At start-up the player shortens them where they are:
// the end of the name is cut, ".wav" and the track number in front stay. A name already taken is left alone.
const size_t LINK_PATH_MAX = 47;
void shortenLongNames(FsFile &dir, size_t dirLen, int depth) {
  if (depth > 4) return;
  FsFile f;
  char n[256], to[64];
  bool renamed = true;
  while (renamed) {                      // a rename moves entries: start the folder again until nothing changes
    renamed = false;
    dir.rewind();
    while (!renamed && f.openNext(&dir, O_RDONLY)) {
      f.getName(n, sizeof n);
      size_t len = strlen(n), full = dirLen + len;
      bool isDir = f.isDir();
      if (n[0] != '.' && full > LINK_PATH_MAX && dirLen + 9 <= LINK_PATH_MAX) {
        bool wav = !isDir && len > 4 && !strcasecmp(n + len - 4, ".wav");
        size_t keep = LINK_PATH_MAX - dirLen - (wav ? 4 : 0);
        if (isDir) keep -= 8;            // room for a name inside it
        snprintf(to, sizeof to, "%.*s%s", (int)keep, n, wav ? ".wav" : "");
        f.close();
        if (!dir.exists(to)) {
          FsFile g;
          if (g.open(&dir, n, O_RDONLY) && g.rename(&dir, to)) { renamed = true; setStatus("audio: renamed %s", to); }
          g.close();
        }
        continue;
      }
      if (isDir && n[0] != '.') {
        FsFile sub;
        f.close();
        if (sub.open(&dir, n, O_RDONLY)) { shortenLongNames(sub, dirLen + len + 1, depth + 1); sub.close(); }
        continue;
      }
      f.close();
    }
  }
}

const TrackFile *findTrack(uint16_t t) {
  auto it = std::lower_bound(tracks.begin(), tracks.end(), t, [](const TrackFile &a, uint16_t t) { return a.track < t; });
  return it != tracks.end() && it->track == t ? &*it : nullptr;
}

// A stopped sound fades to nothing over one block instead of being cut (a cut mid-waveform pops):
// its last block goes into `tail`, which the next mixBlock adds in
int32_t tail[BLOCK * 2];
void renderTail(Voice &vc) {
  for (int i = 0; i < BLOCK && vc.count >= 2; i++) {
    int32_t g = vc.curQ14 * (BLOCK - i) / BLOCK;
    int a = vc.head * 2, b = ((vc.head + 1) % BUF_FRAMES) * 2;
    int32_t l = vc.buf[a] + (((vc.buf[b] - vc.buf[a]) * (int32_t)(vc.frac >> 1)) >> 15);
    int32_t r = vc.buf[a + 1] + (((vc.buf[b + 1] - vc.buf[a + 1]) * (int32_t)(vc.frac >> 1)) >> 15);
    tail[i * 2] += (l * g) >> 14;
    tail[i * 2 + 1] += (r * g) >> 14;
    vc.frac += vc.step;
    while (vc.frac >= 65536 && vc.count) { vc.frac -= 65536; vc.head = (vc.head + 1) % BUF_FRAMES; vc.count--; }
  }
}

void stopVoice(int v) {
  if (!voice[v].active) return;
  if (!voice[v].paused) renderTail(voice[v]);
  voice[v].f.close();
  voice[v].active = false;
  note(N_ENDED, v, voice[v].gen);
}
void stopAllVoices() { for (int v = 0; v < VOICES; v++) stopVoice(v); }

bool openWav(Voice &vc, const TrackFile *t, const char *path) {   // a track, or a file by its path
  if (t ? !vc.f.open(&dirOf(t->dir), t->dirIndex, O_RDONLY) : !vc.f.open(path, O_RDONLY)) return false;
  uint8_t h[12];
  if (vc.f.read(h, 12) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return false;
  uint32_t rate = 0;
  uint16_t bits = 0;
  vc.channels = 0;
  while (true) {
    uint8_t c[8];
    if (vc.f.read(c, 8) != 8) return false;
    uint32_t len = c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24;
    if (!memcmp(c, "fmt ", 4)) {
      uint8_t fm[16];
      if (len < 16 || vc.f.read(fm, 16) != 16) return false;
      vc.channels = fm[2] | fm[3] << 8;
      rate = fm[4] | fm[5] << 8 | fm[6] << 16 | (uint32_t)fm[7] << 24;
      bits = fm[14] | fm[15] << 8;
      vc.f.seekSet(vc.f.curPosition() + len - 16 + (len & 1));
    } else if (!memcmp(c, "data", 4)) {
      vc.dataStart = vc.f.curPosition();
      vc.frames = len;                                 // bytes, until the channels are known
      break;
    } else {
      vc.f.seekSet(vc.f.curPosition() + len + (len & 1));
    }
  }
  if (bits != 16 || vc.channels < 1 || vc.channels > 2 || !rate) return false;
  vc.frames /= 2 * vc.channels;
#ifdef RPU400_AUDIO_USE_FILE_RATE
  vc.step = (uint32_t)(((uint64_t)rate << 16) / OUT_RATE);
#else
  vc.step = 65536;
#endif
  return true;
}

// where a side of the voice stops: B (or the file's end), or with the loops done and play-through, the file's end
uint32_t loopEnd(const Voice &vc, const LoopState &ls) {
  return ls.b != NO_POINT && ls.b > 0 && ls.b < vc.frames ? ls.b : vc.frames;
}
uint32_t stopAt(const Voice &vc, const LoopState &ls) {
  return ls.loops > 0 || !ls.playThrough ? loopEnd(vc, ls) : vc.frames;
}
// at B: the next loop, and the loops per phrase (RPU-SP's)
void nextLoop(Voice &vc, LoopState &ls) {
  if (ls.loops != LOOP_FOREVER) ls.loops--;
  if (ls.phraseLeft > 1) ls.phraseLeft--;
  else ls.phraseLeft = ls.lpp;
}
void seekFrame(Voice &vc, uint32_t frame) {
  vc.readPos = frame;
  vc.f.seekSet(vc.dataStart + frame * 2 * vc.channels);
}

// Reads the next chunk of the file into the voice's ring, as stereo frames: across the loop's seam, so the ring
// holds what's heard in order (RPU-SP's FillVoiceHalf)
void refill(Voice &vc) {
  static int16_t raw[READ_FRAMES * 2];
  if (vc.eof || BUF_FRAMES - vc.count < READ_FRAMES) return;
  uint32_t room = READ_FRAMES;
  for (int seams = 0; room && seams < 8; ) {         // a few seams a chunk: a very short loop can't hold us up
    uint32_t stop = stopAt(vc, vc.rd);
    if (vc.readPos >= stop) {
      bool endOfPhrase = vc.rd.phraseLeft <= 1;
      seams++;
      if (vc.pendRd && endOfPhrase) {                 // a 0x63 for after this phrase
        vc.pendRd = false;
        vc.rd = vc.pend;
        seekFrame(vc, vc.rd.a);
      } else if (vc.rd.loops > 0) {
        nextLoop(vc, vc.rd);
        seekFrame(vc, vc.rd.a < vc.frames ? vc.rd.a : 0);
      } else {
        vc.eof = true;
        return;
      }
      continue;
    }
    uint32_t n = stop - vc.readPos;
    if (n > room) n = room;
    uint32_t t0 = micros();
    int got = vc.f.read((uint8_t *)raw, n * 2 * vc.channels);
    t0 = micros() - t0;
    if (t0 > st.maxReadUs) st.maxReadUs = t0;
    if (got <= 0) { st.readErrs++; vc.eof = true; return; }
    int frames = got / (2 * vc.channels);
    uint16_t tail = (vc.head + vc.count) % BUF_FRAMES;
    for (int i = 0; i < frames; i++) {
      vc.buf[tail * 2] = raw[i * vc.channels];
      vc.buf[tail * 2 + 1] = raw[i * vc.channels + vc.channels - 1];
      tail = (tail + 1) % BUF_FRAMES;
    }
    vc.count += frames;
    vc.readPos += frames;
    room -= frames;
    if ((uint32_t)frames < n) { vc.eof = true; return; }   // the file is shorter than its header says
  }
}

// On the voice core 0 chose. A start that fails still reports the voice ended, so core 0 frees it.
void startVoice(const Msg &m) {
  int v = m.v;
  if (v >= VOICES) return;
  stopVoice(v);
  Voice &vc = voice[v];
  vc.gen = m.gen;
  bool byPath = m.path[0] != 0, preview = m.track == PREVIEW_TRACK;
  if (preview) previewFailed = false;
  const TrackFile *t = byPath ? nullptr : findTrack(m.track);
  if (!byPath && !t) { st.missing++; note(N_ENDED, v, m.gen); return; }
  uint32_t t0 = micros();
  bool ok = openWav(vc, t, m.path);
  t0 = micros() - t0;
  if (t0 > st.maxOpenUs) st.maxOpenUs = t0;
  if (!ok) { st.badFile++; vc.f.close(); if (preview) previewFailed = true; note(N_ENDED, v, m.gen); return; }
  if (preview) previewOpened = true;
  st.plays++;
  vc.active = true; vc.eof = false; vc.stopAfterFade = false;
  vc.waitBar = m.flag & START_WAIT_FOR_BAR;
  vc.paused = (m.flag & START_PAUSED) || vc.waitBar;
  vc.stepDown = false;
  vc.tuid = m.tuid;
  vc.rd = {0, NO_POINT, (uint8_t)(m.flag & START_LOOP ? LOOP_FOREVER : 0), 1, 1, false};
  vc.mx = vc.rd;
  vc.readPos = vc.mixPos = 0;
  vc.pendRd = vc.pendMx = false;
  vc.fadeIn = vc.fadeOut = vc.margin = 0;
  vc.alertEach = vc.alertSent = vc.loopFadeIn = false;
  vc.next = 0;
  vc.track = m.track;
  vc.cls = m.cls;
  vc.frac = 0; vc.head = 0; vc.count = 0;
  vc.gainQ16 = vc.targetQ16 = clampQ16(m.gainQ16);
  vc.fadeStepQ16 = 0;
  if (m.ms) {                            // crossfading in: from silence up to its level
    vc.gainQ16 = GAIN_MIN_DB * 65536;
    vc.fadeStepQ16 = (vc.targetQ16 - vc.gainQ16) / (int32_t)m.ms;
    if (!vc.fadeStepQ16 && vc.targetQ16 != vc.gainQ16) vc.fadeStepQ16 = 1;
  }
  vc.curQ14 = 0;                         // eases in over the first block
  refill(vc);
}

// a fade (RPU-SP's WAVFile_FadeTrack): to the target in Q16 dB over ms; at once when ms is 0
void fadeVoice(Voice &vc, int32_t targetQ16, uint16_t ms, uint8_t flags) {
  if (!ms) { vc.gainQ16 = vc.targetQ16 = targetQ16; vc.fadeStepQ16 = 0; return; }
  vc.targetQ16 = targetQ16;
  vc.fadeStepQ16 = (targetQ16 - vc.gainQ16) / (int32_t)ms;
  if (!vc.fadeStepQ16 && (targetQ16 != vc.gainQ16 || (flags & FADE_STEP_DOWN)))
    vc.fadeStepQ16 = targetQ16 > vc.gainQ16 ? 1 : -1;
  vc.stopAfterFade = flags & FADE_STOP;
}

// a class's sounds: playing, not paused
bool classSounding(int c) {
  for (auto &vc : voice) if (vc.active && !vc.paused && !vc.waitBar && vc.cls == c) return true;
  return false;
}

// 1/44100 s (RPU-SP's ticks) to the file's frames, and ms to the file's frames: the same when the file is played
// at 44.1 kHz; with RPU400_AUDIO_USE_FILE_RATE, a file at another rate counts in output time
uint32_t ticksToFrames(const Voice &vc, uint32_t t) {
  return t == NO_POINT ? NO_POINT : (uint32_t)(((uint64_t)t * vc.step) >> 16);
}
uint32_t msToFrames(const Voice &vc, uint16_t ms) { return ticksToFrames(vc, (uint32_t)ms * OUT_RATE / 1000); }

// A voice's next track (or TUID), started when it ends: the first paused voice with it (RPU-SP's TriggerNextTrack)
void startNext(uint32_t next) {
  if (!next) return;
  bool byTuid = next >= TUID_BASE;
  for (int i = 0; i < VOICES; i++) {
    Voice &w = voice[i];
    if (!w.active || !w.paused || (byTuid ? w.tuid != next : w.track != (uint16_t)next)) continue;
    w.paused = w.waitBar = false;
    note(N_STARTED, i, w.gen);
    return;
  }
}
// at its end: the voice stops and its next track starts
void finishVoice(int v) {
  uint32_t next = voice[v].next;
  stopVoice(v);
  startNext(next);
}
// The music's bar (a loop's end at the end of its phrase): music waiting for it replaces the music playing, and
// everything waiting for it starts (RPU-SP's TriggerMusicBarWaiters)
void barReached() {
  bool musicWaits = false;
  for (auto &w : voice) if (w.active && w.waitBar && w.cls == CLASS_MUSIC) musicWaits = true;
  if (musicWaits)
    for (int i = 0; i < VOICES; i++)
      if (voice[i].active && voice[i].cls == CLASS_MUSIC && !voice[i].paused && !voice[i].waitBar) stopVoice(i);
  for (int i = 0; i < VOICES; i++) {
    Voice &w = voice[i];
    if (!w.active || !w.waitBar) continue;
    w.paused = w.waitBar = false;
    note(N_STARTED, i, w.gen);
  }
}

// The mixer took a frame from the ring: where it is now in the file, the alert, and the loop's end (RPU-SP's
// MixBlock). False when the voice has stopped.
bool mixStep(int v) {
  Voice &vc = voice[v];
  vc.mixPos++;
  uint32_t end = loopEnd(vc, vc.mx);
  if (vc.margin && !vc.alertSent && vc.mixPos >= (end > vc.margin ? end - vc.margin : 0)) {
    if ((vc.alertEach && vc.mx.phraseLeft <= 1) || vc.mx.loops <= 1) note(N_LOOPING, v, vc.gen, vc.mx.loops);
    vc.alertSent = true;
  }
  if (vc.mixPos < stopAt(vc, vc.mx)) return true;
  bool endOfPhrase = vc.mx.phraseLeft <= 1;
  if (vc.pendMx && endOfPhrase) {
    vc.pendMx = false;
    vc.mx = vc.pend;
    vc.fadeIn = vc.pendFadeIn; vc.fadeOut = vc.pendFadeOut; vc.margin = vc.pendMargin; vc.next = vc.pendNext;
    vc.alertEach = vc.pendAlertEach;
    vc.alertSent = false;
    vc.mixPos = vc.mx.a;
    vc.loopFadeIn = true;
    if (vc.cls == CLASS_MUSIC) barReached();
  } else if (vc.mx.loops > 0) {
    nextLoop(vc, vc.mx);
    vc.mixPos = vc.mx.a < vc.frames ? vc.mx.a : 0;
    vc.alertSent = false;
    vc.loopFadeIn = true;
    if (vc.cls == CLASS_MUSIC && endOfPhrase) barReached();
  } else {
    finishVoice(v);
  }
  return vc.active;
}

// the loop's fades: in from A, out to B (RPU-SP's envelope)
int32_t loopEnvelope(const Voice &vc, int32_t g) {
  if (vc.loopFadeIn && vc.fadeIn && vc.mixPos >= vc.mx.a && vc.mixPos - vc.mx.a < vc.fadeIn)
    g = (int32_t)((int64_t)g * (vc.mixPos - vc.mx.a) / vc.fadeIn);
  uint32_t end = loopEnd(vc, vc.mx);
  if (vc.fadeOut && vc.mixPos < end && end - vc.mixPos < vc.fadeOut)
    g = (int32_t)((int64_t)g * (end - vc.mixPos) / vc.fadeOut);
  return g;
}

// 0x63 on one voice (RPU-SP's WAVFile_SetLoopPoints)
void setLoop(Voice &vc, const LoopSet &ls) {
  uint8_t lpp = ls.lpp ? ls.lpp : 1;
  if (ls.flags & (LP_UPDATE_COUNT_ONLY | LP_UPDATE_NEXT_ONLY)) {
    if (ls.flags & LP_UPDATE_COUNT_ONLY) { vc.mx.loops = vc.rd.loops = ls.loops; vc.eof = false; }
    if (ls.flags & LP_UPDATE_NEXT_ONLY) vc.next = ls.next;
    return;
  }
  uint32_t a = ticksToFrames(vc, ls.a);
  LoopState n = {a < vc.frames ? a : 0, ticksToFrames(vc, ls.b), ls.loops, lpp, lpp,
                 (ls.flags & LP_PLAY_THROUGH_END) != 0};
  if (!vc.paused) {                                   // playing: from the end of this phrase
    vc.pend = n;
    vc.pendFadeIn = msToFrames(vc, ls.fadeInMs);
    vc.pendFadeOut = msToFrames(vc, ls.fadeOutMs);
    vc.pendMargin = msToFrames(vc, ls.marginMs);
    vc.pendNext = ls.next;
    vc.pendAlertEach = ls.flags & LP_ALERT_EACH_LOOP;
    vc.pendRd = vc.pendMx = true;
    vc.eof = false;                                   // the read side may have stopped at the end: it goes on
    return;
  }
  vc.pendRd = vc.pendMx = false;                      // paused or staged: now
  vc.rd = vc.mx = n;
  vc.fadeIn = msToFrames(vc, ls.fadeInMs);
  vc.fadeOut = msToFrames(vc, ls.fadeOutMs);
  vc.margin = msToFrames(vc, ls.marginMs);
  vc.next = ls.next;
  vc.alertEach = ls.flags & LP_ALERT_EACH_LOOP;
  vc.alertSent = vc.loopFadeIn = false;
  vc.eof = false;
  if (!(ls.flags & LP_START_AT_TOP) && n.a > 0) {     // from A: what's in the ring goes
    vc.head = vc.count = 0;
    vc.frac = 0;
    seekFrame(vc, n.a);
    vc.mixPos = n.a;
    refill(vc);
  }
  if (ls.flags & LP_START_PLAYBACK) vc.paused = vc.waitBar = false;   // core 0 has told the game
}

void command(const Msg &m) {
  if (m.op == M_MASTER) { masterQ16 = m.gainQ16; return; }
  if (m.op == M_CLASS_GAIN) {            // RPU-SP's WAVFile_SetClassGain
    ClassState &c = classes[m.cls];
    if (!m.ms) { c.gainQ16 = c.targetQ16 = m.gainQ16; c.stepQ16 = 0; return; }
    c.targetQ16 = m.gainQ16;
    c.stepQ16 = (m.gainQ16 - c.gainQ16) / (int32_t)m.ms;
    if (!c.stepQ16 && m.gainQ16 != c.gainQ16) c.stepQ16 = m.gainQ16 > c.gainQ16 ? 1 : -1;
    return;
  }
  if (m.op == M_DUCK_RULE) {             // depth 0 turns the rule off
    duckRules[m.cls][m.flag] = {m.gainQ16 != 0, (int8_t)m.gainQ16, m.ms, m.ms2};
    return;
  }
  if (m.op == M_PIP) {
    pipAmp = (int32_t)(24000L * q16ToQ14(m.gainQ16) >> 14); pipLeft = PIP_FRAMES; pipPhase = 0;
    return;
  }
  if (m.v >= VOICES) return;
  if (m.op == M_START) {
    if (fileSession || silenced) { note(N_ENDED, m.v, m.gen); return; }   // files changing, or an update: no sounds
    startVoice(m);
    return;
  }
  Voice &vc = voice[m.v];
  if (!vc.active || vc.gen != m.gen) return;          // meant for an earlier start of this voice
  switch (m.op) {
    case M_STOP: stopVoice(m.v); break;
    case M_PAUSE: vc.paused = true; break;
    case M_RESUME: vc.paused = false; break;      // one waiting for the bar still waits (as RPU-SP)
    case M_LOOP:                                      // the WAV Trigger's loop on/off: forever, or none
      vc.mx.loops = vc.rd.loops = m.flag ? LOOP_FOREVER : 0;
      if (m.flag) vc.eof = false;
      break;
    case M_LOOP_POINTS: setLoop(vc, m.loop); break;
    case M_VOLUME: fadeVoice(vc, m.gainQ16, 0, 0); break;
    case M_FADE: fadeVoice(vc, m.gainQ16, m.ms, m.flag); break;
  }
}

// Fades and ducking move on by whole milliseconds, as in RPU-SP (WAVFile_UpdateFades)
void updateFades(uint32_t ms) {
  for (int v = 0; v < VOICES; v++) {
    Voice &vc = voice[v];
    if (!vc.active || !vc.fadeStepQ16) continue;
    vc.gainQ16 += vc.fadeStepQ16 * (int32_t)ms;
    if ((vc.fadeStepQ16 > 0 && vc.gainQ16 >= vc.targetQ16) || (vc.fadeStepQ16 < 0 && vc.gainQ16 <= vc.targetQ16)) {
      vc.gainQ16 = vc.targetQ16;
      vc.fadeStepQ16 = 0;
      if (vc.stopAfterFade) stopVoice(v);
    }
  }
  for (auto &c : classes) {
    if (!c.stepQ16) continue;
    c.gainQ16 += c.stepQ16 * (int32_t)ms;
    if ((c.stepQ16 > 0 && c.gainQ16 >= c.targetQ16) || (c.stepQ16 < 0 && c.gainQ16 <= c.targetQ16)) {
      c.gainQ16 = c.targetQ16;
      c.stepQ16 = 0;
    }
  }
  // ducking: the deepest rule whose ducking class sounds, at its attack; released at the slowest release
  bool sounding[NUM_CLASSES];
  for (int c = 0; c < NUM_CLASSES; c++) sounding[c] = classSounding(c);
  for (int ducked = 0; ducked < NUM_CLASSES; ducked++) {
    int32_t target = 0, releaseDepth = 0;
    uint16_t attack = 0, release = 0;
    bool duck = false;
    for (int ducking = 0; ducking < NUM_CLASSES; ducking++) {
      const DuckRule &r = duckRules[ducked][ducking];
      if (r.on && sounding[ducking]) {
        int32_t depth = (int32_t)r.db * 65536;
        if (!duck || depth > target) { target = depth; attack = r.attackMs; }
        duck = true;
      } else if (r.on && r.releaseMs > release) {
        release = r.releaseMs;
        releaseDepth = (int32_t)r.db * 65536;
      }
    }
    ClassState &c = classes[ducked];
    if (duck != c.ducked) { c.ducked = duck; note(N_DUCK, ducked, 0, duck); }
    if (c.duckQ16 == target) continue;
    if (target > c.duckQ16) {
      if (!attack) c.duckQ16 = target;
      else {
        int32_t step = (target / (int32_t)attack) * (int32_t)ms;
        if (!step) step = 1;
        c.duckQ16 += step;
        if (c.duckQ16 > target) c.duckQ16 = target;
      }
    } else if (!release || !releaseDepth) {
      c.duckQ16 = target;
    } else {
      int32_t step = (releaseDepth / (int32_t)release) * (int32_t)ms;
      if (!step) step = 1;
      c.duckQ16 -= step;
      if (c.duckQ16 < target) c.duckQ16 = target;
    }
  }
}

// ---- file ops (core 1). Paths are relative to the card's root ("" = the root); the root's files play (as on
// the WAV Trigger), and a game slot's folder "slotN" ahead of them (indexCard); other folders are storage
// (owner, 2026-10-19 and 2026-11-20).
enum { F_OK = 0, F_NO_CARD = 2, F_BAD_NAME = 3, F_IO = 4, F_NO_FILE = 5, F_OFFSET = 6, F_FULL = 7, F_OP = 9,
       F_EXISTS = 10, F_NOT_EMPTY = 11 };
enum { OP_NOP = 1, OP_INFO, OP_LIST, OP_OPEN, OP_WRITE, OP_CLOSE, OP_DELETE, OP_END,
       OP_MKDIR = 10, OP_MOVE, OP_COPY, OP_COPY_STEP, OP_READ };
const char *TMP_NAME = ".upload.tmp", *COPY_TMP = ".copy.tmp";
FsFile upload, copySrc, copyDst, readFile;
uint32_t uploaded = 0, copyDone = 0, copyTotal = 0;
char copyTo[48], readName[48];
uint8_t copyBuf[8192];

bool trackName(const char *n) {            // 001_name.wav: digits first, .wav last, nothing odd between
  size_t len = strlen(n);
  if (len < 6 || len > 47 || !isdigit((unsigned char)n[0]) || strcasecmp(n + len - 4, ".wav")) return false;
  for (size_t i = 0; i < len; i++)
    if (!(isalnum((unsigned char)n[i]) || n[i] == '_' || n[i] == '-' || n[i] == '.' || n[i] == ' ')) return false;
  return true;
}

// a path on the card: segments joined by '/', none empty, none starting with '.', no leading or trailing
// '/'; printable characters except \ : * ? " < > | (FAT's own rule). "" (the root) only where allowEmpty.
bool pathOk(const char *p, bool allowEmpty) {
  size_t len = strlen(p);
  if (!len) return allowEmpty;
  if (len > 47 || p[0] == '/' || p[len - 1] == '/') return false;
  bool segStart = true;
  for (size_t i = 0; i < len; i++) {
    char c = p[i];
    if (c == '/') { if (segStart) return false; segStart = true; continue; }
    if (segStart && c == '.') return false;              // no "..", no hidden files
    segStart = false;
    if (c < 32 || c > 126 || strchr("\\:*?\"<>|", c)) return false;
  }
  return true;
}

bool wavPath(const char *p) { size_t n = strlen(p); return pathOk(p, false) && n > 4 && !strcasecmp(p + n - 4, ".wav"); }

void reindex() {
  root.close();
  root.open("/");
  indexCard();
  publishIndex();
}

void closeAll() {
  if (upload) { upload.close(); sd.remove(TMP_NAME); }
  if (copyDst) { copyDst.close(); sd.remove(COPY_TMP); }
  if (copySrc) copySrc.close();
  if (readFile) readFile.close();
}

// File sessions run the card at 25 MHz, the SD spec's limit in SPI mode: playback's 50 MHz is fine for
// sound (a rare bad read is a click) but not for files, where it gave stale and failed reads (2026-10-19).
const uint32_t FILE_MHZ = 25;
bool cardClock(uint32_t mhz) {
  altDir.close();
  slotDir.close();
  root.close();
  sd.end();
  if (!sd.begin(SdSpiConfig(SD_CS, DEDICATED_SPI, SD_SCK_MHZ(mhz), &SPI1)) || !root.open("/")) return false;
  openSlotDir();                                       // the slot's and soundtrack's tracks open through them by index
  if (curFolder) openSoundtrack(curFolder, altDir, altPath, sizeof altPath);
  return true;
}

int fileOp(FileJob &j) {
  if (j.op == OP_END) {
    closeAll();
    if (fileSession && cardOk && cardMHz > FILE_MHZ && !cardClock(cardMHz)) cardOk = cardClock(FILE_MHZ);
    fileSession = false;
    return F_OK;
  }
  if (!fileSession) {                      // the first op of a session: stop every sound, slow the card
    fileSession = true;
    for (int i = 0; i < VOICES; i++) stopVoice(i);
    if (cardOk && cardMHz > FILE_MHZ) cardOk = cardClock(FILE_MHZ);
  }
  if (j.op == OP_NOP) return F_OK;
  if (!cardOk) return F_NO_CARD;
  if (j.op != OP_READ && readFile) readFile.close();     // nothing changes under an open download
  char to[48] = "";
  if (j.op == OP_MOVE || j.op == OP_COPY) {             // the destination path comes in the data
    unsigned n = j.len < sizeof to - 1 ? j.len : sizeof to - 1;
    memcpy(to, j.data, n);
    to[n] = 0;
  }
  switch (j.op) {
    case OP_INFO: j.r0 = 1; return F_OK;
    case OP_LIST: {                        // a folder: [size u32][flags u8: 1 folder][n u8][name n] ..., from entry a0
      if (!pathOk(j.name, true)) return F_BAD_NAME;
      FsFile dir;
      if (!(j.name[0] ? dir.open(j.name, O_RDONLY) : dir.open("/", O_RDONLY)) || !dir.isDir()) return F_NO_FILE;
      FsFile f;
      char n[64];
      uint32_t idx = 0, count = 0;
      unsigned pos = 0;
      j.r1 = 0;
      while (f.openNext(&dir, O_RDONLY)) {
        f.getName(n, sizeof n);
        bool isDir = f.isDir();
        uint32_t size = isDir ? 0 : f.fileSize();
        f.close();
        if (n[0] == '.' || idx++ < j.a0) continue;          // hidden (macOS ._ files, our temp files)
        unsigned nl = strlen(n);
        if (pos + 6 + nl > FILE_CHUNK) { j.r1 = 1; break; }
        j.out[pos] = size; j.out[pos + 1] = size >> 8; j.out[pos + 2] = size >> 16; j.out[pos + 3] = size >> 24;
        j.out[pos + 4] = isDir ? 1 : 0;
        j.out[pos + 5] = nl;
        memcpy(j.out + pos + 6, n, nl);
        pos += 6 + nl;
        count++;
      }
      dir.close();
      j.outLen = pos;
      j.r0 = count;
      return F_OK;
    }
    case OP_OPEN:
      if (!wavPath(j.name)) return F_BAD_NAME;
      if (upload) upload.close();
      upload = sd.open(TMP_NAME, O_WRONLY | O_CREAT | O_TRUNC);
      uploaded = 0;
      return upload ? F_OK : F_IO;
    case OP_WRITE:
      if (!upload) return F_IO;
      if (j.a0 != uploaded) return F_OFFSET;
      if (upload.write(j.data, j.len) != j.len) return F_FULL;
      uploaded += j.len;
      return F_OK;
    case OP_CLOSE: {
      if (!upload || !wavPath(j.name)) return F_BAD_NAME;
      bool whole = uploaded == j.a0;
      bool synced = upload.sync();
      upload.close();
      if (!whole || !synced) { sd.remove(TMP_NAME); return whole ? F_IO : F_OFFSET; }
      if (sd.exists(j.name)) sd.remove(j.name);
      if (!sd.rename(TMP_NAME, j.name)) return F_IO;
      reindex();
      return F_OK;
    }
    case OP_DELETE: {                      // a file, or an empty folder
      if (!pathOk(j.name, false)) return F_BAD_NAME;
      FsFile f;
      if (!f.open(j.name, O_RDONLY)) return F_NO_FILE;
      bool isDir = f.isDir();
      f.close();
      if (isDir ? !sd.rmdir(j.name) : !sd.remove(j.name)) return isDir ? F_NOT_EMPTY : F_IO;
      reindex();
      return F_OK;
    }
    case OP_MKDIR:
      if (!pathOk(j.name, false)) return F_BAD_NAME;
      if (sd.exists(j.name)) return F_EXISTS;
      return sd.mkdir(j.name, false) ? F_OK : F_IO;
    case OP_MOVE:                          // a directory change on the card: instant, whatever the size
      if (!pathOk(j.name, false) || !pathOk(to, false)) return F_BAD_NAME;
      if (!sd.exists(j.name)) return F_NO_FILE;
      if (sd.exists(to)) return F_EXISTS;
      if (!sd.rename(j.name, to)) return F_IO;
      reindex();
      return F_OK;
    case OP_COPY: {                        // starts a copy, card to card; OP_COPY_STEP does the work
      if (!wavPath(j.name) || !wavPath(to)) return F_BAD_NAME;
      if (sd.exists(to)) return F_EXISTS;
      if (copySrc) copySrc.close();
      if (copyDst) copyDst.close();
      copySrc = sd.open(j.name, O_RDONLY);
      if (!copySrc) return F_NO_FILE;
      copyDst = sd.open(COPY_TMP, O_WRONLY | O_CREAT | O_TRUNC);
      if (!copyDst) { copySrc.close(); return F_IO; }
      strlcpy(copyTo, to, sizeof copyTo);
      copyDone = 0;
      copyTotal = copySrc.fileSize();
      j.r0 = 0; j.r1 = copyTotal;
      return F_OK;
    }
    case OP_COPY_STEP: {                   // up to 64 KB; r0 = done, r1 = total; done when they're equal
      if (!copySrc || !copyDst) return F_IO;
      for (int k = 0; k < 8 && copyDone < copyTotal; k++) {      // 64 KB a step
        int n = copySrc.read(copyBuf, sizeof copyBuf);
        if (n <= 0) { closeAll(); return F_IO; }
        if (copyDst.write(copyBuf, n) != (size_t)n) { closeAll(); return F_FULL; }
        copyDone += n;
      }
      j.r0 = copyDone; j.r1 = copyTotal;
      if (copyDone < copyTotal) return F_OK;
      bool synced = copyDst.sync();
      copyDst.close();
      copySrc.close();
      if (!synced || !sd.rename(COPY_TMP, copyTo)) { sd.remove(COPY_TMP); return F_IO; }
      reindex();
      return F_OK;
    }
    case OP_READ: {                        // 4 KB from a0: out, r0 = bytes, r1 = the file's size
      if (!pathOk(j.name, false)) return F_BAD_NAME;
      if (!readFile || strcmp(readName, j.name)) {
        if (readFile) readFile.close();
        readFile = sd.open(j.name, O_RDONLY);
        if (!readFile || readFile.isDir()) { if (readFile) readFile.close(); return F_NO_FILE; }
        strlcpy(readName, j.name, sizeof readName);
      }
      j.r1 = readFile.fileSize();
      if (j.a0 > j.r1) return F_OFFSET;
      readFile.seekSet(j.a0);
      int n = readFile.read(j.out, FILE_CHUNK);
      if (n < 0) return F_IO;
      j.outLen = n;
      j.r0 = n;
      return F_OK;
    }
  }
  return F_OP;
}

void takeFileJob() {
  if (job.state != 1) return;
  job.status = fileOp(job);
  __dmb();
  job.state = 2;
}

void takeCommands() {
  Msg m;
  while (queue_try_remove(&toPlayer, &m)) command(m);
}

uint32_t msLeftover = 0;                 // output frames not yet counted as a whole millisecond (x 1000)
void mixBlock() {
  int32_t acc[BLOCK * 2];
  memcpy(acc, tail, sizeof acc);                       // the last block of sounds just stopped
  memset(tail, 0, sizeof tail);
  for (int v = 0; v < VOICES; v++) {
    Voice &vc = voice[v];
    if (!vc.active || vc.paused || vc.waitBar) continue;
    int32_t target = voiceQ14(vc);
    bool envelope = vc.fadeIn || vc.fadeOut;
    int32_t g0 = vc.curQ14, dg = target - vc.curQ14;
    vc.curQ14 = target;
    for (int i = 0; i < BLOCK; i++) {
      int32_t g = g0 + dg * i / BLOCK;
      if (vc.count < 2 && !(vc.count == 1 && vc.eof)) {   // the last frame is played on its own
        if (vc.eof) { finishVoice(v); break; }        // a file shorter than it says
        st.underruns++;
        break;                                        // the card fell behind: this voice is silent briefly
      }
      if (envelope) g = loopEnvelope(vc, g);
      int a = vc.head * 2, b = vc.count > 1 ? ((vc.head + 1) % BUF_FRAMES) * 2 : a;
      int32_t l = vc.buf[a] + (((vc.buf[b] - vc.buf[a]) * (int32_t)(vc.frac >> 1)) >> 15);
      int32_t r = vc.buf[a + 1] + (((vc.buf[b + 1] - vc.buf[a + 1]) * (int32_t)(vc.frac >> 1)) >> 15);
      acc[i * 2] += (l * g) >> 14;
      acc[i * 2 + 1] += (r * g) >> 14;
      vc.frac += vc.step;
      bool on = true;
      while (vc.frac >= 65536 && vc.count && on) {
        vc.frac -= 65536; vc.head = (vc.head + 1) % BUF_FRAMES; vc.count--;
        on = mixStep(v);
      }
      if (!on) break;
    }
  }
  msLeftover += BLOCK * 1000;
  uint32_t ms = msLeftover / OUT_RATE;
  msLeftover -= ms * OUT_RATE;
  if (ms) updateFades(ms);
  for (int i = 0; i < BLOCK && pipLeft > 0; i++, pipLeft--) {          // the pip, over whatever plays
    int done = PIP_FRAMES - pipLeft, ramp = done < PIP_RAMP ? done : pipLeft < PIP_RAMP ? pipLeft : PIP_RAMP;
    int32_t a = pipAmp * ramp / PIP_RAMP;
    pipPhase += (uint32_t)(((uint64_t)1000 << 32) / OUT_RATE);
    int32_t v = (int32_t)(sinf((float)pipPhase * (2.0f * PI / 4294967296.0f)) * a);
    acc[i * 2] += v;
    acc[i * 2 + 1] += v;
  }
  int32_t m0 = masterQ14, dm = masterTarget - masterQ14;
  masterQ14 = masterTarget;
  if (m0 == 0 && dm == 0) silentBlocks++;
  for (int i = 0; i < BLOCK; i++) {
    int32_t m = m0 + dm * i / BLOCK;
    if (m != 16384) { acc[i * 2] = (acc[i * 2] * m) >> 14; acc[i * 2 + 1] = (acc[i * 2 + 1] * m) >> 14; }
    int32_t l = constrain(acc[i * 2], -32768, 32767), r = constrain(acc[i * 2 + 1], -32768, 32767);
    i2s.write16((int16_t)l, (int16_t)r);
  }
}
}  // namespace

// From the RP's first instant until the player starts I2S, the DAC's lines would float, and the PCM5100
// turns noise on its clock into static (heard at every reset and boot). Hold them low: no clock, silent.
static void __attribute__((constructor)) QuietDacAtBoot() {
  for (int pin : {I2S_BCK, I2S_BCK + 1, I2S_DIN}) {
    gpio_init(pin);
    gpio_put(pin, 0);
    gpio_set_dir(pin, GPIO_OUT);
  }
}

void RPU400Audio::begin(unsigned long) {
  if (started) return;
  queue_init(&toPlayer, sizeof(Msg), 128);
  queue_init(&fromPlayer, sizeof(Note), 128);
  started = true;          // core 1 waits for this in setup1()
}

int RPU400Audio::available() {
  if (started) takeNotes();
  return outCount;
}

int RPU400Audio::read() {
  if (!outCount) return -1;
  uint8_t b = outBuf[outHead];
  outHead = (outHead + 1) % sizeof outBuf;
  outCount--;
  return b;
}

size_t RPU400Audio::write(const uint8_t *buf, size_t n) {
  if (!started) return n;
  takeNotes();
  for (size_t i = 0; i < n; i++)
    if (fromGame.take(buf[i])) fromGamePacket(fromGame.pkt, fromGame.len);
  return n;
}

void setup1() {
  while (!started) delay(1);
  i2s.setBCLK(I2S_BCK);
  i2s.setDATA(I2S_DIN);
  i2s.setBitsPerSample(16);
  i2s.setBuffers(8, 256);
  bool ringOk = i2s.begin(OUT_RATE);
  SPI1.setRX(SD_MISO);
  SPI1.setCS(SD_CS);
  SPI1.setSCK(SD_SCK);
  SPI1.setTX(SD_MOSI);
  for (uint32_t mhz : {50u, 25u, 12u}) {             // the fastest the card and its wiring take
    if (sd.begin(SdSpiConfig(SD_CS, DEDICATED_SPI, SD_SCK_MHZ(mhz), &SPI1)) && root.open("/")) { cardOk = true; cardMHz = mhz; break; }
    sd.end();
  }
  if (cardOk) { shortenLongNames(root, 0, 0); indexCard(); }
  publishIndex();
  indexReady = true;
  unsigned fromSlot = 0;
  for (auto &t : tracks) fromSlot += t.dir == D_SLOT;
  Serial.printf("RPU400 audio: card %s (%lu MHz), %u tracks, %u from slot%d\n", cardOk ? "ok" : "MISSING",
                (unsigned long)cardMHz, (unsigned)tracks.size(), fromSlot, launchedSlot());
  setStatus("audio: out %s, card %s %luMHz, %u tracks (%u slot%d)", ringOk ? "ok" : "FAILED", cardOk ? "ok" : "none",
            (unsigned long)cardMHz, (unsigned)tracks.size(), fromSlot, launchedSlot());
}

void loop1() {
  if (silenced) {
    static bool done = false;
    if (!done) { for (int i = 0; i < VOICES; i++) stopVoice(i); done = true; }
  }
  takeFileJob();
  takeCommands();
  takeFolderJob();                                     // after the commands: core 0's stops are in
  if (ringSilence) { ringSilence = false; ringSilent = true; }
  while (i2s.availableForWrite() >= BLOCK) mixBlock();
  // top up the voice with the least buffered
  int need = -1;
  for (int v = 0; v < VOICES; v++) {
    Voice &vc = voice[v];
    if (vc.active && !vc.eof && BUF_FRAMES - vc.count >= READ_FRAMES && (need < 0 || vc.count < voice[need].count)) need = v;
  }
  if (need >= 0) refill(voice[need]);

  int active = 0;
  for (auto &vc : voice) active += vc.active;
  if ((uint32_t)active > st.maxVoices) st.maxVoices = active;
  static uint32_t lastPrint = 0, lastSum = 0;
  uint32_t sum = st.plays + st.missing + st.badFile + st.underruns + st.readErrs + dropsIn + st.maxVoices;
  if (millis() - lastPrint > 3000 && sum != lastSum) {
    lastPrint = millis(); lastSum = sum;
    setStatus("audio: plays %lu missing %lu bad %lu under %lu", st.plays, st.missing, st.badFile, st.underruns);
    Serial.printf("AUD plays %lu missing %lu bad %lu underruns %lu readErr %lu maxOpen %lu us maxRead %lu us voices %d (max %lu) dropped %lu\n",
                  st.plays, st.missing, st.badFile, st.underruns, st.readErrs, st.maxOpenUs, st.maxReadUs, active,
                  st.maxVoices, (unsigned long)dropsIn);
  }
}

// PinNode 400 update: the node halts the RP to flash it, and the DAC then repeats its buffers forever.
// Stop every sound and give the mixer time to fill them all with silence (8 x 256 frames, 46 ms).
extern "C" void PinNode400_AudioSilence() {
  if (!started) return;
  silenced = true;
  delay(150);
}

// RPU Rev 400, around an EEPROM flash write (it pauses this player's core): ease the output to silence
// and wait until the DAC's buffers hold only silence (8 x 256 frames), then back up afterwards
extern "C" void PinNode400_AudioHold(bool hold) {
  if (!started) return;
  if (!hold) { masterTarget = 16384; return; }
  silentBlocks = 0;
  masterTarget = 0;                                    // fade the output out (a block)
  uint32_t t0 = millis();
  while (silentBlocks < 2 && millis() - t0 < 50) tight_loop_contents();
  ringSilent = false;
  ringSilence = true;                                  // then core 1 zeroes the whole ring
  while (!ringSilent && millis() - t0 < 100) tight_loop_contents();
}

// PinNode 400: the player's newest status line, once (the PinNode library sends it to the node log)
extern "C" int PinNode400_AudioStatus(char *out, unsigned int size) {
  if (!started || statusSeq == statusSent) return 0;
  statusSent = statusSeq;
  __dmb();
  strlcpy(out, statusLine, size);
  return 1;
}

// PinNode 400: the app plays a file from the card on the machine (the library's SOUND_PREVIEW). op 1 play
// (replacing any preview), 0 stop. Returns PINNODE_PREVIEW_ states: 0 starting (PinNode400_PreviewPoll
// says when it plays), 1 stopped, 2 bad name, 3 not now (the card is busy with files).
extern "C" int PinNode400_Preview(int op, const char *path) {
  if (!started) return 4;
  takeNotes();
  for (int i = 0; i < VOICES; i++)
    if (slot[i].active && slot[i].track == PREVIEW_TRACK) freeSlot(i);
  previewEnd = 0;
  previewOpened = false;
  if (!op) return 1;
  if (!wavPath(path)) return 2;
  if (fileSession) return 3;
  startTrack(TRK_PLAY_POLY, PREVIEW_TRACK, false, path);
  return 0;
}

// What happened to the preview since the last call, once each: 10 its file opened and it plays (the
// first answer waits for this), 5 it ended, 6 the file didn't open; 0 nothing new
extern "C" int PinNode400_PreviewPoll() {
  if (!started) return 0;
  takeNotes();
  if (previewOpened) { previewOpened = false; return 10; }
  int e = previewEnd;
  previewEnd = 0;
  return e;
}

// PinNode 400: a volume pip (the PinNode library's PinNode_VolumePip, after a volume change)
extern "C" void PinNode400_Pip(int gainDb) {
  if (!started) return;
  Msg m = {};
  m.op = M_PIP;
  m.gainQ16 = (int32_t)gainDb * 65536;
  post(m);
}

// PinNode 400: the card's state for the node's health report (the PinNode library's CARD_STATUS)
extern "C" int PinNode400_CardStatus(unsigned int *tracksOut) {
  if (!indexReady) return 0;
  *tracksOut = trackCount;
  return cardOk ? 1 : 0;
}

// PinNode 400 bulk mode (the PinNode library's PinNodeBulk.h): one file op, run on core 1
extern "C" int PinNode400_FileOp(unsigned char op, const char *name, unsigned long arg0, unsigned long arg1,
                                 const unsigned char *data, unsigned int len, unsigned char *out,
                                 unsigned int *outLen, unsigned long *r0, unsigned long *r1) {
  if (!started) return 2;                  // no player running: no card
  job.op = op;
  strlcpy(job.name, name ? name : "", sizeof job.name);
  job.a0 = arg0; job.a1 = arg1;
  job.data = data; job.len = len;
  job.out = out; job.outLen = 0;
  job.r0 = job.r1 = 0;
  __dmb();
  job.state = 1;
  uint32_t t0 = millis();
  while (job.state != 2) {
    if (millis() - t0 > 5000) return 4;    // core 1 stuck: an I/O error to the node
    tight_loop_contents();
  }
  *outLen = job.outLen; *r0 = job.r0; *r1 = job.r1;
  job.state = 0;
  return job.status;
}

#else
// The host test rig: no sound
void RPU400Audio::begin(unsigned long) {}
int RPU400Audio::available() { return 0; }
int RPU400Audio::read() { return -1; }
size_t RPU400Audio::write(const uint8_t *, size_t n) { return n; }
#endif

#if (RPU_OS_HARDWARE_REV>=400)
RPU400Audio RPU400WTSerial;               // AudioHandler's WTSerial on the 400 boards (RPU400Audio.h)
#endif
