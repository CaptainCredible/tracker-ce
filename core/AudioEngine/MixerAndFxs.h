#ifndef AUDIOENGINE_MIXERANDFXS_H_
#define AUDIOENGINE_MIXERANDFXS_H_
#include "Audio.h"
#include "effect_insert.h"
#include "effect_punch.h"

enum struct MixerAndFxChannelType
{
    kLeft,
    kRight,
    kChannelCount
};

template<int voicesCount>
class MixerAndFxs
{
  public:
    enum FxType
    {
        kDelay,
        kReverb,
        kFxCount
    };

    enum TrackAndFxsChannels
    {
        kDryMixChannel,
        kDelayChannel,
        kReverbChannel,
        kInputChannel
    };

    static constexpr int kExternalInputsCount = 1;
    static constexpr int kFirstSynthSendInput = 2 * kExternalInputsCount + 2 * voicesCount;
    static constexpr int kSendsInputsCount = kFirstSynthSendInput + kSynthParts;
    static constexpr int kTrackMixerOutputsCount = 1;
    static constexpr int kTrackAndSendsMixerInputs =
      kTrackMixerOutputsCount + kExternalInputsCount + FxType::kFxCount;
    static constexpr int kTracksAndSynthVoices = voicesCount + kSynthParts;
    // CE-CC: the tracks mixer has one more input after the tracks and synths: the punch-in effects'
    // change to the armed tracks, which arrives halved and is added at gain 2 (effect_punch.h).
    static constexpr int kPunchInput = kTracksAndSynthVoices;
    // CE-CC 1.1.58: then the group buses GRP1 and GRP2 after their inserts
    static constexpr int kGroups = 2;
    static constexpr int kGroupInput = kPunchInput + 1;
    static constexpr int kTracksMixerInputs = kGroupInput + kGroups;
    // The punch-in bus: the tracks and synths, then the line in (after its inserts, CE-CC 1.1.41b).
    static constexpr int kPunchLineInput = kTracksAndSynthVoices;
    static constexpr int kPunchBusInputs = kTracksAndSynthVoices + 1;

    MixerAndFxs();
    AudioMixer<kSendsInputsCount>* getPreFxMixer(FxType type);
    AudioMixer<kTracksMixerInputs>* getTracksMixer(MixerAndFxChannelType channel);
    // The armed tracks' bus into the punch-in effects: same inputs as the tracks mixer, gain 1 while
    // routed, and the line in at its mix volume.
    AudioMixer<kPunchBusInputs>* getPunchBus(MixerAndFxChannelType channel);
    AudioEffectPunch* getPunch();
    // CE-CC 1.1.58: a group's bus (the tracks and synths, as the tracks mixer has them: gain 1 for those
    // routed to it, 0 for the rest) and its insert point (insertfx::kGroup0 + group)
    AudioMixer<kTracksAndSynthVoices>* getGroupBus(int group, MixerAndFxChannelType channel);
    AudioEffectInsert* getGroupInsert(int group);
    AudioMixer<kTrackAndSendsMixerInputs>* getTracksAndSendsMixer(MixerAndFxChannelType channel);
    AudioEffectShortDelay* getDelay();
    AudioEffectPolyverb* getPolyverb();
    AudioAnalyzeRMS* getDelayRMS(MixerAndFxChannelType channel);
    AudioAnalyzeRMS* getPolyverbRMS(MixerAndFxChannelType channel);
    AudioAnalyzeRMS* getDryMixRMS(MixerAndFxChannelType channel);
#ifdef FEATURE_SYNTH
    AudioAnalyzeRMS* getSynthRMS(int synthIdx, MixerAndFxChannelType channel);
#endif

  private:
    AudioMixer<kSendsInputsCount> preFxMixer[FxType::kFxCount];
    // Declared before the tracks mixer so they update first in each block: the mixer then adds
    // the punch-in change to the very block it was made from.
    AudioMixer<kPunchBusInputs> punchBus[(int)MixerAndFxChannelType::kChannelCount];
    AudioEffectPunch punch;
    // likewise before the tracks mixer, so it gets the groups' sound of this very block
    AudioMixer<kTracksAndSynthVoices> groupBus[kGroups][(int)MixerAndFxChannelType::kChannelCount];
    AudioEffectInsert groupInsert[kGroups];
    AudioMixer<kTracksMixerInputs>
      tracksAndSynthMixer[(int)MixerAndFxChannelType::kChannelCount];
    AudioMixer<kTrackAndSendsMixerInputs>
      tracksAndSendsMixer[(int)MixerAndFxChannelType::kChannelCount];

    AudioAnalyzeRMS delayRMS[(int)MixerAndFxChannelType::kChannelCount];
    AudioAnalyzeRMS polyverbRMS[(int)MixerAndFxChannelType::kChannelCount];
    AudioAnalyzeRMS dryMixRMS[(int)MixerAndFxChannelType::kChannelCount];
#ifdef FEATURE_SYNTH
    AudioAnalyzeRMS synthRMS[kSynthParts][(int)MixerAndFxChannelType::kChannelCount];
#endif

    AudioEffectShortDelay shortDelay;
    AudioEffectPolyverb polyverb;

    std::vector<AudioConnection*> connections;
};

#endif /* AUDIOENGINE_MIXERANDFXS_H_ */
