#include "effect_insert.h"

// Ported from Tracker Enhanced (github.com/llozd/tracker-enhanced, MIT), as are fx/ and the
// master Inserts page. The mono-input handling is ours: CE voices play mono samples on the left only.

#if FEATURE_REALTIME_FX

#include <cr_section_macros.h>

namespace
{
__NOINIT(EXTERNAL_RAM) float bufL[AUDIO_BLOCK_SAMPLES];
__NOINIT(EXTERNAL_RAM) float bufR[AUDIO_BLOCK_SAMPLES];

constexpr float kToFloat = 1.0f / 32768.0f;

void toFloat(const audio_block_t* block, float* out)
{
    if (!block)
    {
        for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
            out[i] = 0.0f;
        return;
    }
    for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
        out[i] = block->data[i] * kToFloat;
}

// Returns true if any sample is not zero.
bool toInt16(const float* in, audio_block_t* block)
{
    int32_t any = 0;
    for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
    {
        float v = in[i] * 32768.0f;
        v = v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v;
        const int16_t s = static_cast<int16_t>(v);
        block->data[i] = s;
        any |= s;
    }
    return any != 0;
}
} // namespace

void AudioEffectInsert::update(void)
{
    insertfx::Channel& ch = insertfx::channel(channelId);

    if (!insertfx::hasActiveSlot(ch))
    {
        ch.sleeping = false;
        int32_t peak = 0;
        for (int c = 0; c < 2; c++)
        {
            audio_block_t* block = receiveReadOnly(c);
            if (block)
            {
                for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
                {
                    const int32_t v = block->data[i] < 0 ? -block->data[i] : block->data[i];
                    peak = v > peak ? v : peak;
                }
                transmit(block, c);
                release(block);
            }
        }
        // the meters still show the channel's level with every slot empty
        const float level = peak * kToFloat;
        ch.inPeak = level > ch.inPeak ? level : ch.inPeak;
        ch.outPeak = ch.inPeak;
        return;
    }

    const bool mono = monoInput;
    const bool widen = mono && insertfx::widensStereo(ch);
    const bool stereoOut = !mono || widen;

    audio_block_t* inL = receiveReadOnly(0);
    audio_block_t* inR = receiveReadOnly(1);
    if (mono && inR)
    {
        release(inR);
        inR = nullptr;
    }
    const bool silentInput = !inL && !inR;

    if (silentInput && ch.sleeping && !insertfx::keepsAwake(ch))
    {
        return;
    }
    ch.sleeping = false;

    toFloat(inL, bufL);
    if (mono)
    {
        for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
            bufR[i] = bufL[i];
    }
    else
    {
        toFloat(inR, bufR);
    }
    if (inL)
        release(inL);
    if (inR)
        release(inR);

    insertfx::processChannel(ch, bufL, stereoOut ? bufR : nullptr, AUDIO_BLOCK_SAMPLES);

    audio_block_t* outL = allocate();
    audio_block_t* outR = stereoOut ? allocate() : nullptr;
    if (!outL || (stereoOut && !outR))
    {
        if (outL)
            release(outL);
        if (outR)
            release(outR);
        return;
    }

    const bool soundL = toInt16(bufL, outL);
    const bool soundR = stereoOut && toInt16(bufR, outR);

    if (silentInput && !soundL && !soundR)
    {
        // The tails are done: stay quiet until the input has sound again.
        ch.sleeping = !insertfx::keepsAwake(ch); // CE-CC 1.1.79: a Loopr records the silence
    }
    else
    {
        transmit(outL, 0);
        if (outR)
            transmit(outR, 1);
    }
    release(outL);
    if (outR)
        release(outR);
}

#endif // FEATURE_REALTIME_FX
