#ifndef LIBS_AUDIO_FX_SHIFTER_H_
#define LIBS_AUDIO_FX_SHIFTER_H_

// CE-CC: the Shifter insert: pitch and formant shifting, independent or locked (TD-PSOLA).
// The input (as mono) is cut into grains two periods long, centred a period apart, at the pitch a YIN
// detector finds; they are laid down again at the new pitch's spacing. Read faster or slower, each
// grain moves the formants. When nothing is pitched (noise, silence) the grains are cut at a fixed
// length and the result is a plain granular shift. SLOPPY lets the tracking slip, for the glitches.
// All its state is in the slot's delay line (8 KB, zeroed by insertfx::reset), so it is plain data.

#include <cstdint>

namespace shifter
{

constexpr int kMemoryBytes = 8192; // insertfx: 2 x kDelayLength floats
constexpr int kMaxVoices = 3;      // CE-CC 1.1.80: POLY

struct Params
{
    float pitch;   // semitones, with the cents
    float formant; // semitones the formants move (with the pitch when locked)
    bool lock;
    float sloppy;  // 0..1
    float mix;     // 0..1
    bool better;   // TRACK: BETTER: a longer, low-passed look, held through short gaps, spikes ignored
    // CE-CC 1.1.79: hard-tune: following a MIDI channel, each voice goes to a held note's pitch (times
    // pitch's semitones) from the one tracked, whatever it sang; unpitched, its last shift holds.
    // 1.1.80: up to poly notes at once, a voice each (a held note keeps its voice, a new one takes the
    // nearest free), sliding over glide seconds; with none held the last ones stay.
    bool follow;               // CH set
    float notesHz[kMaxVoices]; // the newest held notes, oldest first
    int noteCount;
    int poly;    // 1..kMaxVoices
    float glide; // seconds, 0: none
};

// One block, in place; r may be null (mono). memory: kMemoryBytes, zeroed for a fresh start.
void process(void* memory, const Params& p, float* l, float* r, uint32_t n);

} // namespace shifter

#endif // LIBS_AUDIO_FX_SHIFTER_H_
