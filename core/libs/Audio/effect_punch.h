#ifndef LIBS_AUDIO_EFFECT_PUNCH_H_
#define LIBS_AUDIO_EFFECT_PUNCH_H_

// CE-CC: the punch-in effects (fx/punch) on the armed tracks.
// Inputs: the bus of the armed tracks, after their faders. Outputs: half the change the punch-in
// effects make to that bus, added at gain 2 to the tracks mixer, which already carries the tracks
// themselves. Halved because the change can be up to twice full scale. Nothing is sent while no
// punch-in effect is in. Triggers and routing come from punch::prepareBlock
// (AudioEngine/punchControl).

#include "AudioStream.h"

class AudioEffectPunch : public AudioStream
{
  public:
    AudioEffectPunch()
      : AudioStream(2, inputQueueArray)
    {
    }

    virtual void update(void);

  private:
    audio_block_t* inputQueueArray[2];
};

#endif // LIBS_AUDIO_EFFECT_PUNCH_H_
