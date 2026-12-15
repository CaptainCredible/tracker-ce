#ifndef EFFECTOR_MTEFFECTBPM_H_
#define EFFECTOR_MTEFFECTBPM_H_

// CE-CC: the selection from one tempo to another. BPM Repitch plays it faster or slower (the pitch
// follows, as a turntable); BPM Stretch keeps the pitch and changes the length (the Timestretch
// effects' SOLA, granules of a 1/16 at the in tempo).

#include "mtEffect.h"
#include "mtEffectTimestretch.h"

class mtEffectBpm : public mtEffect
{
  public:
    enum Params
    {
        IN_BPM,
        OUT_BPM
    };

    explicit mtEffectBpm(bool stretch)
      : stretch(stretch)
    {
    }

    virtual void setParameter(float& value, int idx) override;
    virtual bool startProcess() override;
    virtual int32_t processBlock() override;
    virtual bool getProcessState() override;
    virtual uint32_t getExpectedProcessLength() override;

    // The tempo a length most likely has: a power of two of bars in 4/4 that lands in 85-170 BPM
    static float guessBpm(uint32_t samples);

  private:
    const bool stretch;
    float inBpm = 120.0f;
    float outBpm = 120.0f;

    uint32_t inLength = 0;
    uint32_t outLength = 0;
    uint32_t done = 0;
    bool state = false;
    int16_t* src[kChannels] = {};
    int16_t* dst[kChannels] = {};
    SOLA sola[kChannels];
};

extern mtEffectBpm sampleEditorBpmRepitch;
extern mtEffectBpm sampleEditorBpmStretch;

#endif /* EFFECTOR_MTEFFECTBPM_H_ */
