#ifndef LIBS_AUDIO_FX_TAPESTOP_H_
#define LIBS_AUDIO_FX_TAPESTOP_H_

// CE-CC: Tape stop, a punch-in effect (fx/punch). Pressed, it starts recording its input and plays
// the recording back slower and slower until it stands still: the tape stops. Released, it either
// snaps back (the punch slot crossfades to the dry sound) or, with Spin-up set, starts the tape
// again from what is coming in now, from standing still up to speed, and then hands back to the
// dry sound.
//
// Playback is never faster than recording, so a ring of kCapacity samples only has to hold how far
// the playback lags behind. A very long, steep stop can lag further than that: recording then waits
// for playback, and the sound jumps there. No dependencies, so it can be tested on a computer.

#include <cstdint>

namespace tapestop
{

constexpr int kSampleRate = 44100;
constexpr int kCapacity = kSampleRate; // 1 s per channel, int16

struct Params
{
    float stopSeconds;  // how long the tape takes to stop
    float curve;        // speed = (1 - t / stop) ^ curve: 1 linear, above 1 slows quickly at first
    float spinSeconds;  // 0: snap back when released; otherwise the time to get up to speed
};

class Engine
{
  public:
    // ringL and ringR hold kCapacity samples each. Their contents don't matter.
    void init(int16_t* ringL, int16_t* ringR);

    // Back to idle.
    void reset();

    // One block, in place (full scale 1). Returns false when it left the audio as it was (idle).
    bool process(float* l, float* r, int n, bool pressed, const Params& p);

    // True while the effect still has something to play: pressed, or spinning up after the
    // release. The caller keeps the slot open until then and crossfades to dry afterwards.
    bool busy() const { return gate || (phase == kSpinning && elapsed < spinSamples); }

  private:
    enum Phase : uint8_t
    {
        kIdle,
        kStopping,
        kSpinning,
    };

    void start();

    int16_t* ring[2] = { nullptr, nullptr };
    int writeIdx = 0, readIdx = 0;
    int lag = 0;         // samples recorded and not yet passed by the playback
    float frac = 0.0f;   // the playback position between readIdx and the next sample
    float speed = 1.0f;  // at the end of the last block
    float elapsed = 0.0f, spinSamples = 0.0f;
    Phase phase = kIdle;
    bool gate = false;
};

} // namespace tapestop

#endif // LIBS_AUDIO_FX_TAPESTOP_H_
