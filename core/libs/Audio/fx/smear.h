#ifndef LIBS_AUDIO_FX_SMEAR_H_
#define LIBS_AUDIO_FX_SMEAR_H_

// CE-CC: the Smear insert: spectral blur and the sound of a low-bitrate codec. The input (as mono) is
// taken apart with a 512-point FFT every 128 samples (4x overlap, 11.6 ms latency); between LOW and HIGH
// each bin's level is smoothed over time (SMEAR), and QUALITY from hi-fi to smudged groups the bins
// into bands, rounds their levels, drops the quiet ones and cuts the top, as an encoder starved of
// bits does. DIFFUSE scatters the phases into a wash. All its state is in the slot's delay line (8 KB,
// zeroed by insertfx::reset), so it is plain data.

#include <cstdint>

namespace smear
{

constexpr int kMemoryBytes = 8192; // insertfx: 2 x kDelayLength floats

struct Params
{
    float quality; // 0 (hi-fi) .. 1 (smudged)
    float smear;   // 0..1: how long the levels take to follow
    float diffuse; // 0..1
    float low, high; // Hz: the bins outside pass untouched
    float mix;     // 0..1
    bool hold;     // the levels frozen; each frame new random phases, so it sounds on without input
};

// One block, in place; r may be null (mono). memory: kMemoryBytes, zeroed for a fresh start.
void process(void* memory, const Params& p, float* l, float* r, uint32_t n);

} // namespace smear

#endif // LIBS_AUDIO_FX_SMEAR_H_
