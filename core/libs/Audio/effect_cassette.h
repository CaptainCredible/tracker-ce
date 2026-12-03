#ifndef LIBS_AUDIO_EFFECT_CASSETTE_H_
#define LIBS_AUDIO_EFFECT_CASSETTE_H_

#include "AudioStream.h"

// Cassette: a tape machine on the master bus, between the tracks-and-sends mix and the limiter.
// Stereo in (0 = left, 1 = right), stereo out. It is an insert: wow and flutter bend the pitch of
// everything that goes through, so the wet signal is never mixed with an unbent copy except by Wet.
//
// Chain per channel: biased tanh saturation with automatic makeup -> 1024-sample tape delay read
// with Hermite interpolation (wow: 0.9 / 1.37 Hz, flutter: 7.3 / 12.9 Hz, plus a slow random drift)
// -> one-pole high cut -> one-pole low cut -> hiss -> dropouts -> wet / dry blend.
//
// Stereo: the left tape is read by head A and the right tape by head B. At 0 head B follows head A
// exactly (one machine). Above 0 head B's wow and flutter run phase-shifted from A's and it gets its
// own drift, both growing with Stereo, so the sides wobble apart. Hiss decorrelates too.
//
// Settings live in mtConfig.common.cassette*, 0-100 each, and are read once per block.
// Disabled, or Wet at 0, the block passes its input through untouched.
//
// Credit: the algorithm and its constants come from the Cassette master effect in LarkOS by -Arensi-
// (https://lark-tracker.github.io/lark-os/). It was reverse-engineered from the LarkOS 1.0.3 .ptf with
// the author's permission and rewritten from scratch; no LarkOS code was copied.
class AudioEffectCassette : public AudioStream
{
  public:
    AudioEffectCassette(void)
      : AudioStream(2, inputQueueArray)
    {
    }

    virtual void update(void);

    struct Params
    {
        float drive, wow, flutter, lowCut, highCut, hiss, dropout, wet, stereo; // 0..1
        bool operator==(const Params& o) const;
    };

  private:
    static constexpr int kTapeLength = 1024; // power of two, the read index is masked
    static constexpr int kControlInterval = 16;

    void recalc(const Params& p);
    void reset();
    void processSample(float inL, float inR, float& outL, float& outR);
    float nextRandom(); // 0..1
    float readTape(const float* tape, float readDelay) const;

    audio_block_t* inputQueueArray[2];

    Params current{};
    bool hasParams = false;
    bool needsReset = true;

    // derived from the parameters
    float wowDepth = 0, flutterDepth = 0;               // samples
    float wowRate1 = 0, wowRate2 = 0;                   // cycles per sample
    float flutterRate1 = 0, flutterRate2 = 0;
    float driveGain = 1, makeup = 1;
    float highCutCoef = 1, lowCutCoef = 0;
    float hissLevel = 0, dropoutChance = 0, dropoutSmooth = 0;

    // state
    float tapeL[kTapeLength];
    float tapeR[kTapeLength];
    uint32_t writeIdx = 0;
    float delay = 256.0f, delayStep = 0;
    int controlCountdown = 0;
    float phase[4] = { 0, 0, 0, 0 };
    float drift = 0;
    // read head B (right channel); follows head A exactly at Stereo 0
    float delayB = 256.0f, delayStepB = 0;
    float driftB = 0;
    float hissStateB = 0;
    float highCutL = 0, highCutR = 0, lowCutL = 0, lowCutR = 0;
    float hissState = 0;
    float dropoutGain = 1, dropoutTarget = 1;
    int dropoutHold = 0;
    uint32_t rng = 0x12345678u;
};

#endif /* LIBS_AUDIO_EFFECT_CASSETTE_H_ */
