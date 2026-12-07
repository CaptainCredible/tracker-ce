#include "asplodeControl.h"

#include "mtAudioEngine.h"
#include "mtSequencer.h"
#include "mtStructs.h"

namespace asplode
{
namespace
{
volatile int16_t heldWet = 0;   // Asplowd
volatile int16_t heldMacro = 0; // Asplode
volatile uint32_t armedTracks = 0;

uint32_t lastRoute = 0; // the bus inputs last switched on

constexpr int kFirstSynthInstrument = kSampleInstrumentsCount + kMidiInstrumentsCount;

// Config values are 0..100; these map them onto the patch's knob ranges.
float level(int v) { return 0.01f + 9.99f * v / 100.0f; }   // K1 0.01..10
float spread(int v) { return 1.5f * v / 100.0f; }          // K2 0..1.5
float time(int v) { return 15.0f - 9.0f * v / 100.0f; }    // K3 15 (slow) .. 6 (fast)
float start(int v) { return 9.4f + 0.6f * v / 100.0f; }    // K4 9.4..10
float crossfade(int v) { return 10.0f * v; }               // K5 0..1000 samples
float pitch(int v) { return -5.0f + 10.0f * v / 100.0f; }  // K6 -5..5, 100 = as recorded

int clamp100(int v) { return v < 0 ? 0 : v > 100 ? 100 : v; }
} // namespace

void setHeldWet(int16_t value) { heldWet = value; }
void setHeldMacro(int16_t value) { heldMacro = value; }
void setArmedTracks(uint32_t mask) { armedTracks = mask; }

AUDIO_CORE_RAM void prepareBlock()
{
    MixerAndFxs<audioEngine::kVoices>* mixer = engine.getMixerAndFx();
    const uint32_t armed = armedTracks;

    // Which bus inputs carry sound: armed sample tracks, and the synth part each armed track
    // last played (bit kVoices + part).
    uint32_t route = 0;
    for (int track = 0; track < kAllTracks; track++)
    {
        if ((armed & (1u << track)) == 0)
            continue;
        if (track < audioEngine::kVoices)
            route |= 1u << track;
        const int instrument = sequencer.ptrPlayer->track[track].stepSent.instrument;
        const int part = instrument - kFirstSynthInstrument;
        if (part >= 0 && part < kSynthParts)
            route |= 1u << (audioEngine::kVoices + part);
    }
    if (route != lastRoute)
    {
        for (int input = 0; input < audioEngine::kVoices + kSynthParts; input++)
        {
            const float gain = (route & (1u << input)) ? 1.0f : 0.0f;
            mixer->getAsplodeBus(MixerAndFxChannelType::kLeft)->gain(input, gain);
            mixer->getAsplodeBus(MixerAndFxChannelType::kRight)->gain(input, gain);
        }
        lastRoute = route;
    }

    // The knobs from the Config, with the macro one taken from Asplode while it is held.
    const auto& c = mtConfig.common;
    int values[kMacroCount] = { c.asplodeLevel, c.asplodeSpread, c.asplodeTime,
                                c.asplodeStart, c.asplodeCrossfade, c.asplodePitch };
    const int macroHeld = heldMacro;
    const int wetHeld = heldWet;
    if (macroHeld > 0 && c.asplodeMacro < kMacroCount)
        values[c.asplodeMacro] = macroHeld;
    for (int& v : values)
        v = clamp100(v);

    Params params;
    params.level = level(values[kMacroLevel]);
    params.spread = spread(values[kMacroSpread]);
    params.time = time(values[kMacroTime]);
    params.start = start(values[kMacroStart]);
    params.xfade = crossfade(values[kMacroCrossfade]);
    params.pitch = pitch(values[kMacroPitch]);

    const bool pressed = wetHeld > 0 || macroHeld > 0;
    const float wet = clamp100(wetHeld > 0 ? wetHeld : c.asplodeWet) / 100.0f;
    mixer->getAsplode()->setControl(route != 0, pressed, wet, params);
}

} // namespace asplode
