#include "insertChannels.h"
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
    rv.SetTime(0.97f * p[0]);
    rv.SetLP(1.0f - p[1]);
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
    for (int c = 0; c < kChannelCount; c++)
    {
        Channel& ch = channels[c];
        std::memset(&ch, 0, sizeof(ch));
        for (int s = 0; s < kSlots; s++)
        {
            setDefaults(ch.slot[s], kOff);
            ch.mod[s].target = kParams; // memset left none's amount at 0 too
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
    if (isPunchOnly(slot.type))
    {
        SetSlotResult refused = isPunchChannel(id) ? kSetSlotOk : kSetSlotPunchOnly;
        for (const ChannelId other : { kPunch, kPunch2 })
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
    if (ok)
        ch.slot[slotIdx] = slot;
    ENABLE_AUDIO_INTERRUPTS();
    if (!ok && result)
        *result = kSetSlotNoReverb;
    return ok;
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

bool widensStereo(const Channel& ch)
{
    if (!channelsReady)
        return false;
    for (const Slot& s : ch.slot)
    {
        if (s.type == kChorus || s.type == kReverb || s.type == kTwinBand || s.type == kVocoder)
            return true;
        if (s.type == kGate && s.params[kGateShift] > 0) // the right side's pattern runs apart
            return true;
        // Cassette widens when its second tape head is on (Stereo above 0).
        if (s.type == kCassette && s.params[kCassetteStereo] > 0)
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

void processChannel(Channel& ch, float* l, float* r, uint32_t n)
{
    if (!channelsReady)
        return;
    ch.inPeak = std::max(ch.inPeak, peakOf(l, r, n));
    for (int s = 0; s < kSlots; s++)
    {
        const Slot* slot = &ch.slot[s];
        Slot moved;
        if (slot->type != kOff)
        {
            const Mod& m = ch.mod[s];
            const float v = lfo::value(ch.lfo[s], m.shape);
            lfo::advance(ch.lfo[s], n * lfo::hz(m.rate) / kSampleRate, lfoSeed);
            if (modActive(ch, s))
            {
                const ParamDesc& p = describe(slot->type).p[m.target];
                moved = *slot;
                const float to = moved.params[m.target] + v * m.amount * 0.005f * (p.max - p.min);
                const int k = static_cast<int>(std::lround(to));
                moved.params[m.target] = static_cast<int16_t>(k < p.min ? p.min : k > p.max ? p.max : k);
                slot = &moved;
            }
        }
        if (slot->type == kReverb)
            runReverb(ch.state[s], *slot, l, r, n);
        else
            run(ch.state[s], *slot, l, r, n);
    }
    ch.outPeak = std::max(ch.outPeak, peakOf(l, r, n));
}

void runSlot(Channel& ch, int slotIdx, const Slot& slot, float* l, float* r, uint32_t n)
{
    if (!channelsReady || slotIdx < 0 || slotIdx >= kSlots)
        return;
    if (slot.type == kReverb)
        runReverb(ch.state[slotIdx], slot, l, r, n);
    else
        run(ch.state[slotIdx], slot, l, r, n);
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
