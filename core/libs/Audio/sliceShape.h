#ifndef LIBS_AUDIO_SLICESHAPE_H_
#define LIBS_AUDIO_SLICESHAPE_H_

// CE-CC: sample fades (one shot, loops, slice, beat slice) and the slices' fit to the grid. The
// audio side is in play_memory_slice.cpp, the page in samplePlayback.
//
// Fades are stored in the instrument's unused name bytes: name[0] the fade in, name[1] the fade
// out (indexes into kFadeMs), name[2] = kFadeMagic once they are set. Without the magic the old
// slice preset (sliceFade, 1.1.83-1.1.88) is read instead, so those projects sound the same.

#include "mtStructs.h"
#include <cstdint>
#include <cstdio>

namespace sliceshape
{

// fade lengths in ms, index 0 = off
constexpr uint8_t kFadeSteps = 31;
constexpr uint16_t kFadeMs[kFadeSteps] = { 0,   1,   2,   3,   4,   5,   6,    8,    10,   12,  15,
                                           20,  25,  30,  40,  50,  60,  80,   100,  120,  150, 200,
                                           250, 300, 400, 500, 600, 800, 1000, 1500, 2000 };
constexpr char kFadeMagic = 'F';

// the old slice presets (sliceFade 1-7) as fade in / fade out steps
constexpr uint8_t kLegacyFades = 8;
constexpr uint8_t kLegacyIn[kLegacyFades] = { 0, 1, 1, 2, 3, 5, 8, 11 };   // 0.5 1 2 3 5 10 20 ms
constexpr uint8_t kLegacyOut[kLegacyFades] = { 0, 5, 8, 11, 14, 16, 18, 21 }; // 5 10 20 40 60 100 200 ms

inline uint8_t clampStep(uint8_t v) { return v < kFadeSteps ? v : kFadeSteps - 1; }

inline uint8_t fadeInStep(const strInstrument& ins)
{
    if (ins.name[2] == kFadeMagic)
        return clampStep((uint8_t)ins.name[0]);
    return kLegacyIn[ins.sliceFade & 7];
}

inline uint8_t fadeOutStep(const strInstrument& ins)
{
    if (ins.name[2] == kFadeMagic)
        return clampStep((uint8_t)ins.name[1]);
    return kLegacyOut[ins.sliceFade & 7];
}

inline void setFades(strInstrument& ins, uint8_t in, uint8_t out)
{
    ins.name[0] = (char)clampStep(in);
    ins.name[1] = (char)clampStep(out);
    ins.name[2] = kFadeMagic;
    ins.sliceFade = 0;
}

inline void fadeText(char* out, size_t size, uint8_t step)
{
    const uint16_t ms = kFadeMs[clampStep(step)];
    if (ms == 0)
        snprintf(out, size, "Off");
    else if (ms < 1000)
        snprintf(out, size, "%u ms", (unsigned)ms);
    else
        snprintf(out, size, "%u.%u s", (unsigned)(ms / 1000), (unsigned)((ms % 1000) / 100));
}

// the play modes that have fades
constexpr bool hasFades(uint8_t playMode)
{
    return playMode == playModeSingleShot || playMode == playModeLoopForward ||
           playMode == playModeLoopBackward || playMode == playModePingpong ||
           playMode == playModeSlice || playMode == playModeBeatSlice;
}
constexpr bool isSliceMode(uint8_t playMode)
{
    return playMode == playModeSlice || playMode == playModeBeatSlice;
}
constexpr bool isLoopMode(uint8_t playMode)
{
    return playMode == playModeLoopForward || playMode == playModeLoopBackward ||
           playMode == playModePingpong;
}

// sliceFit: 0 off, 1-3 pitch so the slice lasts a whole number of 1/16, 1/8 or 1/4 notes,
// 4-6 play at the note's pitch and ping-pong loop to fill them
constexpr uint8_t kFits = 7;
constexpr bool fitLoops(uint8_t fit) { return fit >= 4; }
constexpr uint8_t fitRows(uint8_t fit) { return (uint8_t)(1u << ((fit - 1u) % 3u)); } // 1, 2, 4 rows

// The slice settings page shows Play Thru and the fit as one list, its "End":
// 0 Cut (stop at the next slice), 1 Play Thru (to the sample end), 2-7 the fits 1-6.
constexpr uint8_t kEnds = 8;
constexpr const char* kEndNames[kEnds] = { "Cut",        "Play Thru", "P-fit 16th", "P-fit 8th",
                                           "P-fit 4th",  "Rev 16th",  "Rev 8th",    "Rev 4th" };
constexpr uint8_t endOf(uint8_t playThru, uint8_t fit) { return playThru ? 1 : (fit ? fit + 1 : 0); }

} // namespace sliceshape

#endif // LIBS_AUDIO_SLICESHAPE_H_
