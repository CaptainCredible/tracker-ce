#ifndef LIBS_AUDIO_EFFECT_ASPLODE_H_
#define LIBS_AUDIO_EFFECT_ASPLODE_H_

// CE-CC: the shared Asplode on the armed tracks (see fx/asplodeEngine.h).
// Inputs: the bus of armed tracks, after their faders. Outputs: half the change Asplode makes to
// that bus, added at gain 2 to the tracks mixer, which already carries the tracks themselves.
// Settings come once per block from asplode::prepareBlock (AudioEngine/asplodeControl).

#include "AudioStream.h"
#include "fx/asplodeEngine.h"

class AudioEffectAsplode : public AudioStream
{
  public:
    AudioEffectAsplode();

    // routed: any track is on the bus. Nothing runs, and the recording is dropped, without one.
    void setControl(bool routed, bool pressed, float wet, const asplode::Params& params);

    virtual void update(void);

  private:
    audio_block_t* inputQueueArray[2];
    asplode::Engine engine;
    asplode::Params params;
    float wet = 1.0f;
    bool routed = false, pressed = false, idle = true;
};

#endif // LIBS_AUDIO_EFFECT_ASPLODE_H_
