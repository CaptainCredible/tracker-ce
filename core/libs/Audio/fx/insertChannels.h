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
    kPunch = 13, // CE-CC: punch-in chain PFX1 (fx/punch), on the bus of the armed tracks
    kPunch2 = 14, // and PFX2, after it
    kChannelCount
};
inline bool isPunchChannel(ChannelId id) { return id == kPunch || id == kPunch2; }

// CE-CC: an insert slot's LFO (the punch-in slots have their own, in fx/punch). It moves one of the
// effect's parameters either way of its value by up to amount/2 % of its range, clamped.
struct Mod
{
    uint8_t target; // a parameter, or kParams and up for none
    uint8_t shape;  // lfo::Shape
    uint8_t rate;   // 0..127 (lfo::hz)
    int8_t amount;  // -100..100
};

struct Channel
{
    Slot slot[kSlots];
    State state[kSlots];
    Mod mod[kSlots];
    lfo::Run lfo[kSlots]; // runs while the channel is processed and the slot holds an effect
    bool sleeping;          // input silent and the tails have died out
    float inPeak, outPeak;  // since the UI last read them (0..1 full scale)
};

// Clears every channel and hands out the delay lines. Call once before audio starts.
void initChannels();

Channel& channel(ChannelId id);

constexpr int kReverbPool = 4; // reverbs that can run at once (64 KB each)
constexpr int kSmearMax = 4;    // CE-CC: Smears at once (each an FFT every 128 samples)

enum SetSlotResult : uint8_t
{
    kSetSlotOk,
    kSetSlotNoReverb,   // the reverb pool is empty
    kSetSlotPunchOnly,  // Asplode, Tape stop and Fade to Grey only go in the punch-in slots
    kSetSlotPunchTaken, // ... and only once there (both chains together)
    kSetSlotTooMany,    // CE-CC: kSmearMax Smears are in already
};

// UI side: replaces one slot (atomic with respect to the audio interrupt).
// Returns false, leaving the slot as it was, when a reverb is asked for and the pool is empty, or a
// punch-only effect is refused (result says why).
bool setSlot(ChannelId id, int slotIdx, const Slot& slot, SetSlotResult* result = nullptr);
const Slot& getSlot(ChannelId id, int slotIdx);
// UI side: an insert slot's LFO (not for the punch-in channels).
void setMod(ChannelId id, int slotIdx, const Mod& mod);
// True when the slot's LFO moves a parameter now.
bool modActive(const Channel& ch, int slotIdx);

bool hasActiveSlot(const Channel& ch);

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
