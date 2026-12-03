#ifndef LIBS_AUDIO_FX_CASSETTE_H_
#define LIBS_AUDIO_FX_CASSETTE_H_

// Cassette: a tape machine, used as an insert effect (insertfx::kCassette).
//
// Signal path per sample: biased soft saturation (drive) -> written to the tape -> read back by a
// moving head with Hermite interpolation (wow: 0.9 / 1.37 Hz, flutter: 7.3 / 12.9 Hz, plus a slow
// random drift) -> one-pole high cut -> one-pole low cut -> hiss -> dropouts -> wet / dry blend.
//
// Stereo: the left tape is read by head A and the right tape by head B. At 0 head B follows head A
// exactly (one machine). Above 0 head B's wow and flutter run phase-shifted from A's and it gets its
// own drift, both growing with Stereo, and the difference between the heads is widened up to 2x.
// Hiss decorrelates too.
//
// Credit: the algorithm and its constants come from the Cassette master effect in LarkOS by -Arensi-
// (https://lark-tracker.github.io/lark-os/). It was reverse-engineered from the LarkOS 1.0.3 .ptf with
// the author's permission and rewritten from scratch; no LarkOS code was copied. The Stereo control is
// this fork's addition.

#include <cstdint>

namespace cassette
{

constexpr int kTapeLength = 1024; // per channel, a power of two (the read index is masked)

struct Params
{
    float drive, wow, flutter, lowCut, highCut, hiss, dropout, wet, stereo; // 0..1
};

// Plain data on purpose, no member defaults: instances live in EXTERNAL_RAM inside the insert
// state, which must have no global initialiser (see strInsertSlot in mtStructs.h). init() sets it up.
struct Machine
{
    Params current;
    // derived from the parameters
    float wowDepth, flutterDepth; // samples
    float driveGain, makeup;
    float highCutCoef, lowCutCoef;
    float hissLevel, dropoutChance, dropoutSmooth;
    // transport
    uint32_t writeIdx;
    int32_t controlCountdown;
    float delay, delayStep;   // head A
    float delayB, delayStepB; // head B
    float phase[4];
    float drift, driftB;
    // filters, hiss and dropouts
    float highCutL, highCutR, lowCutL, lowCutR;
    float hissState, hissStateB;
    float dropoutGain, dropoutTarget;
    int32_t dropoutHold;
    uint32_t rng;
};

// A fresh machine (heads at rest, filters empty). The tapes are cleared by the caller.
void init(Machine& m);

// New parameters; the machine keeps running.
void setParams(Machine& m, const Params& p);

// One block in place. tape points at 2 * kTapeLength floats (left tape, then right tape). r may be
// null: the input is mono, only head A is heard.
void process(Machine& m, float* tape, float* l, float* r, uint32_t n);

} // namespace cassette

#endif // LIBS_AUDIO_FX_CASSETTE_H_
