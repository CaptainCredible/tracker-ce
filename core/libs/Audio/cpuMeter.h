#ifndef LIBS_AUDIO_CPUMETER_H_
#define LIBS_AUDIO_CPUMETER_H_

// CE-CC 1.1.101: the Inserts page's CPU view. While it is on, the audio update times each audio
// object (AudioStream::update_all) and each insert slot (insertfx::processChannel) in CPU cycles,
// and adds them up by channel: every AudioStream carries a tag, the insert channel it works for
// (insertfx::ChannelId), or none (the mixer, reverb, delay and output: shown with Master).
// Off, it costs one test of a flag per block and per slot.

#include <stdint.h>

class Timer;

namespace cpumeter
{
constexpr int kChannels = 17; // insertfx::kChannelCount (checked in cpuMeter.cpp)
constexpr int kSlots = 3;     // insertfx::kSlots
constexpr uint8_t kRest = kChannels; // the untagged objects' total
constexpr uint8_t kNoTag = 0xFF;     // an object not working for one channel
constexpr uint8_t kSelfTimed = 0xFE; // an object that adds its own parts (the synths, by part)

struct Totals
{
    uint32_t channel[kChannels + 1]; // by tag, kRest last
    uint32_t slot[kChannels][kSlots];
    uint32_t all;    // whole audio updates
    uint32_t blocks; // how many
};

extern volatile bool enabled;
extern Totals acc; // audio side: added to while enabled

void setTimer(Timer* timer);
uint32_t now(); // CPU cycles
uint32_t cyclesPerUs();

inline void addChannel(uint8_t tag, uint32_t cycles)
{
    acc.channel[tag < kChannels ? tag : kRest] += cycles;
}

// UI side: the totals since the last call (then cleared)
void take(Totals& out);
} // namespace cpumeter

#endif // LIBS_AUDIO_CPUMETER_H_
