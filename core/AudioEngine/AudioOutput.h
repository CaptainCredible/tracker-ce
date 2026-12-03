#ifndef AUDIOENGINE_AUDIOOUTPUT_H_
#define AUDIOENGINE_AUDIOOUTPUT_H_

#include "Audio.h"
#include "effect_cassette.h"
#include "effect_insert.h"

class AudioOutput
{
  public:
    enum OutputChannels
    {
        kLeft,
        kRight,
        kChannelsCount
    };

    enum FinalMixInputs
    {
        kStream = 0,
        kSdCardPreview = 1,
        kTestWaveform = 4,
        kMetronomeTick = 5,
        kNesEmulatorSound = 6,
        kFinalMixerSize
    };

    AudioOutput();
    UsbOutputStream* getUsbStream();
    AudioMux* getLimiterSidechainMux(OutputChannels channel);
    AudioEffectLimiter* getLimiter(OutputChannels channel);
    // Stereo tape insert ahead of the limiter: input/output 0 is left, 1 is right.
    AudioEffectCassette* getCassette();
    // Master insert effects, ahead of the cassette: input/output 0 is left, 1 is right.
    AudioEffectInsert* getMasterInsert();
    AudioMixer<FinalMixInputs::kFinalMixerSize>* getFinalMixer(OutputChannels channel);
    AudioOutputStream* getStream();

  private:
    AudioMux limiterSidechainMux[OutputChannels::kChannelsCount];
    AudioEffectInsert masterInsert; // declared first: mix -> inserts -> cassette -> limiter
    // Declared before the limiter so it updates first in each audio cycle (no added latency).
    AudioEffectCassette cassette;
    AudioEffectLimiter limiter[OutputChannels::kChannelsCount];
    AudioMixer<FinalMixInputs::kFinalMixerSize> finalMixer[OutputChannels::kChannelsCount];
    AudioOutputStream outputStream;
    UsbOutputStream usbOutput;
    std::vector<AudioConnection*> connections;
};

#endif /* AUDIOENGINE_AUDIOOUTPUT_H_ */
