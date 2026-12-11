#include "MixerAndFxs.h"

template<int voicesCount>
MixerAndFxs<voicesCount>::MixerAndFxs()
{

    connections.push_back(new AudioConnection(
      &preFxMixer[FxType::kReverb], 0, &polyverb, (int)MixerAndFxChannelType::kLeft));
    connections.push_back(new AudioConnection(
      &preFxMixer[FxType::kReverb], 0, &polyverb, (int)MixerAndFxChannelType::kRight));

    connections.push_back(new AudioConnection(&preFxMixer[FxType::kDelay], &shortDelay));

    // Punch-in: nothing on its bus until an effect is in (punch::prepareBlock sets the gains).
    for (int channel = 0; channel < (int)MixerAndFxChannelType::kChannelCount; channel++)
    {
        for (int input = 0; input < kPunchBusInputs; input++)
            punchBus[channel].gain(input, 0.0f);
        connections.push_back(new AudioConnection(&punchBus[channel], 0, &punch, channel));
        connections.push_back(new AudioConnection(&punch, channel, &tracksAndSynthMixer[channel], kPunchInput));
        tracksAndSynthMixer[channel].gain(kPunchInput, 2.0f);
    }

    // CE-CC 1.1.58: the group buses, empty until a track is routed (audioEngine::refreshGroups)
    for (int group = 0; group < kGroups; group++)
    {
        for (int channel = 0; channel < (int)MixerAndFxChannelType::kChannelCount; channel++)
        {
            for (int input = 0; input < kTracksAndSynthVoices; input++)
                groupBus[group][channel].gain(input, 0.0f);
            connections.push_back(new AudioConnection(&groupBus[group][channel], 0, &groupInsert[group], channel));
            connections.push_back(
              new AudioConnection(&groupInsert[group], channel, &tracksAndSynthMixer[channel], kGroupInput + group));
            tracksAndSynthMixer[channel].gain(kGroupInput + group, 1.0f);
        }
    }

    for (int channel = 0; channel < (int)MixerAndFxChannelType::kChannelCount; channel++)
    {
        connections.push_back(new AudioConnection(&tracksAndSynthMixer[channel],
                                                  0,
                                                  &tracksAndSendsMixer[channel],
                                                  TrackAndFxsChannels::kDryMixChannel));

        connections.push_back(new AudioConnection(
          &shortDelay, channel, &tracksAndSendsMixer[channel], TrackAndFxsChannels::kDelayChannel));

        connections.push_back(new AudioConnection(
          &polyverb, channel, &tracksAndSendsMixer[channel], TrackAndFxsChannels::kReverbChannel));

        connections.push_back(new AudioConnection(&polyverb, channel, &polyverbRMS[channel], 0));
        connections.push_back(new AudioConnection(&shortDelay, channel, &delayRMS[channel], 0));
        connections.push_back(
          new AudioConnection(&tracksAndSynthMixer[channel], 0, &dryMixRMS[channel], 0));
    }
}

template<int voicesCount>
AudioMixer<MixerAndFxs<voicesCount>::kSendsInputsCount>* MixerAndFxs<voicesCount>::getPreFxMixer(
  FxType type)
{
    return &preFxMixer[type];
}

template<int voicesCount>
AudioMixer<MixerAndFxs<voicesCount>::kTracksMixerInputs>*
MixerAndFxs<voicesCount>::getTracksMixer(MixerAndFxChannelType channel)
{
    return &tracksAndSynthMixer[(int)channel];
}

template<int voicesCount>
AudioMixer<MixerAndFxs<voicesCount>::kPunchBusInputs>*
MixerAndFxs<voicesCount>::getPunchBus(MixerAndFxChannelType channel)
{
    return &punchBus[(int)channel];
}

template<int voicesCount>
AudioMixer<MixerAndFxs<voicesCount>::kTracksAndSynthVoices>*
MixerAndFxs<voicesCount>::getGroupBus(int group, MixerAndFxChannelType channel)
{
    return &groupBus[group < 0 || group >= kGroups ? 0 : group][(int)channel];
}

template<int voicesCount>
AudioEffectInsert* MixerAndFxs<voicesCount>::getGroupInsert(int group)
{
    return &groupInsert[group < 0 || group >= kGroups ? 0 : group];
}

template<int voicesCount>
AudioEffectPunch* MixerAndFxs<voicesCount>::getPunch()
{
    return &punch;
}

template<int voicesCount>
AudioMixer<MixerAndFxs<voicesCount>::kTrackAndSendsMixerInputs>*
MixerAndFxs<voicesCount>::getTracksAndSendsMixer(MixerAndFxChannelType channel)
{
    return &tracksAndSendsMixer[(int)channel];
}

template<int voicesCount>
AudioEffectShortDelay* MixerAndFxs<voicesCount>::getDelay()
{
    return &shortDelay;
}

template<int voicesCount>
AudioEffectPolyverb* MixerAndFxs<voicesCount>::getPolyverb()
{
    return &polyverb;
}

template<int voicesCount>
AudioAnalyzeRMS* MixerAndFxs<voicesCount>::getDelayRMS(MixerAndFxChannelType channel)
{
    return &delayRMS[(int)channel];
}

template<int voicesCount>
AudioAnalyzeRMS* MixerAndFxs<voicesCount>::getPolyverbRMS(MixerAndFxChannelType channel)
{
    return &polyverbRMS[(int)channel];
}

template<int voicesCount>
AudioAnalyzeRMS* MixerAndFxs<voicesCount>::getDryMixRMS(MixerAndFxChannelType channel)
{
    return &dryMixRMS[(int)channel];
}

#ifdef FEATURE_SYNTH
template<int voicesCount>
AudioAnalyzeRMS* MixerAndFxs<voicesCount>::getSynthRMS(int synthIdx, MixerAndFxChannelType channel)
{
    return &synthRMS[synthIdx][(int)channel];
}
#endif

template class MixerAndFxs<8>;
