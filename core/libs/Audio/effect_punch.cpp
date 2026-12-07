#include "effect_punch.h"

#include <cr_section_macros.h>

#include "fx/punch.h"

namespace
{
__NOINIT(EXTERNAL_RAM) float busL[AUDIO_BLOCK_SAMPLES];
__NOINIT(EXTERNAL_RAM) float busR[AUDIO_BLOCK_SAMPLES];
__NOINIT(EXTERNAL_RAM) float outL[AUDIO_BLOCK_SAMPLES];
__NOINIT(EXTERNAL_RAM) float outR[AUDIO_BLOCK_SAMPLES];

constexpr float kToFloat = 1.0f / 32768.0f;

void toFloat(const audio_block_t* block, float* out)
{
    for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
        out[i] = block ? block->data[i] * kToFloat : 0.0f;
}

void halfChange(const float* processed, const float* bus, audio_block_t* block)
{
    for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
    {
        float v = (processed[i] - bus[i]) * 16384.0f;
        v = v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v;
        block->data[i] = static_cast<int16_t>(v);
    }
}
} // namespace

AUDIO_CORE_RAM void AudioEffectPunch::update(void)
{
    audio_block_t* inL = receiveReadOnly(0);
    audio_block_t* inR = receiveReadOnly(1);
    toFloat(inL, busL);
    toFloat(inR, busR);
    if (inL)
        release(inL);
    if (inR)
        release(inR);

    for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
    {
        outL[i] = busL[i];
        outR[i] = busR[i];
    }
    if (!punch::process(outL, outR, AUDIO_BLOCK_SAMPLES))
        return;

    audio_block_t* blockL = allocate();
    audio_block_t* blockR = allocate();
    if (blockL && blockR)
    {
        halfChange(outL, busL, blockL);
        halfChange(outR, busR, blockR);
        transmit(blockL, 0);
        transmit(blockR, 1);
    }
    if (blockL)
        release(blockL);
    if (blockR)
        release(blockR);
}
