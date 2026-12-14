#ifndef LIBS_AUDIO_FX_NOTEBUS_H_
#define LIBS_AUDIO_FX_NOTEBUS_H_

// CE-CC 1.1.57: the notes the tracker plays on each MIDI channel, for effects that follow a note
// (Speek's EXCITE NOTE, Comb's and WaveFilter's CH). Fed with every note the tracks send to a MIDI
// instrument (out on the ports or not: a channel nothing listens to works as an internal bus) and
// every note arriving on MIDI in, before the tracker's own handling.
// CE-CC 1.1.74: up to kHeldMax notes held per channel (for Speek's POLY); the newest is "the" note.

#include <cstdint>

namespace notebus
{

constexpr int kChannels = 16;
constexpr int kHeldMax = 8;

// channel 1..16
void noteOn(uint8_t channel, uint8_t note);
void noteOff(uint8_t channel, uint8_t note);
void releaseAll();

// The newest held note's frequency on channel 1..16 (A4 = 440 Hz at note 69), or 0 when none is held.
float heldHz(int channel);

// The newest max (up to kHeldMax) held notes' frequencies on channel 1..16, oldest first. Returns
// how many.
int heldNotes(int channel, float* hz, int max);

// CE-CC 1.1.79: when the newest held note on channel 1..16 was pressed (a count that grows with each
// press anywhere), 0 when none is held: a change is a new note.
uint32_t newestPress(int channel);

} // namespace notebus

#endif // LIBS_AUDIO_FX_NOTEBUS_H_
