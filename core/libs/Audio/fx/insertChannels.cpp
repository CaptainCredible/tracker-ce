#include "insertChannels.h"
#include "cpuMeter.h"
#include "punch.h"
#include "sidechain.h"

#if FEATURE_REALTIME_FX

#include <cr_section_macros.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <new>

#include "interruptsControl.h"
#include "reverb.h"

namespace insertfx
{
namespace
{
constexpr int kReverbLineLength = 16384; // Reverb's FxEngine size, per buffer

__NOINIT(EXTERNAL_RAM) Channel channels[kChannelCount];
__NOINIT(EXTERNAL_RAM) float delayLines[kChannelCount][kSlots][2 * kDelayLength];

__NOINIT(EXTERNAL_RAM) alignas(Reverb) uint8_t reverbStorage[kReverbPool][sizeof(Reverb)];
__NOINIT(EXTERNAL_RAM) uint16_t reverbBuffers[kReverbPool][2][kReverbLineLength];
__NOINIT(EXTERNAL_RAM) int16_t reverbScratch[2][128];
bool reverbInUse[kReverbPool];
// CE-CC 1.1.76: polyphonic Combs' voices (mtStructs.h takes their room from the sample memory)
__NOINIT(EXTERNAL_RAM) CombBank combBanks[kCombPolyPool];
bool combBankInUse[kCombPolyPool];
static_assert(sizeof(combBanks) <= 232 * 1024, "the room mtStructs.h's SAMPLE_MEMORY_SIZE leaves for them");
// CE-CC 1.1.79: Looprs' buffers, likewise
__NOINIT(EXTERNAL_RAM) LoopBuffer loopBuffers[kLooprPool];
bool loopBufferInUse[kLooprPool];
static_assert(sizeof(loopBuffers) <= 1380 * 1024, "the room mtStructs.h's SAMPLE_MEMORY_SIZE leaves for them");
uint32_t lfoSeed = 0x9e3779b9u;
constexpr float kSampleRate = 44100.0f;

// The platform starts the audio interrupt before the engine (and so initChannels) is set up, and the
// state above is uninitialised RAM until then. Every audio-side entry point checks this first, so
// the inserts pass audio through untouched until initChannels has run. (Zeroed .bss, in DTCM.)
volatile bool channelsReady = false;

Reverb& reverbAt(int idx)
{
    return *reinterpret_cast<Reverb*>(reverbStorage[idx]);
}

// Audio interrupt must be off.
uint8_t acquireReverb()
{
    for (int i = 0; i < kReverbPool; i++)
    {
        if (!reverbInUse[i])
        {
            reverbInUse[i] = true;
            reverbAt(i).Reset();
            return static_cast<uint8_t>(i + 1);
        }
    }
    return 0;
}

void releaseReverb(uint8_t entry)
{
    if (entry > 0 && entry <= kReverbPool)
        reverbInUse[entry - 1] = false;
}

// CE-CC 1.1.76: a polyphonic Comb takes a bank when it first plays more than one note (audio side) and
// gives it back when the slot changes type (setSlot, audio interrupt off). None free: it plays mono.
void takeCombBank(State& st, const Slot& slot)
{
    if (st.comb || slot.type != kComb || slot.params[kCombChannel] <= 0 || slot.params[kCombPoly] <= 1)
        return;
    for (int i = 0; i < kCombPolyPool; i++)
    {
        if (!combBankInUse[i])
        {
            combBankInUse[i] = true;
            combBanks[i].ready = false;
            st.comb = &combBanks[i];
            return;
        }
    }
}

void releaseCombBank(State& st)
{
    if (st.comb)
        combBankInUse[st.comb - combBanks] = false;
    st.comb = nullptr;
}

// Audio interrupt must be off. A Loopr's buffer (not cleared: the Loopr reads only what it recorded
// itself), or null when none is free.
LoopBuffer* acquireLoopBuffer()
{
    for (int i = 0; i < kLooprPool; i++)
    {
        if (!loopBufferInUse[i])
        {
            loopBufferInUse[i] = true;
            return &loopBuffers[i];
        }
    }
    return nullptr;
}

void releaseLoopBuffer(State& st)
{
    if (st.loop)
        loopBufferInUse[st.loop - loopBuffers] = false;
    st.loop = nullptr;
}

void runReverb(State& st, const Slot& slot, float* l, float* r, uint32_t n)
{
    if (st.reverb == 0 || n > 128)
        return;
    Reverb& rv = reverbAt(st.reverb - 1);
    const Desc& d = describe(kReverb);
    float p[5];
    for (int i = 0; i < 5; i++)
    {
        const int16_t v = slot.params[i];
        p[i] = (v < d.p[i].min ? d.p[i].min : v > d.p[i].max ? d.p[i].max : v) / 127.0f;
    }
    // CE-CC: HOLD shuts the input out and keeps the tail going: no loss in the loop's filters, and a
    // time just short of 1 (60 dB down after about half an hour, so it can't build up)
    const bool hold = slot.params[kReverbHold] > 0;
    rv.SetInputGain(hold ? 0.0f : 0.2f);
    rv.SetTime(hold ? 0.999f : 0.97f * p[0]);
    rv.SetLP(hold ? 1.0f : 1.0f - p[1]);
    rv.SetPredelayLength(p[2]);
    rv.SetDiffusion(p[3]);
    rv.SetAmount(p[4]);

    int16_t* sl = reverbScratch[0];
    int16_t* sr = reverbScratch[1];
    for (uint32_t i = 0; i < n; i++)
    {
        const float vl = l[i] * 32767.0f, vr = (r ? r[i] : l[i]) * 32767.0f;
        sl[i] = static_cast<int16_t>(vl > 32767.0f ? 32767.0f : vl < -32767.0f ? -32767.0f : vl);
        sr[i] = static_cast<int16_t>(vr > 32767.0f ? 32767.0f : vr < -32767.0f ? -32767.0f : vr);
    }
    rv.Process(sl, sr, n);
    for (uint32_t i = 0; i < n; i++)
    {
        l[i] = sl[i] * (1.0f / 32767.0f);
        if (r)
            r[i] = sr[i] * (1.0f / 32767.0f);
    }
}
} // namespace

void initChannels()
{
    channelsReady = false;
    for (int i = 0; i < kReverbPool; i++)
    {
        Reverb* rv = new (reverbStorage[i]) Reverb();
        rv->Init(reverbBuffers[i][0], reverbBuffers[i][1]);
        rv->SetInputGain(0.2f);
        rv->Reset();
        reverbInUse[i] = false;
    }
    for (bool& b : combBankInUse)
        b = false;
    for (bool& b : loopBufferInUse)
        b = false;
    for (int c = 0; c < kChannelCount; c++)
    {
        Channel& ch = channels[c];
        std::memset(&ch, 0, sizeof(ch));
        for (int s = 0; s < kSlots; s++)
        {
            setDefaults(ch.slot[s], kOff);
            ch.mod[s].target = kModNone; // memset left none's amount at 0 too
            for (int m = 0; m < kMacros; m++)
            {
                ch.macro[s][m] = -1;
                for (int d = 0; d < kMacroDests; d++)
                    ch.macroTo[s][m][d] = kParams;
            }
            ch.bypass[s] = false;
            ch.state[s].delay = delayLines[c][s];
            reset(ch.state[s]);
        }
    }
    sidechain::init();
    asm volatile("dmb" ::: "memory"); // the state is written before the audio interrupt may use it
    channelsReady = true;
}

Channel& channel(ChannelId id)
{
    return channels[id < kChannelCount ? id : kMaster];
}

bool setSlot(ChannelId id, int slotIdx, const Slot& slot, SetSlotResult* result)
{
    if (result)
        *result = kSetSlotOk;
    if (id >= kChannelCount || slotIdx < 0 || slotIdx >= kSlots)
        return false;
    if (isPunchEngine(slot.type))
    {
        SetSlotResult refused = isPunchChannel(id) || !isPunchOnly(slot.type) ? kSetSlotOk : kSetSlotPunchOnly;
        for (int other = 0; other < kChannelCount && refused == kSetSlotOk; other++) // CE-CC 1.1.55: inserts too
        {
            for (int s = 0; s < kSlots && refused == kSetSlotOk; s++)
            {
                if ((other != id || s != slotIdx) && punchKind(channels[other].slot[s].type) == punchKind(slot.type))
                    refused = kSetSlotPunchTaken;
            }
        }
        if (refused != kSetSlotOk)
        {
            if (result)
                *result = refused;
            return false;
        }
    }
    if (slot.type == kSmear)
    {
        int count = 0;
        for (int c = 0; c < kChannelCount; c++)
        {
            for (int s = 0; s < kSlots; s++)
            {
                if ((c != id || s != slotIdx) && channels[c].slot[s].type == kSmear)
                    count++;
            }
        }
        if (count >= kSmearMax)
        {
            if (result)
                *result = kSetSlotTooMany;
            return false;
        }
    }
    bool ok = true;
    DISABLE_AUDIO_INTERRUPTS();
    Channel& ch = channels[id];
    State& st = ch.state[slotIdx];
    const bool wasReverb = ch.slot[slotIdx].type == kReverb, isReverb = slot.type == kReverb;
    if (isReverb && !wasReverb)
    {
        st.reverb = acquireReverb();
        ok = st.reverb != 0;
    }
    else if (!isReverb && wasReverb)
    {
        releaseReverb(st.reverb);
        st.reverb = 0;
    }
    const bool wasLoopr = ch.slot[slotIdx].type == kLoopr, isLoopr = slot.type == kLoopr;
    bool noLoopr = false;
    if (ok && isLoopr && !wasLoopr)
    {
        st.loop = acquireLoopBuffer();
        ok = st.loop != nullptr;
        noLoopr = !ok;
    }
    else if (ok && !isLoopr && wasLoopr)
    {
        releaseLoopBuffer(st);
    }
    if (ok && ch.slot[slotIdx].type == kComb && slot.type != kComb)
        releaseCombBank(st);
    if (ok)
    {
        ch.slot[slotIdx] = slot;
        ch.sleeping = false; // a Loopr set to PLAY plays with no input
    }
    ENABLE_AUDIO_INTERRUPTS();
    if (!ok && result)
        *result = noLoopr ? kSetSlotNoLoopr : kSetSlotNoReverb;
    return ok;
}

void setMacroDests(ChannelId id, int slotIdx, const MacroDest (&dests)[kMacros][kMacroDests])
{
    if (id >= kChannelCount || isPunchChannel(id) || slotIdx < 0 || slotIdx >= kSlots)
        return;
    DISABLE_AUDIO_INTERRUPTS();
    for (int m = 0; m < kMacros; m++)
    {
        for (int d = 0; d < kMacroDests; d++)
        {
            channels[id].macroTo[slotIdx][m][d] = dests[m][d].to;
            channels[id].macroAmt[slotIdx][m][d] = dests[m][d].amount;
        }
    }
    ENABLE_AUDIO_INTERRUPTS();
}

void setMacro(ChannelId id, int slotIdx, int macro, int value)
{
    if (id >= kChannelCount || isPunchChannel(id) || slotIdx < 0 || slotIdx >= kSlots || macro < 0 || macro >= kMacros)
        return;
    channels[id].macro[slotIdx][macro] = static_cast<int8_t>(value < 0 ? -1 : value > 100 ? 100 : value);
    if (value > 0)
        channels[id].sleeping = false; // an Asplode pressed plays its recording, input or not
}

void releaseMacros()
{
    for (Channel& ch : channels)
    {
        for (auto& slotMacros : ch.macro)
        {
            for (int8_t& m : slotMacros)
                m = -1;
        }
    }
}

void setBypass(ChannelId id, int slotIdx, bool bypass)
{
    if (id >= kChannelCount || slotIdx < 0 || slotIdx >= kSlots)
        return;
    channels[id].bypass[slotIdx] = bypass;
}

void setMod(ChannelId id, int slotIdx, const Mod& mod)
{
    if (id >= kChannelCount || isPunchChannel(id) || slotIdx < 0 || slotIdx >= kSlots)
        return;
    DISABLE_AUDIO_INTERRUPTS();
    channels[id].mod[slotIdx] = mod;
    ENABLE_AUDIO_INTERRUPTS();
}

bool modActive(const Channel& ch, int slotIdx)
{
    const Mod& m = ch.mod[slotIdx];
    return ch.slot[slotIdx].type != kOff && m.amount != 0 && m.target < describe(ch.slot[slotIdx].type).count;
}

const Slot& getSlot(ChannelId id, int slotIdx)
{
    return channel(id).slot[slotIdx < 0 || slotIdx >= kSlots ? 0 : slotIdx];
}

bool hasActiveSlot(const Channel& ch)
{
    if (!channelsReady)
        return false;
    for (const Slot& s : ch.slot)
    {
        if (s.type != kOff && s.type < kTypeCount)
            return true;
    }
    return false;
}

bool keepsAwake(const Channel& ch)
{
    if (!channelsReady)
        return false;
    for (const Slot& s : ch.slot)
    {
        if (s.type == kLoopr)
            return true;
    }
    return false;
}

bool widensStereo(const Channel& ch)
{
    if (!channelsReady)
        return false;
    for (const Slot& s : ch.slot)
    {
        if (s.type == kChorus || s.type == kReverb || s.type == kTwinBand || s.type == kVocoder ||
            s.type == kAsplode || s.type == kAsplode2 || s.type == kFadeToGrey)
            return true;
        if (s.type == kGate && s.params[kGateShift] > 0) // the right side's pattern runs apart
            return true;
        // Cassette widens when its second tape head is on (Stereo above 0).
        if (s.type == kCassette && s.params[kCassetteStereo] > 0)
            return true;
        if (s.type == kRingMod && s.params[kRingSpread] > 0 && s.params[kRingSource] < 3) // CE-CC 1.1.59
            return true;
    }
    return false;
}

static float peakOf(const float* l, const float* r, uint32_t n)
{
    float peak = 0.0f;
    for (uint32_t i = 0; i < n; i++)
    {
        peak = std::max(peak, std::fabs(l[i]));
        if (r)
            peak = std::max(peak, std::fabs(r[i]));
    }
    return peak;
}

void takeLevels(ChannelId id, float& in, float& out)
{
    Channel& ch = channel(id);
    in = ch.inPeak;
    out = ch.outPeak;
    ch.inPeak = 0.0f;
    ch.outPeak = 0.0f;
}

float gainReductionDb(ChannelId id, int slotIdx)
{
    const Channel& ch = channel(id);
    if (slotIdx < 0 || slotIdx >= kSlots || !isDynamics(ch.slot[slotIdx].type))
        return 0.0f;
    return ch.state[slotIdx].gainReductionDb;
}

// CE-CC 1.1.101: a slot's time, for the Inserts page's CPU view
static inline void meterSlot(const Channel& ch, int s, uint32_t start)
{
    const ptrdiff_t id = &ch - channels;
    if (id >= 0 && id < kChannelCount)
        cpumeter::acc.slot[id][s] += cpumeter::now() - start;
}

void processChannel(Channel& ch, float* l, float* r, uint32_t n)
{
    if (!channelsReady)
        return;
    ch.inPeak = std::max(ch.inPeak, peakOf(l, r, n));
    for (int s = 0; s < kSlots; s++)
    {
        const Slot* slot = &ch.slot[s];
        Slot moved;
        if (slot->type != kOff && ch.bypass[s])
            continue; // CE-CC 1.1.59: bypassed, its settings kept
        int macroA = ch.macro[s][0];
        if (slot->type != kOff)
        {
            const Mod& mod = ch.mod[s];
            const float lfoNow = lfo::value(ch.lfo[s], mod.shape);
            lfo::advance(ch.lfo[s], n * lfo::hz(mod.rate) / kSampleRate, lfoSeed);
            // the macros first (each destination from its knob by its amount), then the LFO around that.
            // CE-CC 1.1.61: an LFO on a macro moves its value (-100..100) around the pattern's (or 0).
            const Desc& desc = describe(slot->type);
            for (int m = 0; m < kMacros; m++)
            {
                int v = ch.macro[s][m] < 0 ? 0 : ch.macro[s][m];
                if (mod.target == kModMacroA + m && mod.amount != 0)
                {
                    v += static_cast<int>(std::lround(lfoNow * mod.amount * 0.5f));
                    v = v < -100 ? -100 : v > 100 ? 100 : v;
                }
                if (m == 0)
                    macroA = v;
                if (v == 0)
                    continue;
                for (int d = 0; d < kMacroDests; d++)
                {
                    const uint8_t t = ch.macroTo[s][m][d];
                    if (t >= desc.count || ch.macroAmt[s][m][d] == 0)
                        continue;
                    const ParamDesc& p = desc.p[t];
                    if (slot != &moved)
                    {
                        moved = *slot;
                        slot = &moved;
                    }
                    const int k = moved.params[t] +
                                  static_cast<int>(std::lround(ch.macroAmt[s][m][d] * v * 0.0001f * (p.max - p.min)));
                    moved.params[t] = static_cast<int16_t>(k < p.min ? p.min : k > p.max ? p.max : k);
                }
            }
            if (modActive(ch, s))
            {
                const ParamDesc& p = describe(slot->type).p[mod.target];
                if (slot != &moved)
                    moved = *slot;
                const float to = moved.params[mod.target] + lfoNow * mod.amount * 0.005f * (p.max - p.min);
                const int k = static_cast<int>(std::lround(to));
                moved.params[mod.target] = static_cast<int16_t>(k < p.min ? p.min : k > p.max ? p.max : k);
                slot = &moved;
            }
        }
        const uint32_t start = cpumeter::enabled ? cpumeter::now() : 0; // CE-CC 1.1.101
        if (slot->type == kReverb)
            runReverb(ch.state[s], *slot, l, r, n);
        else if (isPunchEngine(slot->type))
            punch::runInsert(*slot, macroA > 0, l, r, n); // pressed while macro A is up (its LFO too)
        else
        {
            takeCombBank(ch.state[s], *slot);
            run(ch.state[s], *slot, l, r, n);
        }
        if (cpumeter::enabled && slot->type != kOff)
            meterSlot(ch, s, start);
    }
    ch.outPeak = std::max(ch.outPeak, peakOf(l, r, n));
}

void runSlot(Channel& ch, int slotIdx, const Slot& slot, float* l, float* r, uint32_t n)
{
    if (!channelsReady || slotIdx < 0 || slotIdx >= kSlots)
        return;
    const uint32_t start = cpumeter::enabled ? cpumeter::now() : 0; // CE-CC 1.1.101
    if (slot.type == kReverb)
        runReverb(ch.state[slotIdx], slot, l, r, n);
    else
    {
        takeCombBank(ch.state[slotIdx], slot);
        run(ch.state[slotIdx], slot, l, r, n);
    }
    if (cpumeter::enabled && slot.type != kOff)
        meterSlot(ch, slotIdx, start);
}

bool ready()
{
    return channelsReady;
}

void meterChannel(Channel& ch, const float* l, const float* r, uint32_t n)
{
    if (!channelsReady)
        return;
    ch.inPeak = std::max(ch.inPeak, peakOf(l, r, n));
    ch.outPeak = ch.inPeak;
}

} // namespace insertfx

#endif // FEATURE_REALTIME_FX
