#ifndef LIBS_AUDIO_SLICESHAPE_H_
#define LIBS_AUDIO_SLICESHAPE_H_

// CE-CC: slice fades and fit to the grid (slice and beat slice modes), the values behind
// strInstrument::sliceFade and strInstrument::sliceFit. The audio side is in play_memory_slice.cpp.

#include <cstdint>

namespace sliceshape
{

constexpr uint8_t kFades = 8; // sliceFade 0 = off
// fade in and fade out in ms: the fade in is the sharper one
constexpr float kFadeInMs[kFades] = { 0.0f, 0.5f, 1.0f, 2.0f, 3.0f, 5.0f, 10.0f, 20.0f };
constexpr float kFadeOutMs[kFades] = { 0.0f, 5.0f, 10.0f, 20.0f, 40.0f, 60.0f, 100.0f, 200.0f };
constexpr const char* kFadeNames[kFades] = { "Off",     "0.5/5ms", "1/10ms",   "2/20ms",
                                             "3/40ms", "5/60ms",  "10/100ms", "20/200ms" };

// sliceFit: 0 off, 1-3 pitch so the slice lasts a whole number of 1/16, 1/8 or 1/4 notes,
// 4-6 play at the note's pitch and ping-pong loop to fill them
constexpr uint8_t kFits = 7;
constexpr bool fitLoops(uint8_t fit) { return fit >= 4; }
constexpr uint8_t fitRows(uint8_t fit) { return (uint8_t)(1u << ((fit - 1u) % 3u)); } // 1, 2, 4 rows

// The slice settings page shows Play Thru and the fit as one list, its "End":
// 0 Next (stop at the next slice), 1 Thru (to the sample end), 2-7 the fits 1-6.
constexpr uint8_t kEnds = 8;
constexpr const char* kEndNames[kEnds] = { "Cut",        "Play Thru", "P-fit 16th", "P-fit 8th",
                                           "P-fit 4th",  "Rev 16th",  "Rev 8th",    "Rev 4th" };
constexpr uint8_t endOf(uint8_t playThru, uint8_t fit) { return playThru ? 1 : (fit ? fit + 1 : 0); }

} // namespace sliceshape

#endif // LIBS_AUDIO_SLICESHAPE_H_
