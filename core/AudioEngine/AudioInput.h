#ifndef AUDIOENGINE_AUDIOINPUT_H_
#define AUDIOENGINE_AUDIOINPUT_H_

#include "Audio.h"
#include "effect_insert.h"

class AudioInput
{
  public:
    enum InputChannels
    {
        kLeft,
        kRight,
        kChannelsCount
    };

    AudioInput();
    AudioEffectDynamics* getGate(InputChannels channel);
    AudioStereoToMono* getStereoToMono();
    // CE-CC: the line in's inserts (insertfx::kLineIn): after stereoToMono, before the gate. What
    // monitors the line in (the mix, its sends, the punch-in bus) takes it from here; the recording
    // queues take it before, dry.
    AudioEffectInsert* getLineInsert();
    AudioRecordQueue* getRecordingQueueI2s(int channel);
    AudioAnalyzeRMS* getRecordingRmsI2s(int channel);
    AudioRecordQueue* getRecordingQueueUsb(int channel);
    AudioAnalyzeRMS* getRecordingRmsUsb(int channel);
    AudioInputStream* getI2sStream();
    AudioInputStream* getUsbStream();
    AudioAnalyzeRMS* getStreamRmsI2s(InputChannels channel);
    AudioAmplifier* getUsbRecordingAmplifier(InputChannels channel);

  private:
    AudioInputStream i2sStream;
    AudioInputStream usbStream{ true };
    AudioAmplifier usbRecordingAmplifier[InputChannels::kChannelsCount];
    AudioRecordQueue recordingQueueI2s[InputChannels::kChannelsCount];
    AudioAnalyzeRMS recordingRmsI2s[InputChannels::kChannelsCount];
    AudioRecordQueue recordingQueueUsb[InputChannels::kChannelsCount];
    AudioAnalyzeRMS recordingRmsUsb[InputChannels::kChannelsCount];

    // live stream has the setting to pick one of the stereo channels, so it's better to use
    // AudioStereoToMono instead of mixer
    AudioStereoToMono stereoToMono;
    AudioEffectInsert lineInsert; // declared here so it updates after stereoToMono, before the gate
    AudioEffectDynamics gate[InputChannels::kChannelsCount];
    AudioAnalyzeRMS streamRms[InputChannels::kChannelsCount];

    std::vector<AudioConnection*> connections;
};

#endif /* AUDIOENGINE_AUDIOINPUT_H_ */
