#pragma once

#include <cstdint>

namespace polysynth
{
/**
 * CE-CC: what a voice is doing now, for the editor's drawing. Laid out as psyn's PsynLiveValue.
 * kind 0: a parameter's value now, after its modulation, in its own units.
 * kind 1: an envelope (paramId any of its settings): stage 0 idle, 1 attack, 2 hold, 3 decay,
 *         4 sustain, 5 release, + 0x80 if it moves in straight lines (else it is drawn curved);
 *         value its level 0..1; phase its progress 0..1, or -1.
 * kind 2: an LFO (paramId its rate or depth): value -1..1, phase 0..1.
 */
struct LiveValue
{
    int16_t paramId;
    uint8_t kind;
    uint8_t stage;
    float value;
    float phase;
};
} // namespace polysynth
