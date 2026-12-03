#include "patternImages.h"

#include <cr_section_macros.h>
#include <string.h>

namespace patternImages
{
__NOINIT(EXTERNAL_RAM) strBlockImage table[PATTERN_INDEX_MAX][kAllTracks];
__NOINIT(EXTERNAL_RAM) uint8_t known[PATTERN_INDEX_MAX];
__NOINIT(EXTERNAL_RAM) uint8_t lengths[PATTERN_INDEX_MAX];

void clearAll()
{
    memset(table, 0, sizeof(table));
    memset(known, 0, sizeof(known));
    memset(lengths, 0, sizeof(lengths));
}

bool isKnown(uint8_t patternIdx)
{
    return patternIdx == 0 || known[patternIdx - 1] != 0;
}

void update(uint8_t patternIdx, Sequencer::strPattern* pattern)
{
    if (patternIdx == 0)
    {
        return;
    }
    if (pattern == nullptr) // an empty pattern: no images
    {
        memset(table[patternIdx - 1], 0, sizeof(table[0]));
        lengths[patternIdx - 1] = 0;
        known[patternIdx - 1] = 1;
        return;
    }

    for (int t = 0; t < kAllTracks; t++)
    {
        Sequencer::strPattern::strTrack& track = pattern->track[t];
        const int length = track.length; // the last step
        uint32_t hash = 2166136261u;     // FNV-1a over the used steps
        auto mix = [&hash](uint8_t byte) { hash = (hash ^ byte) * 16777619u; };
        int first = -1, last = -1, notes = 0, noteSum = 0;

        for (int s = 0; s <= length && s <= Sequencer::MAXSTEP; s++)
        {
            Sequencer::strPattern::strTrack::strStep& step = track.step[s];
            const bool used = step.note != Sequencer::STEP_NOTE_EMPTY || step.hasAnyFx();
            if (!used)
            {
                continue;
            }
            if (first < 0)
            {
                first = s;
            }
            last = s;
            if (step.note >= 0)
            {
                notes++;
                noteSum += step.note;
            }
            mix(static_cast<uint8_t>(s));
            mix(static_cast<uint8_t>(step.note));
            mix(step.instrument);
            mix(static_cast<uint8_t>(step.volume));
            mix(static_cast<uint8_t>(step.micromove));
            for (const auto& fx : step.fx)
            {
                mix(fx.type);
                mix(fx.value);
            }
        }

        strBlockImage& img = table[patternIdx - 1][t];
        if (first < 0)
        {
            img = {};
            continue;
        }
        mix(static_cast<uint8_t>(length));
        const uint16_t folded = static_cast<uint16_t>(hash ^ (hash >> 16));
        img.hash = folded != 0 ? folded : 1;
        img.first = static_cast<uint8_t>(first * 255 / (length + 1));
        img.last = static_cast<uint8_t>((last + 1) * 255 / (length + 1));
        img.pitch = notes > 0 ? static_cast<uint8_t>(noteSum / notes) : strBlockImage::kNoPitch;
        img.reserved = 0;
    }
    lengths[patternIdx - 1] = static_cast<uint8_t>(pattern->track[0].length + 1);
    known[patternIdx - 1] = 1;
}
} // namespace patternImages
