#ifndef LIBS_AUDIO_EFFECT_INSERT_H_
#define LIBS_AUDIO_EFFECT_INSERT_H_

// Stereo insert point: runs one channel's insert slots (openspec realtime-effects).

#include "AudioStream.h"
#include "fx/insertChannels.h"

#if FEATURE_REALTIME_FX

class AudioEffectInsert : public AudioStream
{
  public:
    AudioEffectInsert()
      : AudioStream(2, inputQueueArray)
    {
    }

    void attach(insertfx::ChannelId id)
    {
        channelId = id;
        setCpuTag(static_cast<uint8_t>(id)); // CE-CC 1.1.101: the Inserts page's CPU view
    }

    // A mono voice feeds its sound on input 0 only (the right input is dropped). It stays mono
    // unless a slot widens it (chorus, reverb): then both outputs carry the widened sound.
    void setMonoInput(bool mono)
    {
        monoInput = mono;
    }

    // True when a mono input currently comes out as stereo.
    bool widensMono() const
    {
        return monoInput && insertfx::widensStereo(insertfx::channel(channelId));
    }

    virtual void update(void);

  private:
    audio_block_t* inputQueueArray[2];
    insertfx::ChannelId channelId = insertfx::kMaster;
    bool monoInput = false;
};

#endif // FEATURE_REALTIME_FX
#endif // LIBS_AUDIO_EFFECT_INSERT_H_
