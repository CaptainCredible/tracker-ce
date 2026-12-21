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

/** CE-CC: an editor page's drawing from a plugin, laid out as psyn's PsynEditorPage. */
struct EditorPage
{
    uint8_t widget; // 0 auto, 1 envelope, 2 filter, 3 LFO, 4 wave, 5 custom
    uint8_t option;
    uint8_t flags; // 1: a straight-line envelope
    uint8_t reserved;
    int16_t bind[6];
    char title[12];
};

/** CE-CC: a plugin's drawing command, laid out as psyn's PsynDrawCmd. */
struct DrawCmd
{
    uint8_t op; // 1 line, 2 rect, 3 frame, 4 point, 5 strip, 6 to
    uint8_t color;
    uint8_t width;
    uint8_t reserved;
    int16_t x0, y0, x1, y1;
};
} // namespace polysynth
