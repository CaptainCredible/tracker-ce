#ifndef SOURCE_SUBPATTERNS_H_
#define SOURCE_SUBPATTERNS_H_

// CE-CC: sub-patterns.
//
// A sub-pattern (SP1 to SP16) is a short run of notes, nothing else: no instrument, no fx. A step
// with a note, an instrument and the Sub-pattern fx (Q, value n) plays SPn on its track:
//  - with the step's instrument, volume and its other fx;
//  - transposed by the step's note, kRootNote (C5) playing the SP's notes as written;
//  - kDivisions[division] sub-steps per step of the track, so finer than the pattern itself.
// It runs until its last row, or until the track plays a note, OFF, CUT or FADE of its own.
//
// The notes use the step note codes (Sequencer::STEP_NOTE_EMPTY, OFF, CUT, FADE, or 0 to 127).
// They are edited in the pattern editor, one page per SP below pattern 1, and kept in their own
// file beside the project (SubPatternsFile.h), so the project still opens on stock CE.

#include <stdint.h>

namespace subPatterns
{
constexpr int kCount = 16;
constexpr int kSteps = 128;
constexpr int kRootNote = 60; // C5
constexpr int kDivisionCount = 6;
constexpr uint8_t kDivisions[kDivisionCount] = { 1, 2, 3, 4, 6, 8 }; // sub-steps per step
constexpr uint8_t kDefaultDivision = 3;                               // 1/4
constexpr uint8_t kDefaultLength = 16;

// Plain data, no member defaults: the array lives in EXTERNAL_RAM, which is not ready for global
// initialisers (see strInsertSlot in mtStructs.h). clear() sets it up.
struct strSubPattern
{
    uint8_t length;   // rows, 1 to kSteps
    uint8_t division; // index into kDivisions
    uint8_t reserved[2];
    int8_t note[kSteps];
};

extern strSubPattern data[kCount];

void clear(strSubPattern& sp);
void clearAll();

// Keeps a sub-pattern read from a file in range.
void sanitize(strSubPattern& sp);

bool isEmpty(const strSubPattern& sp);

inline uint8_t substepsPerStep(const strSubPattern& sp)
{
    return kDivisions[sp.division < kDivisionCount ? sp.division : kDefaultDivision];
}

// "1/4" and so on.
const char* divisionLabel(const strSubPattern& sp);
} // namespace subPatterns

#endif /* SOURCE_SUBPATTERNS_H_ */
