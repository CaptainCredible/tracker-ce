#ifndef LIBS_AUDIO_FX_SIDECHAIN_H_
#define LIBS_AUDIO_FX_SIDECHAIN_H_

// CE-CC: three sidechain buses, SC1-SC3. An SC Send insert adds its channel's sound to one; a
// Vocoder takes its carrier from one, a compressor its detector. Inserts run in the audio graph's
// order, so a receiver reads what was sent in the last block (2.9 ms late), whatever the order.

#include <cstdint>

namespace sidechain
{

constexpr int kBuses = 3;
constexpr int kBlock = 128; // AUDIO_BLOCK_SAMPLES

// Clears the buses; before audio starts.
void init();
// Audio: at the start of each block (live and in an offline render): the last block's sends become
// readable and the buses are emptied for this one.
void nextBlock();
// Adds n samples (n <= kBlock) to bus 0..kBuses-1; r may be null (mono).
void send(int bus, const float* l, const float* r, uint32_t n, float gain);
// The last block's sum on a bus, kBlock samples a side; null when nothing was sent.
const float* left(int bus);
const float* right(int bus);

} // namespace sidechain

#endif // LIBS_AUDIO_FX_SIDECHAIN_H_
