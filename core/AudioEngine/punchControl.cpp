#include "punchControl.h"

#include "fx/punch.h"
#include "MixerAndFxs.h"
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

static_assert(kPatternSlots == kSlots, "one punch fx per slot");
static_assert(kAllTracks <= 32, "one bit per track");
volatile uint8_t patternSlots[kAllTracks];         // per track, the slots its punch fx hold
volatile uint8_t patternValues[kAllTracks][kSlots]; // and their values (0..100)

uint32_t lastRoute = 0; // the bus inputs last switched on
float lastLineGain = 0.0f;

constexpr int kFirstSynthInstrument = kSampleInstrumentsCount + kMidiInstrumentsCount;
constexpr int kBusInputs = audioEngine::kVoices + kSynthParts; // the tracks' and synths'
constexpr int kLineInput = MixerAndFxs<audioEngine::kVoices>::kPunchLineInput;
static_assert(kLineInput == kBusInputs, "the line in comes after the tracks and synths");
constexpr uint32_t kLineRoute = 1u << kLineInput;
constexpr uint32_t kEveryInput = (1u << kBusInputs) - 1u;
static_assert(kBusInputs < 32 && kAllTracks < 31, "one bit per bus input and per track, and kArmLineIn");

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

void patternOn(int track, int slot, int value)
{
    if (track < 0 || track >= kAllTracks || slot < 0 || slot >= kSlots)
        return;
    patternValues[track][slot] = static_cast<uint8_t>(clamp100(value));
    patternSlots[track] = static_cast<uint8_t>(patternSlots[track] | (1u << slot));
}

void patternOff(int track, uint8_t slots)
{
    if (track >= 0 && track < kAllTracks)
        patternSlots[track] = static_cast<uint8_t>(patternSlots[track] & ~slots);
}

void patternReleaseAll()
{
    for (int track = 0; track < kAllTracks; track++)
        patternSlots[track] = 0;
}

int handSlot()
{
    for (int slot = 0; slot < kSlots; slot++)
    {
        for (int source = 0; source < kSourceCount; source++)
        {
            if (triggers[slot][source] > 0)
                return slot;
        }
    }
    return -1;
}

void panic()
{
    for (int source = 0; source < kSourceCount; source++)
        releaseAll(static_cast<Source>(source));
    patternReleaseAll();
    cutAll();
}

AUDIO_CORE_RAM void prepareBlock()
{
    setTempo(sequencer.getCurrentTempo());
    bool shiftHeld = false;
    uint32_t patternTracks = 0;
    for (int slot = 0; slot < kSlots; slot++)
    {
        const int perform = triggers[slot][kSourcePerform];
        const int shift = triggers[slot][kSourceShift];
        const int preview = triggers[slot][kSourcePreview];
        bool pattern = false;
        int patternMacro = 0;
        for (int track = 0; track < kAllTracks; track++)
        {
            if ((patternSlots[track] & (1u << slot)) == 0)
                continue;
            pattern = true;
            patternTracks |= 1u << track;
            const int value = patternValues[track][slot];
            patternMacro = value > patternMacro ? value : patternMacro;
        }
        const bool on = perform > 0 || shift > 0 || preview > 0 || pattern;
        int macro = perform > shift ? perform : shift;
        macro = patternMacro > macro ? patternMacro : macro;
        shiftHeld = shiftHeld || shift > 0;
        setGate(slot, on, macro > 0 ? macro : -1);
    }

    uint32_t route = 0;
    if (needsInput())
    {
        const uint32_t armed = armedTracks | patternTracks; // pattern punch fx arm their tracks meanwhile
        const bool all = armed == 0 || (shiftHeld && mtConfig.common.punchShiftAll);
        route = all ? kEveryInput | kLineRoute : routeOf(armed) | (armed & kArmLineIn ? kLineRoute : 0u);
    }
    MixerAndFxs<audioEngine::kVoices>* mixer = engine.getMixerAndFx();
    if (route != lastRoute)
    {
        for (int input = 0; input < kBusInputs; input++)
        {
            const float gain = (route & (1u << input)) ? 1.0f : 0.0f;
            mixer->getPunchBus(MixerAndFxChannelType::kLeft)->gain(input, gain);
            mixer->getPunchBus(MixerAndFxChannelType::kRight)->gain(input, gain);
        }
        lastRoute = route;
    }
    // the line in at the gain the mix has it at, so the punch-in's change (wet minus this) cancels its dry
    const float lineGain = (route & kLineRoute) ? engine.getLineInMixGain() : 0.0f;
    if (lineGain != lastLineGain)
    {
        mixer->getPunchBus(MixerAndFxChannelType::kLeft)->gain(kLineInput, lineGain);
        mixer->getPunchBus(MixerAndFxChannelType::kRight)->gain(kLineInput, lineGain);
        lastLineGain = lineGain;
    }
}

} // namespace punch
