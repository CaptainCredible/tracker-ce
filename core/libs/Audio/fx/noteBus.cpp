#include "noteBus.h"

#include <cmath>

namespace notebus
{
namespace
{
volatile int8_t held[kChannels] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
}

void noteOn(uint8_t channel, uint8_t note)
{
    if (channel >= 1 && channel <= kChannels && note < 128)
        held[channel - 1] = static_cast<int8_t>(note);
}

void noteOff(uint8_t channel, uint8_t note)
{
    if (channel >= 1 && channel <= kChannels && held[channel - 1] == static_cast<int8_t>(note))
        held[channel - 1] = -1;
}

void releaseAll()
{
    for (int c = 0; c < kChannels; c++)
        held[c] = -1;
}

float heldHz(int channel)
{
    if (channel < 1 || channel > kChannels)
        return 0.0f;
    const int note = held[channel - 1];
    return note < 0 ? 0.0f : 440.0f * std::exp2((note - 69) / 12.0f);
}

} // namespace notebus
