#include "mtEffectBpm.h"
#include "AudioStream.h"
#include "core/interfacePopups.h"
#include "mtStructs.h"

#include <cmath>

mtEffectBpm sampleEditorBpmRepitch(false);
mtEffectBpm sampleEditorBpmStretch(true);

namespace
{
constexpr uint32_t kBlock = 8192;
constexpr uint32_t kMinGranules = 4;
constexpr float kMinBpm = 20.0f;
} // namespace

float mtEffectBpm::guessBpm(uint32_t samples)
{
    if (samples < 64)
        return 120.0f;
    const float seconds = samples / AUDIO_SAMPLE_RATE_EXACT;
    float bars = 1.0f;
    float bpm = 240.0f * bars / seconds;
    for (int i = 0; i < 16 && bpm < 85.0f; i++)
    {
        bars *= 2.0f;
        bpm = 240.0f * bars / seconds;
    }
    for (int i = 0; i < 16 && bpm >= 170.0f; i++)
    {
        bars *= 0.5f;
        bpm = 240.0f * bars / seconds;
    }
    return roundf(bpm * 10.0f) / 10.0f;
}

void mtEffectBpm::setParameter(float& value, int idx)
{
    switch (idx)
    {
        case IN_BPM:
            // 0: a guess from the sample's length
            if (value < kMinBpm)
                value = guessBpm(mtProject.instrument[mtProject.values.lastUsedInstrument].sample.length);
            inBpm = value;
            break;
        case OUT_BPM:
            // 0: the project's tempo
            if (value < kMinBpm)
                value = mtProject.values.globalTempo;
            outBpm = value;
            break;
        default: break;
    }
}

uint32_t mtEffectBpm::getExpectedProcessLength()
{
    if (inBpm < kMinBpm || outBpm < kMinBpm)
        return 0;
    return (uint32_t)((double)confirmed[0].selection.length * inBpm / outBpm + 0.5);
}

bool mtEffectBpm::startProcess()
{
    inLength = confirmed[0].selection.length;
    outLength = getExpectedProcessLength();
    done = 0;
    state = false;
    if (inLength < 2 || outLength < 2)
        return false;
    if (outLength > EDIT_BUFF_SIZE / 2)
    {
        mtPopups.show(0, "Sample is too long!");
        return false;
    }

    for (int ch = 0; ch < kChannels; ch++)
    {
        src[ch] = confirmed[ch].selection.addr;
        dst[ch] = processed[ch].selection.addr;
    }

    if (stretch)
    {
        uint32_t sequence = (uint32_t)(AUDIO_SAMPLE_RATE_EXACT * 60.0f / (inBpm * 4.0f));
        if (outLength < sequence * kMinGranules)
            sequence = outLength / kMinGranules;
        if (inLength < sequence * kMinGranules)
            sequence = inLength / kMinGranules;
        if (sequence < 64)
            return false;
        for (int ch = 0; ch < kChannels; ch++)
            sola[ch].init(dst[ch], src[ch], inLength, outLength, sequence);
    }

    state = true;
    return true;
}

int32_t mtEffectBpm::processBlock()
{
    if (!state)
        return -1;

    uint32_t n = 0;
    if (stretch)
    {
        for (int ch = 0; ch < kChannels; ch++)
            n = sola[ch].processSequence();
        if (n == 0)
            state = false;
    }
    else
    {
        // linear interpolation, the last output sample on the last input sample
        n = std::min(kBlock, outLength - done);
        const double step = (double)(inLength - 1) / (double)(outLength - 1);
        for (int ch = 0; ch < kChannels; ch++)
        {
            const int16_t* in = src[ch];
            int16_t* out = dst[ch] + done;
            for (uint32_t i = 0; i < n; i++)
            {
                const double pos = (double)(done + i) * step;
                uint32_t k = (uint32_t)pos;
                if (k >= inLength - 1)
                    k = inLength - 2;
                const float frac = (float)(pos - k);
                const float v = in[k] + (in[k + 1] - in[k]) * frac;
                out[i] = (int16_t)lrintf(v);
            }
        }
        done += n;
        if (done >= outLength)
            state = false;
    }

    if (!state)
    {
        for (int ch = 0; ch < kChannels; ch++)
        {
            processed[ch].selection.length = outLength;
            processed[ch].area.length =
              confirmed[ch].area.length + (outLength - confirmed[ch].selection.length);
        }
    }
    return n;
}

bool mtEffectBpm::getProcessState()
{
    return state;
}
