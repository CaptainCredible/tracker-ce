#ifndef LIBS_AUDIO_FX_SPEECHCHIP_H_
#define LIBS_AUDIO_FX_SPEECHCHIP_H_

// CE-CC: the SpeechChip insert: an LPC speech chip. The input (as mono) is taken down to a chip's
// sample rate; every frame, linear prediction finds the filter its vocal tract would be (as reflection
// coefficients, quantised to BITS like a chip's ROM) and its level. A buzz at the pitch the input has
// (or a fixed one) or noise is sent through that filter, held frame to frame, and played back with
// the chip's rate's aliasing. Low frame rates and few bits are the crunch.
// All its state is in the slot's delay line (8 KB, zeroed by insertfx::reset), so it is plain data.

#include <cstdint>

namespace speechchip
{

constexpr int kMemoryBytes = 8192; // insertfx: 2 x kDelayLength floats
constexpr int kMaxOrder = 16;
constexpr int kMaxVoices = 8; // CE-CC 1.1.74: EXCITE NOTE's POLY

enum Excite : uint8_t
{
    kTrack, // buzz at the input's pitch when it has one, noise when not
    kBuzz,  // buzz at TUNE semitones from 110 Hz, always
    kNoise, // whispered
    kNote,  // CE-CC 1.1.57: buzz at the note held on a MIDI channel (fx/noteBus), TUNE from it; silent between notes.
            // CE-CC 1.1.74: a buzz for each of up to POLY held notes, each sliding to its note over GLIDE
    kExciteCount
};

enum Rate : uint8_t
{
    k7k,  // 7.35 kHz
    k11k, // 11 kHz
    k22k, // 22 kHz
    kRateCount
};

struct Params
{
    Excite excite;
    float tune;      // semitones: moves the tracked pitch, or the fixed buzz from 110 Hz
    float frameRate; // Hz: new coefficients this often
    int bits;        // 2..8: the coefficients' resolution
    int order;       // 4..kMaxOrder
    Rate rate;
    float tone;      // Hz: the output's low pass
    float level;     // gain
    float mix;       // 0..1
    // kNote: the held notes' frequencies, oldest first (the newest poly of them), noteCount of them.
    // CE-CC 1.1.74: a buzz each, up to poly; a new note slides from where its voice was over glide.
    float notesHz[kMaxVoices];
    int noteCount;
    int poly;    // 1..kMaxVoices
    float glide; // seconds, 0 for none
};

// One block, in place; r may be null (mono). memory: kMemoryBytes, zeroed for a fresh start.
void process(void* memory, const Params& p, float* l, float* r, uint32_t n);

} // namespace speechchip

#endif // LIBS_AUDIO_FX_SPEECHCHIP_H_
