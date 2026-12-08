#ifndef LIBS_AUDIO_FX_ASPLODE2ENGINE_H_
#define LIBS_AUDIO_FX_ASPLODE2ENGINE_H_

// CE-CC: Asplode2, a punch-in effect (fx/punch) on trial next to Asplode (asplodeEngine).
//
// Asplode loops the tail of what it heard before the press, and its loop opens backwards. Asplode2
// starts recording at the press and loops from that exact moment: the loop starts at Length, and as
// the envelope rises only its end moves outwards (later in time). Each pass keeps the length the loop
// had when it began, so the end moves once per repeat: the loop must repeat to be heard at all, and
// one that grew as fast as time passes never would. Drift moves the start forward too,
// at up to real time; each pass starts from where the start has drifted to. The right channel's loop
// is longer by Spread. Pitch plays it slower, or reversed, as in Asplode.
//
// The first pass is the input itself, so the press makes no click. A loop end that has not been
// recorded yet is simply reached later. It shares Asplode's ring, so only one of the two can be in
// the punch chains. Held for longer than the ring holds, it stops recording and keeps looping what
// it has. No dependencies, so it can be tested on a computer.

#include <cstdint>

namespace asplode2
{

constexpr int kSampleRate = 44100;
constexpr int kCapacity = 2 * kSampleRate; // Asplode's ring

// Asplode's knobs and units (10 V = the ring's 2 s), with Length for Start, and Drift.
struct Params
{
    float level;  // 0.01..10 V: how far the envelope opens the loop
    float spread; // 0..1.5 V: right channel's extra loop length
    float time;   // 15..6: envelope attack, 1 V/oct, 10 V = 1 s
    float length; // 0..0.6 V: the loop's length before the envelope opens it (0.6 V = 120 ms)
    float xfade;  // 0..1000: loop-seam crossfade in samples
    float pitch;  // -5..5: playback speed, 1 V/oct, 5 = as recorded, below 0 reverse
    float drift;  // 0..1: the start's speed forward, as a fraction of real time
};

class Engine
{
  public:
    static constexpr int kMinLoop = 32;
    static constexpr int kMaxLoop = kCapacity - 4096;

    // ringL and ringR hold kCapacity samples each. Their contents don't matter.
    void init(int16_t* ringL, int16_t* ringR);

    // Back to idle.
    void reset();

    // One block, in place (full scale 1): the loop, from the press on, also after the release
    // (the caller crossfades to dry, then calls reset). Returns false when it left the audio as it
    // was (idle).
    bool process(float* l, float* r, int n, bool pressed, const Params& p);

  private:
    struct Channel
    {
        float pos, start;
        float len; // this pass's length, set as it starts
    };

    float interp(int c, float p) const;
    float render(int c, float len, bool reverse, float speed, float xfade);
    void rebase();

    int16_t* ring[2] = { nullptr, nullptr };
    int origin = 0;   // ring index of position 0
    int recorded = 0; // samples recorded from position 0 on
    float env = 0.0f;
    float next = 0.0f; // where the next pass starts (drifts forward)
    Channel ch[2] = {};
    bool gate = false, playing = false;
};

} // namespace asplode2

#endif // LIBS_AUDIO_FX_ASPLODE2ENGINE_H_
