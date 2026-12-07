#include "tapeStop.h"

#include <cmath>

// On the device the per-sample code runs from the fast instruction RAM (see asplodeEngine.cpp).
#if __has_include("config.h")
#include "config.h"
#endif
#ifdef AUDIO_CORE_RAM
#define TAPESTOP_HOT AUDIO_CORE_RAM
#else
#define TAPESTOP_HOT
#endif

namespace tapestop
{
namespace
{
inline int16_t toInt16(float v)
{
    v *= 32768.0f;
    return static_cast<int16_t>(v > 32767.0f ? 32767.0f : v < -32768.0f ? -32768.0f : v);
}

// Below this speed the level falls with the speed, so a stopped tape is silent, not a held sample.
constexpr float kQuietBelow = 0.12f;
} // namespace

void Engine::init(int16_t* ringL, int16_t* ringR)
{
    ring[0] = ringL;
    ring[1] = ringR;
    reset();
}

void Engine::reset()
{
    writeIdx = readIdx = 0;
    lag = 0;
    frac = 0.0f;
    speed = 1.0f;
    elapsed = 0.0f;
    spinSamples = 0.0f;
    phase = kIdle;
    gate = false;
}

// Playback starts on what comes in from now on.
void Engine::start()
{
    readIdx = writeIdx;
    lag = 0;
    frac = 0.0f;
    elapsed = 0.0f;
}

TAPESTOP_HOT bool Engine::process(float* l, float* r, int n, bool pressed, const Params& p)
{
    if (pressed != gate)
    {
        gate = pressed;
        if (pressed)
        {
            phase = kStopping;
            speed = 1.0f;
            start();
        }
        else if (p.spinSeconds > 0.0f && phase == kStopping)
        {
            phase = kSpinning;
            speed = 0.0f;
            spinSamples = p.spinSeconds * kSampleRate;
            start();
        }
        // Released with no spin-up: it carries on stopping while the slot crossfades to dry.
    }
    if (phase == kIdle || ring[0] == nullptr)
        return false;

    // The speed at the end of this block; within the block it moves in a straight line.
    elapsed += static_cast<float>(n);
    float target;
    if (phase == kStopping)
    {
        const float stop = p.stopSeconds * kSampleRate;
        const float x = stop > 1.0f ? elapsed / stop : 1.0f;
        target = x >= 1.0f ? 0.0f : std::pow(1.0f - x, p.curve > 0.05f ? p.curve : 0.05f);
    }
    else
    {
        target = spinSamples > 1.0f && elapsed < spinSamples ? elapsed / spinSamples : 1.0f;
    }
    const float step = (target - speed) / static_cast<float>(n);

    for (int i = 0; i < n; i++)
    {
        // record, unless the ring is full of what playback has not reached yet
        if (lag < kCapacity - 2)
        {
            ring[0][writeIdx] = toInt16(l[i]);
            ring[1][writeIdx] = toInt16(r[i]);
            if (++writeIdx == kCapacity)
                writeIdx = 0;
            lag++;
        }

        // play
        int next = readIdx + 1;
        if (next == kCapacity)
            next = 0;
        float yl = ring[0][readIdx], yr = ring[1][readIdx];
        if (lag >= 2)
        {
            yl += frac * (ring[0][next] - yl);
            yr += frac * (ring[1][next] - yr);
        }
        speed += step;
        const float s = speed < 0.0f ? 0.0f : speed;
        const float level = s < kQuietBelow ? s / kQuietBelow : 1.0f;
        constexpr float kToFloat = 1.0f / 32768.0f;
        l[i] = yl * level * kToFloat;
        r[i] = yr * level * kToFloat;

        frac += s;
        while (frac >= 1.0f)
        {
            if (lag <= 1)
            {
                frac = 0.0f; // caught up with the input (only at full speed)
                break;
            }
            frac -= 1.0f;
            readIdx = next;
            if (++next == kCapacity)
                next = 0;
            lag--;
        }
    }
    speed = target;
    return true;
}

} // namespace tapestop
