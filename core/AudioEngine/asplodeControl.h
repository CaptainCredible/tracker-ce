#ifndef AUDIOENGINE_ASPLODECONTROL_H_
#define AUDIOENGINE_ASPLODECONTROL_H_

// CE-CC: what drives the shared Asplode (libs/Audio/effect_asplode.h).
// - Routing: the tracks armed on the perform screen go to its bus, after their faders. A synth part
//   goes with any armed track whose last note played it.
// - Trigger: either perform FX held above 0. "Asplowd" sets the wet/dry amount from its value;
//   "Asplode" sets the Config's macro parameter from its value. Held together, both apply.
//   Otherwise the Config's values are used (mtConfig.common.asplode*).

#include <cstdint>

namespace asplode
{

// The Config's macro choices, in the order of mtConfig.common.asplodeMacro.
enum Macro : uint8_t
{
    kMacroLevel,
    kMacroSpread,
    kMacroTime,
    kMacroStart,
    kMacroCrossfade,
    kMacroPitch,
    kMacroCount
};

// UI side (perform FX): the held value, 0 when released.
void setHeldWet(int16_t value);
void setHeldMacro(int16_t value);
// UI side (perform engine): which perform tracks are armed, one bit per track.
void setArmedTracks(uint32_t mask);

// Audio side, once per block before the graph runs.
void prepareBlock();

} // namespace asplode

#endif // AUDIOENGINE_ASPLODECONTROL_H_
