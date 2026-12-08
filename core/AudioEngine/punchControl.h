#ifndef AUDIOENGINE_PUNCHCONTROL_H_
#define AUDIOENGINE_PUNCHCONTROL_H_

// CE-CC: what drives the punch-in effects (libs/Audio/fx/punch.h).
// - Triggers: the perform FX PFX1/PFX2 Slot 1-3 (their value is the macro; slot = chain * 3 + its
//   slot), Shift+FX1/FX2 (PFX1 and PFX2's first slot, at the macro's top), and the Inserts page's preview (the slot as set, the macro left alone), and the
//   pattern's Punch FX1A-FX2C fx (patternOn, until a PFX Off: patternOff). A slot is in while any
//   of them holds it; the highest macro value wins.
// - A track playing a punch fx is routed as if armed while the fx lasts; the armed tracks
//   themselves do not change.
// - Routing: the tracks armed on the perform screen, after their faders, or every track when none
//   is armed. The line in can be armed too (kArmLineIn, the perform screen's centre button): it goes
//   in after its inserts, at its mix volume; with nothing armed it goes in with every track. Shift+FX1/FX2 use every track when the Config says so (mtConfig.common.punchShiftAll).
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
// UI side (perform engine): which perform tracks are armed, one bit per track, and kArmLineIn.
constexpr uint32_t kArmLineIn = 1u << 31; // past the tracks (kAllTracks): older firmware ignores it
void setArmedTracks(uint32_t mask);

// Sequencer side: a punch fx on a step of track brings slot in (value 0: the macro as set; 1..100:
// the macro) until patternOff releases it (slots: one bit per slot), or patternReleaseAll.
constexpr int kPatternSlots = 6;
void patternOn(int track, int slot, int value);
void patternOff(int track, uint8_t slots);
void patternReleaseAll();
// Panic: every trigger from every source and every pattern punch fx released, and the slots cut
// at once (no Release, no Spin-up).
void panic();

// UI side: the first slot held by hand (perform, Shift or the preview), or -1. Not the pattern's.
int handSlot();

// Audio side, once per block before the graph runs.
void prepareBlock();

} // namespace punch

#endif // AUDIOENGINE_PUNCHCONTROL_H_
