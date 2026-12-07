#ifndef AUDIOENGINE_PUNCHCONTROL_H_
#define AUDIOENGINE_PUNCHCONTROL_H_

// CE-CC: what drives the punch-in effects (libs/Audio/fx/punch.h).
// - Triggers: the perform FX PFX1/PFX2 Slot 1-3 (their value is the macro; slot = chain * 3 + its
//   slot), Shift+FX1/FX2 (PFX1 and PFX2's first slot, at the macro's top), and the Inserts page's preview (the slot as set, the macro left alone). A slot is
//   in while any of them holds it.
// - Routing: the tracks armed on the perform screen, after their faders, or every track when none
//   is armed. Shift+FX1/FX2 use every track when the Config says so (mtConfig.common.punchShiftAll).
//   A synth part goes with any routed track whose last note played it.

#include <cstdint>

namespace punch
{

enum Source : uint8_t
{
    kSourcePerform,
    kSourceShift,
    kSourcePreview,
    kSourceCount
};

// UI side: value 0 releases; 1..100 holds the slot (the macro's value, for perform and Shift).
void trigger(int slot, Source source, int16_t value);
// Releases every trigger from source.
void releaseAll(Source source);
// UI side (perform engine): which perform tracks are armed, one bit per track.
void setArmedTracks(uint32_t mask);

// Audio side, once per block before the graph runs.
void prepareBlock();

} // namespace punch

#endif // AUDIOENGINE_PUNCHCONTROL_H_
