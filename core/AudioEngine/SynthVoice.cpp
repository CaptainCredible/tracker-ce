#ifdef FEATURE_SYNTH
#include "SynthVoice.h"
#include "fx/insertChannels.h"

SynthVoice::SynthVoice()
{
}

void SynthVoice::init(Synth* synth)
{
    polySynth.init(synth);
    setCpuTags();
}

void SynthVoice::setCpuTags()
{
    for (int part = 0; part < kSynthParts; part++)
        for (int c = 0; c < Channels::kChannelsCount; c++)
            panningAmplifier[part][c].setCpuTag(static_cast<uint8_t>(insertfx::kSynth0 + part));
}

PolySynth* SynthVoice::getPolySynth()
{
    return &polySynth;
}

AudioAmplifier* SynthVoice::getPanningAmplifier(int synthIdx, Channels channel)
{
    assert(channel < Channels::kChannelsCount);
    assert(synthIdx < kSynthParts);

    return &panningAmplifier[synthIdx][channel];
}

#endif
