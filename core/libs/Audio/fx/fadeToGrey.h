#ifndef LIBS_AUDIO_FX_FADETOGREY_H_
#define LIBS_AUDIO_FX_FADETOGREY_H_

// CE-CC: Fade to Grey, a punch-in effect (fx/punch) after the well-known one-knob transition rack:
// Amount narrows the sound into the midrange (a high pass rises, a low pass falls) while a
// ping-pong delay with rising feedback washes it out and the direct sound fades back.
// - Amount 0..1: the knob (the punch-in macro's natural target).
// - Delay: in samples (the caller works it out from a note length and the tempo).
// - Feedback: the feedback at full Amount, 0..1 (kept below runaway).
// - Narrow: how far the filters close at full Amount, 0..1 (to about 1 kHz .. 1.2 kHz).
// - Fade: how much the direct sound drops at full Amount, 0..1.
// The delay lives in a 1 s int16 ring the caller provides. No dependencies (testable on a computer).

#include <cstdint>

namespace fadetogrey
{

constexpr int kSampleRate = 44100;
constexpr int kCapacity = kSampleRate; // 1 s per channel, int16

struct Params
{
    float amount;
    float delaySamples;
    float feedback;
    float narrow;
    float fade;
};

class Engine
{
  public:
    void init(int16_t* ringL, int16_t* ringR);

    // Forgets the delay's contents and clears the filters (the ring itself is not touched).
    void reset();

    // One block, in place (full scale 1).
    void process(float* l, float* r, int n, const Params& p);

  private:
    struct Biquad
    {
        float b0, b1, b2, a1, a2;
        float z1[2], z2[2];
        float run(int ch, float x)
        {
            const float y = b0 * x + z1[ch];
            z1[ch] = b1 * x - a1 * y + z2[ch];
            z2[ch] = b2 * x - a2 * y;
            return y;
        }
    };

    static void design(Biquad& q, float hz, bool highPass);

    int16_t* ring[2] = { nullptr, nullptr };
    int writeIdx = 0;
    float delay = 0.0f;   // the read distance, gliding to the target
    float amount = 0.0f;  // smoothed within a block
    float dark[2] = { 0.0f, 0.0f }; // the feedback path's low pass
    Biquad hp, lp;
    int written = 0; // samples written since the reset (older ring contents are not echoes)
};

} // namespace fadetogrey

#endif // LIBS_AUDIO_FX_FADETOGREY_H_
