#include "mtSliceDetector.h"

#include <cmath>

mtSliceDetector sliceDetector;

namespace
{
// -55 dBFS as a mean square of int16 frames: (32768 * 10^(-55/20))^2
constexpr float kFloorMeanSquare = 32768.0f * 32768.0f * 3.1623e-6f;
constexpr float kQuiet = -200.0f; // the level of hops before the start

inline float dB(double meanSquare)
{
    return 10.0f * std::log10(static_cast<float>(meanSquare) + 1.0f);
}
} // namespace

void mtSliceDetector::start(int16_t* addr, uint32_t len, uint16_t* sliceTab, uint8_t* sliceNumber,
                            uint8_t sensitivity)
{
    if (addr == nullptr || len < 4 * kHop)
        return;
    const float s = (sensitivity > 100 ? 100 : sensitivity) / 100.0f;
    threshold = 9.0f - 7.0f * s;
    minGap = static_cast<uint32_t>((0.07f - 0.04f * s) * 44100.0f); // 70 ms .. 30 ms
    address = addr;
    length = len;
    slice = sliceTab;
    sliceNumberToWrite = sliceNumber;
    hops = len / kHop;
    hopIndex = 0;
    currentSlice = 0;
    for (auto& band : level)
        for (float& l : band)
            l = kQuiet;
    for (int i = 0; i < 3; i++)
    {
        onset[i] = 0.0f;
        loud[i] = false;
    }
    lastHit = -static_cast<int64_t>(minGap);
    soundBeforeHit = false;
    prev = addr[0];
    state = detectState::inProgress;
}

void mtSliceDetector::update()
{
    if (state == detectState::ended)
        return;
    for (uint32_t i = 0; i < kHopsPerUpdate && hopIndex < hops && currentSlice < MAX_SLICE_NUMBER; i++)
        hop();
    if (hopIndex >= hops || currentSlice >= MAX_SLICE_NUMBER)
    {
        if (currentSlice == 0)
            slice[currentSlice++] = 0;
        *sliceNumberToWrite = currentSlice;
        state = detectState::ended;
    }
}

void mtSliceDetector::hop()
{
    const int16_t* x = address + hopIndex * kHop;
    double sum = 0.0, slope = 0.0;
    int32_t last = prev;
    for (uint32_t i = 0; i < kHop; i++)
    {
        const int32_t v = x[i];
        const int32_t d = v - last;
        sum += static_cast<double>(v * v);
        slope += static_cast<double>(d * d);
        last = v;
    }
    prev = static_cast<int16_t>(last);

    float strength = 0.0f;
    uint8_t strongest = 0;
    for (int b = 0; b < 2; b++)
    {
        const float l = dB((b == 0 ? sum : slope) / kHop);
        const float ref = level[b][1] > level[b][2] ? level[b][1] : level[b][2]; // two and three hops back
        level[b][0] = level[b][1];
        level[b][1] = level[b][2];
        level[b][2] = level[b][3];
        level[b][3] = l;
        if (l - ref > strength)
        {
            strength = l - ref;
            strongest = static_cast<uint8_t>(b);
        }
    }
    onset[0] = onset[1];
    onset[1] = onset[2];
    onset[2] = strength;
    band[0] = band[1];
    band[1] = strongest;
    loud[0] = loud[1];
    loud[1] = loud[2];
    loud[2] = sum / kHop > kFloorMeanSquare;

    // the hop before this one: a hit if it stands out and is the strongest of the three
    if (hopIndex >= 1)
    {
        const uint32_t k = hopIndex - 1;
        if (onset[1] >= threshold && onset[1] >= onset[0] && onset[1] > onset[2] && (loud[1] || loud[2]))
        {
            const uint32_t at = attackStart(k, band[0]);
            if (static_cast<int64_t>(at) >= lastHit + static_cast<int64_t>(minGap))
            {
                if (currentSlice == 0 && soundBeforeHit && at >= minGap)
                    addSlice(0);
                addSlice(at);
                lastHit = at;
            }
        }
        else if (currentSlice == 0 && loud[1])
        {
            soundBeforeHit = true;
        }
    }
    hopIndex++;
}

// The attack of a hit found at hop k, on the band that showed it (0 the sound, 1 its slope: a hi-hat
// over a kick's tail is found on the slope): the band's peak in hops k-2..k+1, the quietest moment
// before it (a 32-frame envelope), and the first frame after that past a quarter of the way up; then
// 2 ms back, to the zero crossing nearest before that.
uint32_t mtSliceDetector::attackStart(uint32_t k, uint8_t onSlope) const
{
    const uint32_t from = k >= 2 ? (k - 2) * kHop : 1;
    uint32_t to = (k + 2) * kHop;
    if (to > length)
        to = length;
    auto value = [this, onSlope](uint32_t i) {
        const int32_t v = onSlope ? address[i] - address[i - 1] : address[i];
        return v < 0 ? -v : v;
    };
    int32_t peak = 0;
    uint32_t peakAt = from;
    for (uint32_t i = from; i < to; i++)
    {
        const int32_t a = value(i);
        if (a > peak)
        {
            peak = a;
            peakAt = i;
        }
    }
    constexpr uint32_t kEnv = 32;
    int32_t floor = peak;
    uint32_t floorAt = from;
    for (uint32_t i = from; i + kEnv <= peakAt; i += kEnv / 2)
    {
        int32_t m = 0;
        for (uint32_t j = i; j < i + kEnv; j++)
        {
            const int32_t a = value(j);
            if (a > m)
                m = a;
        }
        if (m <= floor)
        {
            floor = m;
            floorAt = i;
        }
    }
    const int32_t rise = floor + (peak - floor) / 4;
    uint32_t at = peakAt;
    for (uint32_t i = floorAt; i < peakAt; i++)
    {
        if (value(i) > rise)
        {
            at = i;
            break;
        }
    }
    constexpr uint32_t kBack = 88; // 2 ms
    at = at > kBack ? at - kBack : 0;
    for (uint32_t i = 0; i < 64 && at > 0; i++, at--)
    {
        if ((address[at] >= 0) != (address[at - 1] >= 0))
            break;
    }
    return at;
}

void mtSliceDetector::addSlice(uint32_t frame)
{
    if (currentSlice >= MAX_SLICE_NUMBER)
        return;
    const uint16_t pos = static_cast<uint16_t>(static_cast<uint64_t>(frame) * MAX_16BIT / length);
    if (currentSlice > 0 && pos <= slice[currentSlice - 1])
        return;
    slice[currentSlice++] = pos;
}

uint8_t mtSliceDetector::getState()
{
    return static_cast<uint8_t>(state);
}

uint8_t mtSliceDetector::getProgress()
{
    return hops > 0 ? static_cast<uint8_t>(static_cast<uint64_t>(hopIndex) * 100 / hops) : 100;
}
