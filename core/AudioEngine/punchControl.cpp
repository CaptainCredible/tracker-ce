#include "punchControl.h"

#include "fx/punch.h"
#include "mtAudioEngine.h"
#include "mtConfig.h"
#include "mtSequencer.h"
#include "mtStructs.h"

namespace punch
{
namespace
{
volatile int16_t triggers[kSlots][kSourceCount];
volatile uint32_t armedTracks = 0;

uint32_t lastRoute = 0; // the bus inputs last switched on

constexpr int kFirstSynthInstrument = kSampleInstrumentsCount + kMidiInstrumentsCount;
constexpr int kBusInputs = audioEngine::kVoices + kSynthParts;
constexpr uint32_t kEveryInput = (1u << kBusInputs) - 1u;
static_assert(kBusInputs <= 32, "one bit per bus input");

int clamp100(int v)
{
    return v < 0 ? 0 : v > 100 ? 100 : v;
}

// Bus inputs for the given tracks: their sample voices, and the synth part each last played.
uint32_t routeOf(uint32_t tracks)
{
    uint32_t route = 0;
    for (int track = 0; track < kAllTracks; track++)
    {
        if ((tracks & (1u << track)) == 0)
            continue;
        if (track < audioEngine::kVoices)
            route |= 1u << track;
        const int instrument = sequencer.ptrPlayer->track[track].stepSent.instrument;
        const int part = instrument - kFirstSynthInstrument;
        if (part >= 0 && part < kSynthParts)
            route |= 1u << (audioEngine::kVoices + part);
    }
    return route;
}
} // namespace

void trigger(int slot, Source source, int16_t value)
{
    if (slot >= 0 && slot < kSlots && source < kSourceCount)
        triggers[slot][source] = static_cast<int16_t>(clamp100(value));
}

void releaseAll(Source source)
{
    for (int slot = 0; slot < kSlots; slot++)
        trigger(slot, source, 0);
}

void setArmedTracks(uint32_t mask)
{
    armedTracks = mask;
}

AUDIO_CORE_RAM void prepareBlock()
{
    setTempo(sequencer.getCurrentTempo());
    bool shiftHeld = false;
    for (int slot = 0; slot < kSlots; slot++)
    {
        const int perform = triggers[slot][kSourcePerform];
        const int shift = triggers[slot][kSourceShift];
        const int preview = triggers[slot][kSourcePreview];
        const bool on = perform > 0 || shift > 0 || preview > 0;
        int macro = perform > shift ? perform : shift;
        shiftHeld = shiftHeld || shift > 0;
        setGate(slot, on, macro > 0 ? macro : -1);
    }

    uint32_t route = 0;
    if (needsInput())
    {
        const uint32_t armed = armedTracks;
        const bool all = armed == 0 || (shiftHeld && mtConfig.common.punchShiftAll);
        route = all ? kEveryInput : routeOf(armed);
    }
    if (route != lastRoute)
    {
        MixerAndFxs<audioEngine::kVoices>* mixer = engine.getMixerAndFx();
        for (int input = 0; input < kBusInputs; input++)
        {
            const float gain = (route & (1u << input)) ? 1.0f : 0.0f;
            mixer->getPunchBus(MixerAndFxChannelType::kLeft)->gain(input, gain);
            mixer->getPunchBus(MixerAndFxChannelType::kRight)->gain(input, gain);
        }
        lastRoute = route;
    }
}

} // namespace punch
