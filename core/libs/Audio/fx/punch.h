#ifndef LIBS_AUDIO_FX_PUNCH_H_
#define LIBS_AUDIO_FX_PUNCH_H_

// CE-CC: punch-in effects. Two chains, PFX1 and PFX2, of three slots each, run in that order (PFX1's
// slots, then PFX2's) on one bus (the armed tracks, see AudioEngine/punchControl). Each slot holds
// any insert effect, or Asplode, Tape stop or Fade to Grey (one of each over both chains), and comes
// in only while it is triggered: from the perform screen, Shift+FX1/FX2, or the Inserts page's
// preview. Slots are numbered 0..5 here: chain * 3 + slot. The effect and its parameters are the
// insert channels kPunch and kPunch2's slots (insertChannels); the rest of a slot's settings are here:
// - Wet, the mix while it is in (it fades in and out over kFadeMs);
// - the macro: which setting the trigger's value (1..100) sweeps over its whole range;
// - an attack/decay/sustain envelope, started by the trigger, that moves one setting by Amount. With
//   a sustain it holds there while triggered, then falls with the slot's Release (sustain 0: it runs
//   attack and decay through, as it always did);
// - an LFO (sine, triangle, square, saw, random or meander; 0.05..50 Hz, restarted by the trigger) that moves
//   the same setting either way of its value by up to Amount. Mod mode: the envelope, the LFO or both.
// The macro can also move the envelope's attack, decay, sustain and amount, the LFO's rate and amount, or the
// wet. Settings move once per audio block (2.9 ms).
// - Release: how long the slot takes to let go after the trigger ends. The macro's setting glides
//   back to the slot's own value over that time (a macro on the wet, or none, fades the wet out),
//   then the slot crossfades to dry. 0 lets go at once. Asplodes keep looping meanwhile; Tape stop
//   has its own Spin-up and ignores it.

#include "insertFx.h"
#include "lfo.h"

#if FEATURE_REALTIME_FX

#include <cstdint>

namespace punch
{

constexpr int kChains = 2;
constexpr int kChainSlots = insertfx::kSlots;
constexpr int kSlots = kChains * kChainSlots;
constexpr float kFadeMs = 5.0f;

// What the macro and the envelope move: an effect parameter (0..kParams-1), or one of these.
enum Target : uint8_t
{
    kTargetWet = insertfx::kParams,
    kTargetAttack,
    kTargetDecay,
    kTargetAmount,
    kTargetNone,
    // 1.1.34b: after None, so the files' targets keep their numbers
    kTargetLfoRate,
    kTargetLfoAmount,
    kTargetSustain, // 1.1.35b
    kTargetCount
};

enum ModMode : uint8_t
{
    kModEnvelope,
    kModLfo,
    kModBoth,
    kModCount
};

// fx/lfo's shapes (meander from 1.1.36b)
enum LfoShape : uint8_t
{
    kLfoSine = lfo::kSine,
    kLfoTriangle = lfo::kTriangle,
    kLfoSquare = lfo::kSquare,
    kLfoSaw = lfo::kSaw,
    kLfoRandom = lfo::kRandom,
    kLfoMeander = lfo::kMeander,
    kLfoShapeCount = lfo::kShapeCount
};

struct Settings
{
    uint8_t macroTarget; // Target
    uint8_t envTarget;   // Target (not the envelope's own)
    int8_t envAmount;    // -100..100 % of the target's range
    uint8_t envAttack;   // 0..127: 1 ms..10 s
    uint8_t envDecay;    // 0..127: 1 ms..10 s
    uint8_t wet;         // 0..100
    uint8_t release;     // 0: let go at once; 1..127: 10 ms..10 s
    uint8_t modMode;     // ModMode
    uint8_t lfoShape;    // LfoShape
    uint8_t lfoRate;     // 0..kLfoRateMax: 0.05..50 Hz (lfo::hz)
    int8_t lfoAmount;    // -100..100 % of the target's range, either way
    uint8_t envSustain;  // 0..100 %
};

constexpr int kWetMax = 100;
constexpr int kAmountMax = 100;
constexpr int kTimeMax = 127;
constexpr int kLfoRateMax = lfo::kRateMax; // CE-CC 1.1.91: to 50 Hz
constexpr int kSustainMax = 100;

// Range of a target for the given effect (min and max of its parameter, or of the extra setting).
// False when the target does not exist for that effect.
bool targetRange(insertfx::Type type, uint8_t target, int& min, int& max);

// The default settings for a slot holding type (macro on its most useful parameter).
Settings defaultSettings(insertfx::Type type);

// Envelope times, for the UI too.
float envelopeSeconds(int value);
float releaseSeconds(int value); // 0 for 0
float lfoHz(int value);
// Tape stop's times, for the UI too.
float tapeStopSeconds(int value);
float tapeSpinUpSeconds(int value); // 0 for 0: snap back

// Points the engines at their memory. Call once before audio starts (after insertfx::initChannels).
void init();

// UI side.
void setSettings(int slot, const Settings& settings);

// Audio side: the song's tempo, for Fade to Grey's delay.
void setTempo(float bpm);

// CE-CC 1.1.55, audio side: an Asplode, Asplode2 or Grey in an insert slot (insertfx::processChannel),
// on the same engines as the punch-in slots. pressed: the slot's macro is up. r may be null (mono).
// False when the block was left as it came.
bool runInsert(const insertfx::Slot& slot, bool pressed, float* l, float* r, uint32_t n);

// Audio side, once per block before process: whether the slot is triggered, and the macro's value
// (1..100), or -1 to leave the macro's target as set.
void setGate(int slot, bool on, int macro);

// UI side (Panic): every slot that is releasing or spinning up stops at once (the 5 ms fade).
// The triggers are released by the caller (punchControl's panic).
void cutAll();

// UI side, for the animations: a slot's state now.
struct Status
{
    bool in;      // fading in, in, releasing or fading out
    bool held;    // triggered
    int macro;    // the macro's value (1..100; while releasing, the trigger's), or -1
    float amount; // 0..1: how far it is in (its fade times its wet)
};
Status status(int slot);
// UI side, for the animations: the slot's effect parameters as the last block ran them (the
// macro, envelope and LFO applied). False when the slot is not in (out is left alone).
bool liveParams(int slot, int16_t* out);
// UI side, for the scope: the slot's LFO now (it runs whenever the slot holds an effect).
lfo::Run lfoState(int slot);
// UI side: the bus's peak (full scale 1) since the last call.
float takeBusLevel();

// Audio side: true when the bus is needed: a slot is triggered or still fading out, or an Asplode
// is waiting (it records all the time).
bool needsInput();

// Audio side: the bus through the slots, in place (full scale 1). Returns false when it left the
// audio as it was.
bool process(float* l, float* r, uint32_t n);

} // namespace punch

#endif // FEATURE_REALTIME_FX
#endif // LIBS_AUDIO_FX_PUNCH_H_
