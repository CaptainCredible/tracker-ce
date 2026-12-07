#include "effect_asplode.h"

#include <cr_section_macros.h>
#include <cstring>

namespace
{
// The 2 s recording, 16 bit per channel (about 345 KB). Not cleared: the engine only reads what it
// has recorded since routing started. Plain arrays, so no initialiser touches SDRAM before main().
__NOINIT(EXTERNAL_RAM) int16_t ringL[asplode::kCapacity];
__NOINIT(EXTERNAL_RAM) int16_t ringR[asplode::kCapacity];
} // namespace

AudioEffectAsplode::AudioEffectAsplode()
  : AudioStream(2, inputQueueArray)
  , params(asplode::defaultParams())
{
    engine.init(ringL, ringR); // only stores the pointers; nothing is written to the rings yet
}

void AudioEffectAsplode::setControl(bool routedNow, bool pressedNow, float wetNow,
                                    const asplode::Params& paramsNow)
{
    routed = routedNow;
    pressed = pressedNow;
    wet = wetNow;
    params = paramsNow;
}

AUDIO_CORE_RAM void AudioEffectAsplode::update(void)
{
    audio_block_t* inL = receiveReadOnly(0);
    audio_block_t* inR = receiveReadOnly(1);

    if (!routed)
    {
        if (inL)
            release(inL);
        if (inR)
            release(inR);
        if (!idle)
        {
            engine.reset(); // a new arming starts a new recording
            idle = true;
        }
        return;
    }
    idle = false;

    int16_t outL[AUDIO_BLOCK_SAMPLES], outR[AUDIO_BLOCK_SAMPLES];
    const bool any = engine.process(inL ? inL->data : nullptr, inR ? inR->data : nullptr, outL, outR,
                                    AUDIO_BLOCK_SAMPLES, pressed, wet, params);
    if (inL)
        release(inL);
    if (inR)
        release(inR);
    if (!any)
        return;

    audio_block_t* blockL = allocate();
    audio_block_t* blockR = allocate();
    if (blockL && blockR)
    {
        memcpy(blockL->data, outL, sizeof(outL));
        memcpy(blockR->data, outR, sizeof(outR));
        transmit(blockL, 0);
        transmit(blockR, 1);
    }
    if (blockL)
        release(blockL);
    if (blockR)
        release(blockR);
}
