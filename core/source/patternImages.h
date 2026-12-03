#ifndef SOURCE_PATTERNIMAGES_H_
#define SOURCE_PATTERNIMAGES_H_

// CE-CC: the song grid's block images (blockImage.h), one per pattern and track. They follow every
// change of a pattern through cFileManager::updatePatternBitmask(); patterns not seen since the
// project was opened are read one at a time by the song editor (isKnown(), then update()).

#include "blockImage.h"
#include "mtSequencer.h"
#include "mtStructs.h"

namespace patternImages
{
// [pattern - 1][track], the tracks in pattern order (bit order of allPatternsBitmask)
extern strBlockImage table[PATTERN_INDEX_MAX][kAllTracks];
// [pattern - 1]: its length in steps, 0: not known
extern uint8_t lengths[PATTERN_INDEX_MAX];

void clearAll();
bool isKnown(uint8_t patternIdx);
// pattern null: the pattern is empty
void update(uint8_t patternIdx, Sequencer::strPattern* pattern);
} // namespace patternImages

#endif // SOURCE_PATTERNIMAGES_H_
