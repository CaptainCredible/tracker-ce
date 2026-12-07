#ifndef LIBS_AUDIO_FX_ASPLODEENGINE_H_
#define LIBS_AUDIO_FX_ASPLODEENGINE_H_

// CE-CC: ASPLODE, Captain Credible's own SynthEdit effect (CCAM, 2006), rebuilt from its decoded
// patch (for reference/asplode: ASPLODE_SPEC.md and the JUCE prototype's AsplodeCore.h).
//
// While idle it records its input into a 2 s ring. Pressed, it freezes the ring and loops its tail:
// the loop starts tight and opens up as an envelope rises; the right channel's loop is longer by
// Spread. Released, it drops back to dry and starts recording again.
//
// This engine has no dependencies so it can be tested on a computer (asplodeEngine.cpp holds the
// per-sample code, placed in the fast instruction RAM on the device). Differences from the prototype:
// - the ring holds int16 (the bus is int16 anyway), in memory the caller provides;
// - one write position for both channels (they always record together);
// - the gate and the knobs change once per audio block, not per sample;
// - the output is half the change to the dry signal, mix * (loop - input) / 2, to be added at
//   gain 2 to a mix that already carries the dry input. Halved because loop and input are
//   unrelated, so their difference often needs 17 bits.

#include <cstdint>

namespace asplode
{

constexpr int kSampleRate = 44100;
constexpr int kCapacity = 2 * kSampleRate; // Max Sample ms = 2000 [patch]

// The knobs, in the original units, so the patch's defaults carry over.
struct Params
{
    float level;  // K1 0.01..10: envelope peak
    float spread; // K2 0..1.5: right channel's extra loop length
    float time;   // K3 15..6: envelope attack, 1 V/oct, 10 V = 1 s
    float start;  // K4 9.4..10: where the loop starts before the envelope opens it
    float xfade;  // K5 0..1000: loop-seam crossfade in samples
    float pitch;  // K6 -5..5: playback speed, 1 V/oct, 5 = as recorded, below 0 reverse
};

inline Params defaultParams()
{
    return Params{ 10.0f, 0.2625f, 11.355f, 10.0f, 530.0f, 5.0f };
}

class Engine
{
  public:
    static constexpr int kMinLoop = 32;
    static constexpr int kMaxSnap = 512;

    // ringL and ringR hold kCapacity samples each. Their contents don't matter.
    void init(int16_t* ringL, int16_t* ringR)
    {
        ch[0].ring = ringL;
        ch[1].ring = ringR;
        reset();
    }

    // Back to idle with an empty recording.
    void reset()
    {
        write = 0;
        count = 0;
        len = 0;
        base = 0;
        gate = false;
        playing = false;
        env = 0.0f;
        mix = 0.0f;
        for (auto& c : ch)
        {
            c.pos = 0.0f;
            c.start = 0.0f;
            c.needStart = false;
        }
    }

    bool isPlaying() const { return playing; }
    bool isSilent() const { return !gate && mix == 0.0f; }

    // One block. inL/inR may be null (silence). wet is 0..1, the mix while pressed.
    // Writes mix * (loop - input) / 2 to outL/outR (add it at gain 2); returns false when that is
    // all zero. Matches the prototype to rounding (tested on a computer against AsplodeCore.h).
    bool process(const int16_t* inL, const int16_t* inR, int16_t* outL, int16_t* outR, int n, bool pressed, float wet, const Params& p);

  private:
    struct Channel
    {
        int16_t* ring = nullptr;
        float pos = 0.0f, start = 0.0f;
        bool needStart = false;
    };

    // 2 ms one-pole on the dry/wet switch (the prototype's click guard)
    static constexpr float kMixCoef = 0.011274f; // 1 - exp(-1 / (0.002 * 44100))

    static float clamp10(float v) { return v < 0.0f ? 0.0f : v > 10.0f ? 10.0f : v; }

    static int16_t toInt16(float v)
    {
        return static_cast<int16_t>(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);
    }

    void recordOne(int16_t l, int16_t r);

    void record(const int16_t* inL, const int16_t* inR, int n);

    void onPress();

    void onRelease();

    float at(const Channel& c, int i) const;

    float interp(const Channel& c, float p) const;

    // Find Zero X: the nearest positive-going zero crossing within kMaxSnap samples. With no
    // crossing (a silent bus) that is 2 * kMaxSnap reads per loop seam: measured at about 0.1%
    // of a computer's time, so affordable on the Mini too.
    float snap(const Channel& c, float p) const;

    float pickStart(const Channel& c, float startV) const;

    float render(Channel& c, float startV, bool reverse, float speed, float xfade);

    Channel ch[2];
    int write = 0, count = 0, len = 0, base = 0;
    float end = 0.0f, env = 0.0f, mix = 0.0f;
    bool gate = false, playing = false;
};

} // namespace asplode

#endif // LIBS_AUDIO_FX_ASPLODEENGINE_H_
