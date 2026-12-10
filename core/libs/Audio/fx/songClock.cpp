#include "songClock.h"

#include <cmath>

namespace songclock
{
namespace
{
// .bss, plain data (zero before the first update)
float pos = 0.0f;
float rate = 0.0f;
bool wasPlaying = false;

// stopped, it wraps here to keep the float precise: a 16-step gate keeps its place, odd lengths jump
// once (34 minutes at 120 BPM)
constexpr float kWrap = 16384.0f;
} // namespace

void update(float seqRow, float rowsPerSample, bool playing)
{
    pos += rate * kBlock; // on by the last block
    rate = rowsPerSample > 0.0f ? rowsPerSample : 0.0f;
    if (playing)
    {
        const float err = seqRow - pos;
        if (!wasPlaying || std::fabs(err) > 0.5f)
            pos = seqRow; // started, jumped, looped, a new pattern
        else
            pos += 0.1f * err;
    }
    else if (pos >= kWrap)
    {
        pos -= kWrap;
    }
    wasPlaying = playing;
}

float row() { return pos; }
float rowsPerSample() { return rate; }

} // namespace songclock
