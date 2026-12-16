#include "punch.h"

#if FEATURE_REALTIME_FX

#include <cr_section_macros.h>
#include <cmath>
#include <cstring>

#include "asplode2Engine.h"
#include "asplodeEngine.h"
#include "fadeToGrey.h"
#include "insertChannels.h"
#include "interruptsControl.h"
#include "tapeStop.h"

#if __has_include("config.h")
#include "config.h"
#endif
#ifdef AUDIO_CORE_RAM
#define PUNCH_HOT AUDIO_CORE_RAM
#else
#define PUNCH_HOT
#endif

namespace punch
{
namespace
{
using insertfx::Type;

constexpr float kSampleRate = 44100.0f;
constexpr int kMaxBlock = 128;
constexpr float kFadeStep = 1.0f / (kFadeMs * 0.001f * kSampleRate);

// The engines' recordings: Asplode's 2 s and Tape stop's 1 s, int16 per channel. Not cleared: each
// engine only reads what it recorded. Asplode2 uses Asplode's (only one of them can be in a slot). Plain arrays, so no initialiser touches SDRAM before main().
__NOINIT(EXTERNAL_RAM) int16_t asplodeRing[2][asplode::kCapacity];
__NOINIT(EXTERNAL_RAM) int16_t tapeRing[2][tapestop::kCapacity];
__NOINIT(EXTERNAL_RAM) int16_t greyRing[2][fadetogrey::kCapacity];
__NOINIT(EXTERNAL_RAM) float dryL[kMaxBlock];
__NOINIT(EXTERNAL_RAM) float dryR[kMaxBlock];
__NOINIT(EXTERNAL_RAM) float monoR[kMaxBlock]; // runInsert on a mono channel
float insertFade = 0.0f; // runInsert's Asplode in and out (only one Asplode runs anywhere)

asplode::Engine asplodeEngine;
asplode2::Engine asplode2Engine;
tapestop::Engine tapeEngine;
fadetogrey::Engine greyEngine;
float tempo = 120.0f;

enum Stage : uint8_t
{
    kStageIdle,
    kStageAttack,
    kStageDecay,
    kStageSustain,
    kStageRelease,
};

struct Run
{
    float fade; // 0..1, how far the slot is in
    float env;  // 0..1
    float rel;  // 1..0 while releasing
    float envFrom;  // the envelope's level when its release started
    lfo::Run lfo;
    int16_t macro, lastMacro;
    Stage stage;
    bool gate, wasGate;
};

Settings settings[kSlots];
Run runs[kSlots];
volatile bool ready = false;
volatile bool cutPending = false; // Panic: no releases, no spin-up
volatile float busPeak = 0.0f;     // for the animations
float lastWet[kSlots];             // likewise
__NOINIT(EXTERNAL_RAM) int16_t liveValues[kSlots][insertfx::kParams]; // likewise
uint32_t randomSeed = 0x2545f491u;

// The extra targets' values, in Target order from kTargetWet, None's place unused.
constexpr int kExtras = kTargetCount - kTargetWet;
struct Values
{
    insertfx::Slot slot;
    int extra[kExtras];
};

int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

int getValue(const Values& v, uint8_t target)
{
    return target < insertfx::kParams ? v.slot.params[target] : v.extra[target - kTargetWet];
}

void setValue(Values& v, uint8_t target, int value)
{
    if (target < insertfx::kParams)
        v.slot.params[target] = static_cast<int16_t>(value);
    else
        v.extra[target - kTargetWet] = value;
}

float fraction(const insertfx::Slot& slot, int param)
{
    return clampInt(slot.params[param], 0, 127) / 127.0f;
}

// Config values were 0-100 in 1.1.23b; these are the same knob ranges from 0-127.
asplode::Params asplodeParams(const insertfx::Slot& slot)
{
    asplode::Params p;
    p.level = 0.01f + 9.99f * fraction(slot, insertfx::kAsplodeLevel); // K1 0.01..10
    p.spread = 1.5f * fraction(slot, insertfx::kAsplodeSpread);        // K2 0..1.5
    p.time = 15.0f - 9.0f * fraction(slot, insertfx::kAsplodeTime);    // K3 15 (slow)..6 (fast)
    p.start = 9.4f + 0.6f * fraction(slot, insertfx::kAsplodeStart);   // K4 9.4..10
    p.xfade = 1000.0f * fraction(slot, insertfx::kAsplodeCrossfade);  // K5 0..1000 samples
    p.pitch = -5.0f + 10.0f * fraction(slot, insertfx::kAsplodePitch); // K6 -5..5, top: as recorded
    return p;
}

asplode2::Params asplode2Params(const insertfx::Slot& slot)
{
    asplode2::Params p;
    p.level = 0.01f + 9.99f * fraction(slot, insertfx::kAsplode2Level);
    p.spread = 1.5f * fraction(slot, insertfx::kAsplode2Spread);
    p.time = 15.0f - 9.0f * fraction(slot, insertfx::kAsplode2Time);
    // CE-CC 1.1.54: up to 5 V (1 s), on a square curve so the short end stays fine (was 0.6 V straight)
    const float len = fraction(slot, insertfx::kAsplode2Length);
    p.length = 5.0f * len * len;
    p.xfade = 1000.0f * fraction(slot, insertfx::kAsplode2Crossfade);
    p.pitch = -5.0f + 10.0f * fraction(slot, insertfx::kAsplode2Pitch);
    const float d = fraction(slot, insertfx::kAsplode2Drift);
    p.drift = d * d; // finer at the slow end
    return p;
}

tapestop::Params tapeParams(const insertfx::Slot& slot)
{
    tapestop::Params p;
    p.stopSeconds = tapeStopSeconds(slot.params[insertfx::kTapeStopTime]);
    // 0..127: from 1/3 (keeps its speed, then drops) through 1 (linear) to 3 (slows at once)
    p.curve = std::exp2((clampInt(slot.params[insertfx::kTapeStopCurve], 0, 127) - 64) / 64.0f * 1.585f);
    p.spinSeconds = tapeSpinUpSeconds(slot.params[insertfx::kTapeStopSpinUp]);
    return p;
}

fadetogrey::Params greyParams(const insertfx::Slot& slot)
{
    static constexpr float kBeats[] = { 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f }; // TIME's note lengths
    const int t = clampInt(slot.params[insertfx::kFadeToGreyTime], 0, 5);
    fadetogrey::Params p;
    p.amount = fraction(slot, insertfx::kFadeToGreyAmount);
    p.delaySamples = kBeats[t] * 60.0f / (tempo > 20.0f ? tempo : 20.0f) * kSampleRate;
    p.feedback = fraction(slot, insertfx::kFadeToGreyFeedback);
    p.narrow = fraction(slot, insertfx::kFadeToGreyNarrow);
    p.fade = fraction(slot, insertfx::kFadeToGreyFade);
    return p;
}

insertfx::Channel& chainChannel(int chain)
{
    return insertfx::channel(chain == 0 ? insertfx::kPunch : insertfx::kPunch2);
}

float peakOf(const float* l, const float* r, uint32_t n)
{
    float peak = 0.0f;
    for (uint32_t i = 0; i < n; i++)
    {
        const float a = std::fabs(l[i]), b = std::fabs(r[i]);
        peak = a > peak ? a : peak;
        peak = b > peak ? b : peak;
    }
    return peak;
}

// sustain 0..1; rel: the slot's release ramp (1..0), which the envelope's release follows
void advanceEnvelope(Run& run, int attack, int decay, float sustain, uint32_t n)
{
    if (run.stage == kStageRelease)
    {
        run.env = run.envFrom * run.rel;
        if (run.env <= 0.0f)
        {
            run.env = 0.0f;
            run.stage = kStageIdle;
        }
        return;
    }
    if (run.stage == kStageSustain)
    {
        run.env = sustain;
        return;
    }
    if (run.stage == kStageAttack)
    {
        run.env += n / (envelopeSeconds(attack) * kSampleRate);
        if (run.env >= 1.0f)
        {
            run.env = 1.0f;
            run.stage = kStageDecay;
        }
    }
    else if (run.stage == kStageDecay)
    {
        run.env -= n / (envelopeSeconds(decay) * kSampleRate);
        if (sustain > 0.0f && run.env <= sustain)
        {
            run.env = sustain;
            run.stage = kStageSustain;
        }
        else if (run.env <= 0.0f)
        {
            run.env = 0.0f;
            run.stage = kStageIdle;
        }
    }
}

// -1..1, then moves the phase on by n samples.
float advanceLfo(Run& run, int shape, int rate, uint32_t n)
{
    const float v = lfo::value(run.lfo, shape);
    lfo::advance(run.lfo, n * lfo::hz(rate) / kSampleRate, randomSeed);
    return v;
}
} // namespace

bool targetRange(Type type, uint8_t target, int& min, int& max)
{
    if (target < insertfx::kParams)
    {
        const insertfx::Desc& d = insertfx::describe(type);
        if (target >= d.count)
            return false;
        min = d.p[target].min;
        max = d.p[target].max;
        return true;
    }
    switch (target)
    {
        case kTargetWet: min = 0; max = kWetMax; return true;
        case kTargetAttack:
        case kTargetDecay: min = 0; max = kTimeMax; return true;
        case kTargetAmount:
        case kTargetLfoAmount: min = -kAmountMax; max = kAmountMax; return true;
        case kTargetLfoRate: min = 0; max = kLfoRateMax; return true;
        case kTargetSustain: min = 0; max = kSustainMax; return true;
        default: return false;
    }
}

Settings defaultSettings(Type type)
{
    Settings s;
    s.macroTarget = kTargetWet;
    s.envTarget = kTargetNone;
    s.envAmount = 50;
    s.envAttack = 0;
    s.envDecay = 64;
    s.wet = kWetMax;
    s.release = 0;
    s.modMode = kModEnvelope;
    s.lfoShape = kLfoSine;
    s.lfoRate = 64; // about 1 Hz
    s.lfoAmount = 50;
    s.envSustain = 0;
    if (type == insertfx::kAsplode)
    {
        s.macroTarget = insertfx::kAsplodePitch; // as Asplode's perform FX did in 1.1.23b
    }
    else if (type == insertfx::kAsplode2)
    {
        s.macroTarget = insertfx::kAsplode2Pitch;
    }
    else if (type == insertfx::kTapeStop)
    {
        s.macroTarget = insertfx::kTapeStopTime;
    }
    else if (type == insertfx::kFadeToGrey)
    {
        s.macroTarget = insertfx::kFadeToGreyAmount;
    }
    else if (type == insertfx::kFilter)
    {
        s.macroTarget = insertfx::kFilterCutoff;
    }
    else if (type == insertfx::kComb)
    {
        s.macroTarget = insertfx::kCombFreq;
    }
    else if (type == insertfx::kTwinBand)
    {
        s.macroTarget = insertfx::kTwinMix;
    }
    else if (type == insertfx::kOff || type >= insertfx::kTypeCount)
    {
        s.macroTarget = kTargetNone;
    }
    return s;
}

float envelopeSeconds(int value)
{
    return 0.001f * std::exp2(clampInt(value, 0, kTimeMax) / 127.0f * 13.2877f); // 1 ms..10 s
}

float releaseSeconds(int value)
{
    value = clampInt(value, 0, kTimeMax);
    return value == 0 ? 0.0f : 0.01f * std::exp2((value - 1) / 126.0f * 9.9658f); // 10 ms..10 s
}

float lfoHz(int value)
{
    return lfo::hz(value);
}

lfo::Run lfoState(int slot)
{
    return slot >= 0 && slot < kSlots ? runs[slot].lfo : lfo::Run{ 0.0f, 0.0f, 0.0f };
}

float tapeStopSeconds(int value)
{
    return 0.05f * std::exp2(clampInt(value, 0, 127) / 127.0f * 5.9069f); // 50 ms..3 s
}

float tapeSpinUpSeconds(int value)
{
    value = clampInt(value, 0, 127);
    return value == 0 ? 0.0f : 0.05f * std::exp2((value - 1) / 126.0f * 5.3219f); // 50 ms..2 s
}

void init()
{
    asplodeEngine.init(asplodeRing[0], asplodeRing[1]); // only the pointers; the rings stay as they are
    asplode2Engine.init(asplodeRing[0], asplodeRing[1]);
    tapeEngine.init(tapeRing[0], tapeRing[1]);
    greyEngine.init(greyRing[0], greyRing[1]);
    for (int s = 0; s < kSlots; s++)
    {
        settings[s] = defaultSettings(insertfx::kOff);
        runs[s] = Run{};
    }
    asm volatile("dmb" ::: "memory");
    ready = true;
}

void setSettings(int slot, const Settings& value)
{
    if (slot < 0 || slot >= kSlots)
        return;
    DISABLE_AUDIO_INTERRUPTS();
    settings[slot] = value;
    ENABLE_AUDIO_INTERRUPTS();
}

void cutAll()
{
    cutPending = true;
}

Status status(int slot)
{
    Status st{ false, false, -1, 0.0f };
    if (slot < 0 || slot >= kSlots)
        return st;
    const Run& run = runs[slot];
    st.held = run.gate;
    st.in = run.fade > 0.0f || run.gate || run.rel > 0.0f;
    st.macro = run.gate ? run.macro : (run.rel > 0.0f ? run.lastMacro : -1);
    st.amount = run.fade * lastWet[slot];
    return st;
}

bool liveParams(int slot, int16_t* out)
{
    if (slot < 0 || slot >= kSlots || !status(slot).in)
        return false;
    std::memcpy(out, liveValues[slot], sizeof(liveValues[slot]));
    return true;
}

float takeBusLevel()
{
    const float v = busPeak;
    busPeak = 0.0f;
    return v;
}

void setTempo(float bpm)
{
    tempo = bpm;
}

void setGate(int slot, bool on, int macro)
{
    if (slot < 0 || slot >= kSlots)
        return;
    runs[slot].gate = on;
    runs[slot].macro = static_cast<int16_t>(on ? macro : -1);
}

bool needsInput()
{
    if (!ready || !insertfx::ready())
        return false;
    for (int s = 0; s < kSlots; s++)
    {
        const Type type = chainChannel(s / kChainSlots).slot[s % kChainSlots].type;
        if (type == insertfx::kOff || type >= insertfx::kTypeCount)
            continue;
        if (runs[s].gate || runs[s].fade > 0.0f || type == insertfx::kAsplode)
            return true;
        if (type == insertfx::kTapeStop && tapeEngine.busy())
            return true;
    }
    return false;
}

// CE-CC 1.1.55: an Asplode, Asplode2 or Grey in an insert slot, on the punch-in's engines (one of each
// kind anywhere, so they never run twice in a block). The Asplodes are pressed while the slot's macro
// is up (the pattern's Macro fx above 0) and record the rest of the time; Grey runs all the time.
bool runInsert(const insertfx::Slot& slot, bool pressed, float* l, float* r, uint32_t n)
{
    if (!ready || n > kMaxBlock)
        return false;
    float* right = r;
    if (right == nullptr)
    {
        std::memcpy(monoR, l, n * sizeof(float));
        right = monoR;
    }
    const Type type = slot.type;
    bool changed = true;
    if (type == insertfx::kFadeToGrey)
    {
        greyEngine.process(l, right, static_cast<int>(n), greyParams(slot));
    }
    else if (type == insertfx::kAsplode || type == insertfx::kAsplode2)
    {
        if (!pressed && insertFade <= 0.0f)
        {
            if (type == insertfx::kAsplode)
                changed = asplodeEngine.process(l, right, static_cast<int>(n), false, 1.0f, asplodeParams(slot));
            else
            {
                asplode2Engine.reset();
                changed = false;
            }
        }
        else
        {
            std::memcpy(dryL, l, n * sizeof(float));
            std::memcpy(dryR, right, n * sizeof(float));
            if (type == insertfx::kAsplode)
                asplodeEngine.process(l, right, static_cast<int>(n), pressed, 1.0f, asplodeParams(slot));
            else
                asplode2Engine.process(l, right, static_cast<int>(n), pressed, asplode2Params(slot));
            const float target = pressed ? 1.0f : 0.0f;
            float fade = insertFade;
            for (uint32_t i = 0; i < n; i++)
            {
                fade = fade < target ? (fade + kFadeStep > target ? target : fade + kFadeStep)
                                     : (fade - kFadeStep < target ? target : fade - kFadeStep);
                l[i] = dryL[i] + fade * (l[i] - dryL[i]);
                right[i] = dryR[i] + fade * (right[i] - dryR[i]);
            }
            insertFade = fade;
        }
    }
    else
    {
        return false;
    }
    if (r == nullptr && changed)
    {
        for (uint32_t i = 0; i < n; i++)
            l[i] = 0.5f * (l[i] + monoR[i]);
    }
    return changed;
}

PUNCH_HOT bool process(float* l, float* r, uint32_t n)
{
    if (!ready || !insertfx::ready() || n > kMaxBlock)
        return false;
    bool changed = false;
    const bool cut = cutPending;
    if (cut)
    {
        cutPending = false;
        tapeEngine.reset(); // no spin-up
    }

    for (int s = 0; s < kSlots; s++)
    {
        insertfx::Channel& ch = chainChannel(s / kChainSlots);
        const int idx = s % kChainSlots;
        if (idx == 0)
        {
            // the Inserts page's meters for this chain's row: its input here, its output below
            const float inPeak = peakOf(l, r, n);
            ch.inPeak = inPeak > ch.inPeak ? inPeak : ch.inPeak;
            if (s == 0 && inPeak > busPeak)
                busPeak = inPeak;
        }

        // CE-CC 1.1.59: a bypassed slot counts as empty (its settings kept)
        const Type type = ch.bypass[idx] ? insertfx::kOff : ch.slot[idx].type;
        Run& run = runs[s];
        const bool rising = run.gate && !run.wasGate;
        const bool falling = !run.gate && run.wasGate;
        run.wasGate = run.gate;
        if (type == insertfx::kOff || type >= insertfx::kTypeCount)
        {
            run.fade = 0.0f;
            run.rel = 0.0f;
        }
        else
        {
            const Settings& set = settings[s];
            if (run.gate)
                run.lastMacro = run.macro;
            if (falling && set.release > 0 && type != insertfx::kTapeStop)
                run.rel = 1.0f;
            if (cut)
                run.rel = 0.0f;
            if (rising)
            {
                run.rel = 0.0f;
                run.env = 0.0f;
                run.stage = kStageAttack;
                lfo::restart(run.lfo, randomSeed);
                // a fresh start, unless it is still fading out (Asplode and Tape stop start themselves)
                if (run.fade <= 0.0f && type == insertfx::kFadeToGrey)
                    greyEngine.reset();
                else if (run.fade <= 0.0f && !insertfx::isPunchEngine(type))
                    insertfx::reset(ch.state[idx]);
            }

            // This block's settings: the macro first, then the envelope on top. Releasing, the macro's
            // setting glides from the trigger's value back to the slot's own (the wet fades out).
            const bool releasing = !run.gate && run.rel > 0.0f;
            const int macro = run.gate ? run.macro : releasing ? run.lastMacro : -1;
            float wetScale = 1.0f;
            Values v;
            v.slot = ch.slot[idx];
            v.extra[kTargetWet - kTargetWet] = set.wet;
            v.extra[kTargetAttack - kTargetWet] = set.envAttack;
            v.extra[kTargetDecay - kTargetWet] = set.envDecay;
            v.extra[kTargetAmount - kTargetWet] = set.envAmount;
            v.extra[kTargetLfoRate - kTargetWet] = set.lfoRate;
            v.extra[kTargetLfoAmount - kTargetWet] = set.lfoAmount;
            v.extra[kTargetSustain - kTargetWet] = set.envSustain;
            int lo, hi;
            const bool macroMoves = macro > 0 && targetRange(type, set.macroTarget, lo, hi);
            if (macroMoves)
            {
                int to = lo + ((hi - lo) * macro + 50) / 100;
                if (releasing && set.macroTarget != kTargetWet)
                {
                    const int from = getValue(v, set.macroTarget);
                    to = from + static_cast<int>(std::lround((to - from) * run.rel));
                }
                setValue(v, set.macroTarget, to);
            }
            if (releasing && (!macroMoves || set.macroTarget == kTargetWet))
                wetScale = run.rel;
            if (releasing)
            {
                run.rel -= n / (releaseSeconds(set.release) * kSampleRate);
                if (run.rel < 0.0f)
                    run.rel = 0.0f;
            }
            // the envelope and the LFO, on one target
            float offset = 0.0f; // in % of the target's range
            if (set.modMode != kModLfo)
            {
                const float sustain = clampInt(v.extra[kTargetSustain - kTargetWet], 0, kSustainMax) / 100.0f;
                // let go with a sustain: the envelope falls with the slot's release (at once without one)
                if (!run.gate && sustain > 0.0f && run.stage != kStageIdle && run.stage != kStageRelease)
                {
                    run.envFrom = run.env;
                    run.stage = kStageRelease;
                }
                advanceEnvelope(run, v.extra[kTargetAttack - kTargetWet], v.extra[kTargetDecay - kTargetWet], sustain, n);
                offset += run.env * v.extra[kTargetAmount - kTargetWet];
            }
            if (set.modMode != kModEnvelope)
            {
                const float lfo = advanceLfo(run, set.lfoShape, v.extra[kTargetLfoRate - kTargetWet], n);
                offset += lfo * v.extra[kTargetLfoAmount - kTargetWet] * 0.5f;
            }
            if (offset != 0.0f && set.envTarget < kTargetAttack && targetRange(type, set.envTarget, lo, hi))
            {
                const float moved = getValue(v, set.envTarget) + offset * (hi - lo) / 100.0f;
                setValue(v, set.envTarget, clampInt(static_cast<int>(std::lround(moved)), lo, hi));
            }
            std::memcpy(liveValues[s], v.slot.params, sizeof(liveValues[s]));
            const float wet =
                wetScale * clampInt(v.extra[kTargetWet - kTargetWet], 0, kWetMax) / static_cast<float>(kWetMax);
            lastWet[s] = wet;

            // the Asplodes keep looping while the slot releases
            const bool pressed = run.gate || (releasing && run.rel > 0.0f);
            const bool held = pressed || (type == insertfx::kTapeStop && tapeEngine.busy());
            if (!held && run.fade <= 0.0f)
            {
                run.fade = 0.0f;
                // Asplode records; just after a release it may still be fading its loop out
                if (type == insertfx::kAsplode &&
                    asplodeEngine.process(l, r, static_cast<int>(n), false, 1.0f, asplodeParams(v.slot)))
                    changed = true;
                else if (type == insertfx::kTapeStop)
                    tapeEngine.reset();
                else if (type == insertfx::kAsplode2)
                    asplode2Engine.reset();
            }
            else
            {
                std::memcpy(dryL, l, n * sizeof(float));
                std::memcpy(dryR, r, n * sizeof(float));
                switch (type)
                {
                    case insertfx::kAsplode:
                        asplodeEngine.process(l, r, static_cast<int>(n), pressed, 1.0f, asplodeParams(v.slot));
                        break;
                    case insertfx::kAsplode2:
                        asplode2Engine.process(l, r, static_cast<int>(n), pressed, asplode2Params(v.slot));
                        break;
                    case insertfx::kTapeStop:
                        tapeEngine.process(l, r, static_cast<int>(n), run.gate, tapeParams(v.slot));
                        break;
                    case insertfx::kFadeToGrey: greyEngine.process(l, r, static_cast<int>(n), greyParams(v.slot)); break;
                    default: insertfx::runSlot(ch, idx, v.slot, l, r, n); break;
                }

                const float target = held ? 1.0f : 0.0f;
                float fade = run.fade;
                for (uint32_t i = 0; i < n; i++)
                {
                    fade = fade < target ? (fade + kFadeStep > target ? target : fade + kFadeStep)
                                         : (fade - kFadeStep < target ? target : fade - kFadeStep);
                    const float g = fade * wet;
                    l[i] = dryL[i] + g * (l[i] - dryL[i]);
                    r[i] = dryR[i] + g * (r[i] - dryR[i]);
                }
                run.fade = fade;
                changed = true;
                if (!held && fade <= 0.0f && type == insertfx::kTapeStop)
                    tapeEngine.reset();
                if (!held && fade <= 0.0f && type == insertfx::kAsplode2)
                    asplode2Engine.reset();
            }
        }

        if (idx == kChainSlots - 1)
        {
            const float outPeak = peakOf(l, r, n);
            ch.outPeak = outPeak > ch.outPeak ? outPeak : ch.outPeak;
        }
    }
    return changed;
}

} // namespace punch

#endif // FEATURE_REALTIME_FX
