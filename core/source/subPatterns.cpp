#include "subPatterns.h"

#include "mtSequencer.h"

#include <cr_section_macros.h>
#include <string.h>

namespace subPatterns
{
__NOINIT(EXTERNAL_RAM) strSubPattern data[kCount];

void clear(strSubPattern& sp)
{
    sp.length = kDefaultLength;
    sp.division = kDefaultDivision;
    sp.reserved[0] = 0;
    sp.reserved[1] = 0;
    memset(sp.note, Sequencer::STEP_NOTE_EMPTY, sizeof(sp.note));
}

void clearAll()
{
    for (strSubPattern& sp : data)
    {
        clear(sp);
    }
}

void sanitize(strSubPattern& sp)
{
    if (sp.length < 1 || sp.length > kSteps)
    {
        sp.length = kDefaultLength;
    }
    if (sp.division >= kDivisionCount)
    {
        sp.division = kDefaultDivision;
    }
    for (int8_t& note : sp.note)
    {
        if (note < Sequencer::STEP_NOTE_OFF_DEFAULT)
        {
            note = Sequencer::STEP_NOTE_EMPTY;
        }
    }
}

bool isEmpty(const strSubPattern& sp)
{
    for (int8_t note : sp.note)
    {
        if (note != Sequencer::STEP_NOTE_EMPTY)
        {
            return false;
        }
    }
    return sp.length == kDefaultLength && sp.division == kDefaultDivision;
}

const char* divisionLabel(const strSubPattern& sp)
{
    static const char* const labels[kDivisionCount] = { "1/1", "1/2", "1/3", "1/4", "1/6", "1/8" };
    return labels[sp.division < kDivisionCount ? sp.division : kDefaultDivision];
}
} // namespace subPatterns
