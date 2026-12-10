#ifndef LIBS_AUDIO_FX_SONGCLOCK_H_
#define LIBS_AUDIO_FX_SONGCLOCK_H_

// CE-CC: the song's position for tempo-synced inserts (the Trance Gate), in rows. Set once a block
// from the sequencer (live and in an offline render). While the song plays it follows the
// sequencer's row (a jump, a loop or a new pattern is followed at once, a block's jitter is smoothed);
// while it is stopped it runs on at the tempo.

#include <cstdint>

namespace songclock
{

constexpr int kBlock = 128; // AUDIO_BLOCK_SAMPLES

// Audio: at the start of each block. row: the sequencer's row and the fraction through it;
// rowsPerSample from the tempo; playing: the sequencer runs.
void update(float row, float rowsPerSample, bool playing);

// This block's row at its first sample, and rows per sample.
float row();
float rowsPerSample();

} // namespace songclock

#endif // LIBS_AUDIO_FX_SONGCLOCK_H_
