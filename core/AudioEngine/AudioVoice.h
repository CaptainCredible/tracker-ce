#ifndef AUDIOENGINE_AUDIOVOICE_H_
#define AUDIOENGINE_AUDIOVOICE_H_
#include "Audio.h"
#include "effect_insert.h"

class AudioStereoMirror : public AudioStream
{
  public:
    AudioStereoMirror()
      : AudioStream(2, inputQueueArray)
    {
    }

    void setStereo(bool stereo) { this->stereo = stereo; }
    bool isStereo() const { return stereo; }
    // A mono voice still passes stereo through while this insert widens it.
    void followInsert(const AudioEffectInsert* insert) { this->insert = insert; }
    virtual void update() override;

  private:
    audio_block_t* inputQueueArray[2];
    bool stereo = false;
    const AudioEffectInsert* insert = nullptr;
};

class AudioVoice
{
  public:
    enum EnvelopeGeneratorType
    {
        kFilter,
        kWavetablePosition,
        kGranularLength = kWavetablePosition,
        kGranularPosition,
        kPanning,
        kFinetune,
        kEnvelopeGeneratorCount
    };

    enum VoiceChannels
    {
        kLeft,
        kRight,
        kChannelsCount
    };

    AudioVoice();
    void setStereo(bool stereo)
    {
        stereoMirror.setStereo(stereo);
        insert.setMonoInput(!stereo);
    }
    bool isStereo() const { return stereoMirror.isStereo(); }
    AudioStereoMirror* getStereoMirror() { return &stereoMirror; }
    AudioPlayMemory* getMemoryPlayer(VoiceChannels channel);
    AudioBitDepth* getBitDepth(VoiceChannels channel);
    AudioFilterStateVariable* getFilter(VoiceChannels channel);
    AudioAmplifier* getAmplifier(VoiceChannels channel);
    AudioAmplifier* getPanningAmplifier(VoiceChannels channel);
    AudioAnalyzeRMS* getRMS(VoiceChannels channel);
    envelopeGenerator* getEnvelopeGenerator(EnvelopeGeneratorType type);
    // The track's insert effects, between the filter and the amplifier. Sends tap its outputs.
    AudioEffectInsert* getInsert() { return &insert; }
    // CE-CC 1.1.101: the Inserts page's CPU view counts this voice's work as the track's
    void setCpuTag(uint8_t tag);

  private:
    AudioPlayMemory memoryPlayer[VoiceChannels::kChannelsCount];
    AudioBitDepth bitDepth[VoiceChannels::kChannelsCount];
    AudioFilterStateVariable filter[VoiceChannels::kChannelsCount];
    AudioEffectInsert insert; // declared here so it updates between the filter and the amplifier
    AudioAmplifier amplifier[VoiceChannels::kChannelsCount];
    AudioStereoMirror stereoMirror;
    AudioAmplifier panningAmplifier[VoiceChannels::kChannelsCount];
    AudioAnalyzeRMS rms[VoiceChannels::kChannelsCount];

    envelopeGenerator envelope[kEnvelopeGeneratorCount];
    std::vector<AudioConnection*> connections;
};

#endif /* AUDIOENGINE_AUDIOVOICE_H_ */
