#ifndef LIBS_AUDIO_FX_INSERTCHANNELS_H_
#define LIBS_AUDIO_FX_INSERTCHANNELS_H_

// Insert slots of every audio channel: settings, state and delay lines (EXTERNAL_RAM).

#include "insertFx.h"
#include "lfo.h"

#if FEATURE_REALTIME_FX

namespace insertfx
{

enum ChannelId : uint8_t
{
    kTrack0 = 0, // 8 sample tracks
    kSynth0 = 8, // 3 synth parts
    kMaster = 11,
    kLineIn = 12, // CE-CC: the line in, before everything that monitors it (not the sampler's recording)
    kGroup0 = 13, // CE-CC 1.1.58: group buses GRP1 and GRP2, of the tracks and synths routed to them
    kGroup1 = 14,
    kPunch = 15, // CE-CC: punch-in chain PFX1 (fx/punch), on the bus of the armed tracks (13 until 1.1.57)
    kPunch2 = 16, // and PFX2, after it
    kChannelCount
};
inline bool isPunchChannel(ChannelId id) { return id == kPunch || id == kPunch2; }
inline bool isGroupChannel(ChannelId id) { return id == kGroup0 || id == kGroup1; }

// CE-CC: an insert slot's LFO (the punch-in slots have their own, in fx/punch). It moves one of the
// effect's parameters either way of its value by up to amount/2 % of its range, clamped.
// CE-CC 1.1.61: or one of the slot's macros (it then moves the macro's value, around 0 or the
// pattern's value, and the macro's destinations follow)
constexpr uint8_t kModMacroA = kParams, kModMacroB = kParams + 1, kModNone = 0xff;
struct Mod
{
    uint8_t target; // a parameter, kModMacroA/B, or kModNone
    uint8_t shape;  // lfo::Shape
    uint8_t rate;   // 0..lfo::kRateMax (lfo::hz)
    int8_t amount;  // -100..100
};

constexpr int kMacros = 2;
constexpr int kMacroDests = 2;
struct MacroDest
{
    uint8_t to;    // a parameter, or kParams and up for none
    int8_t amount; // -100..100
};

struct Channel
{
    Slot slot[kSlots];
    State state[kSlots];
    Mod mod[kSlots];
    lfo::Run lfo[kSlots]; // runs while the channel is processed and the slot holds an effect
    // CE-CC 1.1.59: macros A and B, two destinations each (a parameter, kParams and up for none, and how
    // far macro 100 moves it from its knob: -100..100 % of its range), and their values (0..100, -1
    // none: the knob's)
    uint8_t macroTo[kSlots][kMacros][kMacroDests];
    int8_t macroAmt[kSlots][kMacros][kMacroDests];
    int8_t macro[kSlots][kMacros];
    bool bypass[kSlots]; // CE-CC 1.1.59: the slot is skipped (settings kept)
    bool sleeping;          // input silent and the tails have died out
    float inPeak, outPeak;  // since the UI last read them (0..1 full scale)
};

// Clears every channel and hands out the delay lines. Call once before audio starts.
void initChannels();

Channel& channel(ChannelId id);

constexpr int kReverbPool = 4; // reverbs that can run at once (64 KB each)
constexpr int kCombPolyPool = 4; // CE-CC 1.1.76: Combs that can play polyphonic at once (others mono)
constexpr int kSmearMax = 4;    // CE-CC: Smears at once (each an FFT every 128 samples)
constexpr int kLooprPool = 2;   // CE-CC 1.1.79: Looprs at once (a kLoopSeconds stereo buffer each)

enum SetSlotResult : uint8_t
{
    kSetSlotOk,
    kSetSlotNoReverb,   // the reverb pool is empty
    kSetSlotPunchOnly,  // Tape stop only goes in the punch-in slots
    kSetSlotPunchTaken, // Asplode, Asplode2, Tape stop and Grey: once anywhere (inserts and punch-in)
    kSetSlotTooMany,    // CE-CC: kSmearMax Smears are in already
    kSetSlotNoLoopr,    // CE-CC 1.1.79: kLooprPool Looprs are in already
};

// UI side: replaces one slot (atomic with respect to the audio interrupt).
// Returns false, leaving the slot as it was, when a reverb is asked for and the pool is empty, or a
// punch-only effect is refused (result says why).
bool setSlot(ChannelId id, int slotIdx, const Slot& slot, SetSlotResult* result = nullptr);
const Slot& getSlot(ChannelId id, int slotIdx);
// UI side: an insert slot's LFO (not for the punch-in channels).
void setMod(ChannelId id, int slotIdx, const Mod& mod);
// CE-CC 1.1.59: an insert slot's macros A and B. UI side: their destinations.
void setMacroDests(ChannelId id, int slotIdx, const MacroDest (&dests)[kMacros][kMacroDests]);
// Sequencer side (the pattern's Macro 1A-3B fx): macro (0 A, 1 B) at 0..100 moves its destinations
// from their knobs by up to their amounts, and holds there until changed; -1 gives them back to the
// knobs. releaseMacros: every slot's back to its knobs (Stop).
void setMacro(ChannelId id, int slotIdx, int macro, int value);
void releaseMacros();
// UI side: the slot skipped or not, its settings kept.
void setBypass(ChannelId id, int slotIdx, bool bypass);
// True when the slot's LFO moves a parameter now.
bool modActive(const Channel& ch, int slotIdx);

bool hasActiveSlot(const Channel& ch);
// CE-CC 1.1.79: the channel must run even with no input (a Loopr records the silence and plays its loop).
bool keepsAwake(const Channel& ch);

// UI side: the channel's input and output peaks since the last call (then cleared), and a dynamics
// slot's gain reduction in dB (0 for other types).
void takeLevels(ChannelId id, float& in, float& out);
float gainReductionDb(ChannelId id, int slotIdx);

// True when a slot makes a mono input stereo (chorus, reverb), so the caller should feed it stereo.
bool widensStereo(const Channel& ch);

// Audio side: runs the channel's slots in place. r may be null for mono.
void processChannel(Channel& ch, float* l, float* r, uint32_t n);

// Audio side: one slot of a channel with the given settings (the punch-in slots modulate theirs),
// reverbs included. Punch-only types are not run here.
void runSlot(Channel& ch, int slotIdx, const Slot& slot, float* l, float* r, uint32_t n);

// Audio side: false until initChannels has run.
bool ready();

// Audio side: only measures the channel's level (in and out alike), for a channel whose slots are
// all off, so the Inserts page meters still move. r may be null for mono.
void meterChannel(Channel& ch, const float* l, const float* r, uint32_t n);

} // namespace insertfx

#endif // FEATURE_REALTIME_FX
#endif // LIBS_AUDIO_FX_INSERTCHANNELS_H_
