#ifndef LIBS_AUDIO_FX_NOTEBUS_H_
#define LIBS_AUDIO_FX_NOTEBUS_H_

// CE-CC 1.1.57: the notes the tracker plays on each MIDI channel, for effects that follow a note
// (Speek's EXCITE NOTE). Fed with every note the tracks send to a MIDI instrument (out on the ports or
// not: a channel nothing listens to works as an internal bus) and every note arriving on MIDI in,
// before the tracker's own handling. Last note wins; its note off lets go.

#include <cstdint>

namespace notebus
{

constexpr int kChannels = 16;

// channel 1..16
void noteOn(uint8_t channel, uint8_t note);
void noteOff(uint8_t channel, uint8_t note);
void releaseAll();

// The held note's frequency on channel 1..16 (A4 = 440 Hz at note 69), or 0 when none is held.
float heldHz(int channel);

} // namespace notebus

#endif // LIBS_AUDIO_FX_NOTEBUS_H_
