#pragma once

#include "AudioStream.h"

class Synth;

// CE-CC 1.1.104: the visual synth editor's scope: one part's own sound (before its inserts), kept
// while the editor shows a waveform
namespace synthscope
{
constexpr int kSize = 1024; // samples kept: two periods and the search for the start, down to about A#2
extern volatile int8_t part; // the part captured, -1 none
extern int16_t ring[kSize];
extern volatile uint32_t written; // samples written so far (the ring's position)
// UI side: the last count samples, oldest first, into out; false when none were captured
bool take(int16_t* out, int count);
} // namespace synthscope

class PolySynth : public AudioStream
{
  public:
    PolySynth(void)
      : AudioStream(0, NULL)
    {
    }

    void init(Synth* trackerSynth);
    void setGain(int idx, float gainDB);
    virtual void update(void) override;

    static constexpr int kSend1Offset = 2 * kSynthParts;
    static constexpr int kSend2Offset = 3 * kSynthParts;
    static constexpr int kRightChannelOffset = kSynthParts;

  private:
    Synth* trackerSynth = nullptr;
    bool isBlocked = true;
    float gainDB[kSynthParts] = {};
    uint8_t overloadCooldownBlocks = 0;
};
