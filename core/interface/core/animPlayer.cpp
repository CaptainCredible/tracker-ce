#include "animPlayer.h"

#include <cr_section_macros.h>
#include <cstring>

#include "anim/anim.h"
#include "display.h"
#include "fx/insertChannels.h"
#include "fx/lfo.h"
#include "fx/punch.h"
#include "mtStructs.h"
#include "punchControl.h"

namespace animPlayer
{
namespace
{
// In the chip's memory: free between the icons (up to 115162) and the screenshot's buffer (from
// 150000, used only while a screenshot is taken; the next frame writes the animation again).
constexpr uint32_t kRamAddress = 120000;
constexpr uint32_t kScopeAddress = kRamAddress + anim::kW * anim::kH; // up to 129216
constexpr uint32_t kFrameMs = 1000 / anim::kFps;

// Plain data (no initialisers) in EXTERNAL_RAM: nothing runs before main() (see mtStructs.h).
__NOINIT(EXTERNAL_RAM) anim::Canvas canvas;
__NOINIT(EXTERNAL_RAM) anim::State state;
__NOINIT(EXTERNAL_RAM) uint8_t scopePx[kScopeW * kScopeH];
__NOINIT(EXTERNAL_RAM) float scopeLo[kScopeH]; // each row's range, -1..1 (the amount applied),
__NOINIT(EXTERNAL_RAM) float scopeHi[kScopeH]; // newest first (the top)

strAnimView windowView;
strAnimView fullView;
hControl fullControl = -1;
hControl windowControl = -1;
int windowChannel = 0, windowSlot = 0;
float windowLevel = 0.0f;

bool fullShown = false;
int fullSlot = -1;        // the punch slot shown full screen
uint32_t lastFrameMs = 0;
bool started = false;

// the press and release times of what is shown, for Input.since
int shownKey = -1;
bool shownHeld = false;
uint32_t changedMs = 0;
float busLevel = 0.0f;

// The LFOs as the screen sees them. A follower keeps a copy of a slot's LFO in step with the audio's
// while that runs (so what is drawn is what is heard), and runs it on by itself while it does not (a
// silent channel's inserts are not run), so nothing freezes or shows stale values.
struct LfoSettings
{
    int shape, rate, amount;
    int target; // the parameter it moves, -1 for none
};

LfoSettings lfoSettings(int channel, int slot)
{
    LfoSettings s{ 0, 64, 0, -1 };
    if (insertfx::isPunchChannel(static_cast<insertfx::ChannelId>(channel)))
    {
        const strPunchSlot& p = mtPunch.slot[(channel == insertfx::kPunch ? 0 : kInsertSlots) + slot];
        const bool lfoOn = p.modMode != punch::kModEnvelope && p.lfoAmount != 0;
        s = LfoSettings{ p.lfoShape, p.lfoRate, p.lfoAmount, lfoOn && p.envTarget < insertfx::kParams ? p.envTarget : -1 };
        if (lfoOn && p.envTarget == punch::kTargetWet)
            s.target = insertfx::kParams; // moves the wet: drawn as on, no parameter to show
    }
    else if (channel < kInsertChannels)
    {
        const strInsertSlot& p = mtInsertSlots[channel][slot];
        s = LfoSettings{ p.lfoShape, p.lfoRate, p.lfoAmount, p.lfoTo > 0 && p.lfoAmount != 0 ? p.lfoTo - 1 : -1 };
    }
    return s;
}

lfo::Run realLfo(int channel, int slot)
{
    if (insertfx::isPunchChannel(static_cast<insertfx::ChannelId>(channel)))
        return punch::lfoState((channel == insertfx::kPunch ? 0 : insertfx::kSlots) + slot);
    return insertfx::channel(static_cast<insertfx::ChannelId>(channel)).lfo[slot];
}

struct Follower
{
    int channel, slot;
    bool valid;
    lfo::Run run, lastReal;
    uint32_t seed;
};

void follow(Follower& f, int channel, int slot)
{
    if (!f.valid || f.channel != channel || f.slot != slot)
    {
        f.channel = channel;
        f.slot = slot;
        f.run = realLfo(channel, slot);
        f.lastReal = f.run;
        f.valid = true;
    }
}

// How far (in cycles) the follower's LFO moves this frame; snap: the audio's ran, so the follower
// takes its state once it has drawn its way there.
float followCycles(Follower& f, const LfoSettings& set, uint32_t dtMs, bool& snap)
{
    const lfo::Run real = realLfo(f.channel, f.slot);
    snap = real.phase != f.lastReal.phase || real.to != f.lastReal.to;
    f.lastReal = real;
    const float expected = lfo::hz(set.rate) * dtMs * 0.001f;
    if (!snap)
        return expected;
    float cycles = real.phase - f.run.phase;
    if (cycles < 0.0f)
        cycles += 1.0f;
    return cycles > 3.0f * expected + 0.1f ? 0.0f : cycles; // restarted (a punch-in's press): no jump
}

Follower windowLfo;

// The scope, upright: time runs down the bar (the newest at the top), the value across it (up = right).
// A fixed time scale (a row every kScopeRowMs, kScopeH rows), whatever the rate. Each row is the
// range the LFO went through in its time, so a fast LFO fills a band instead of drawing a slow wave
// that is not there.
constexpr uint32_t kScopeRowMs = 20; // 96 rows: 1.9 s
constexpr int kScopeSubsteps = 12;
strAnimView scopeView;
hControl scopeControl = -1;
int scopeChannel = 0, scopeSlot = 0;
Follower scopeLfo;
uint32_t scopeTimeMs = 0;

void pushRow(float lo, float hi)
{
    for (int y = kScopeH - 1; y > 0; y--)
    {
        scopeLo[y] = scopeLo[y - 1];
        scopeHi[y] = scopeHi[y - 1];
    }
    scopeLo[0] = lo;
    scopeHi[0] = hi;
}

void stepScope(uint32_t dtMs)
{
    const LfoSettings set = lfoSettings(scopeChannel, scopeSlot);
    follow(scopeLfo, scopeChannel, scopeSlot);
    bool snap;
    const float cycles = followCycles(scopeLfo, set, dtMs, snap);
    scopeTimeMs += dtMs;
    const int rows = static_cast<int>(scopeTimeMs / kScopeRowMs);
    scopeTimeMs -= rows * kScopeRowMs;
    const float scale = set.amount / 100.0f;
    if (rows == 0)
    {
        lfo::advance(scopeLfo.run, cycles, scopeLfo.seed);
    }
    else
    {
        const float step = cycles / rows / kScopeSubsteps;
        for (int c = 0; c < rows; c++)
        {
            float lo = lfo::value(scopeLfo.run, set.shape), hi = lo;
            for (int k = 0; k < kScopeSubsteps; k++)
            {
                lfo::advance(scopeLfo.run, step, scopeLfo.seed);
                const float v = lfo::value(scopeLfo.run, set.shape);
                lo = v < lo ? v : lo;
                hi = v > hi ? v : hi;
            }
            if (scale >= 0.0f)
                pushRow(lo * scale, hi * scale);
            else
                pushRow(hi * scale, lo * scale);
        }
    }
    if (snap)
        scopeLfo.run = scopeLfo.lastReal; // in step with the audio again

    // draw: a dotted centre line, each row's range joined to the one before, a dithered fill to the
    // centre; dim while the LFO moves nothing
    const bool on = set.target >= 0;
    const uint8_t trace = anim::pal(on ? anim::kGreen : anim::kDarkGrey);
    const uint8_t fill = anim::pal(on ? anim::kDarkGreen : anim::kNavy);
    const uint8_t centre = anim::pal(anim::kNavy);
    std::memset(scopePx, 0, sizeof(scopePx));
    constexpr int mid = kScopeW / 2;
    constexpr float half = kScopeW / 2 - 3;
    for (int y = 0; y < kScopeH; y += 2)
        scopePx[y * kScopeW + mid] = centre;
    int prev = mid + static_cast<int>((scopeLo[0] + scopeHi[0]) * 0.5f * half);
    for (int y = 0; y < kScopeH; y++)
    {
        uint8_t* row = &scopePx[y * kScopeW];
        int a = mid + static_cast<int>(scopeLo[y] * half);
        int b = mid + static_cast<int>(scopeHi[y] * half);
        const int centreOf = (a + b) / 2;
        for (int f = centreOf < mid ? centreOf : mid; f <= (centreOf > mid ? centreOf : mid); f++)
        {
            if (anim::ditherOn(f, y, 6))
                row[f] = fill;
        }
        a = prev < a ? prev : a;
        b = prev > b ? prev : b;
        for (int t = a; t <= b; t++)
            row[t] = trace;
        prev = centreOf;
    }
}

void showFull(bool show)
{
    if (fullControl < 0 || show == fullShown)
        return;
    fullShown = show;
    if (show)
        display.setControlShow(fullControl);
    else
        display.setControlHide(fullControl);
    display.refreshControl(fullControl);
    display.synchronizeRefresh();
}

// Fills in for a punch slot (0..5) or an insert channel's slot.
void describe(anim::Input& in, int channel, int slot, uint32_t ms)
{
    const insertfx::Channel& ch = insertfx::channel(static_cast<insertfx::ChannelId>(channel));
    const insertfx::Slot& fx = ch.slot[slot];
    const insertfx::Type type = fx.type < insertfx::kTypeCount ? fx.type : insertfx::kOff;
    const insertfx::Desc& d = insertfx::describe(type);
    in.type = type;
    in.name = d.name;
    for (int i = 0; i < 16; i++)
    {
        in.p[i] = 0.0f;
        if (i < d.count && d.p[i].max > d.p[i].min)
        {
            const int v = fx.params[i] < d.p[i].min ? d.p[i].min : fx.params[i] > d.p[i].max ? d.p[i].max : fx.params[i];
            in.p[i] = static_cast<float>(v - d.p[i].min) / (d.p[i].max - d.p[i].min);
        }
    }

    const bool punchRow = insertfx::isPunchChannel(static_cast<insertfx::ChannelId>(channel));
    const int punchSlot = punchRow ? (channel == insertfx::kPunch ? 0 : insertfx::kSlots) + slot : -1;
    in.punch = punchRow;
    if (punchRow)
    {
        const punch::Status st = punch::status(punchSlot);
        in.held = st.held;
        in.amount = st.amount;
        in.macro = st.macro > 0 ? st.macro / 100.0f : -1.0f;
        // while it is in: the parameters as the audio ran them (macro, envelope and LFO applied)
        int16_t live[insertfx::kParams];
        if (punch::liveParams(punchSlot, live))
        {
            for (int i = 0; i < d.count && i < 16; i++)
            {
                if (d.p[i].max > d.p[i].min)
                {
                    const int v = live[i] < d.p[i].min ? d.p[i].min : live[i] > d.p[i].max ? d.p[i].max : live[i];
                    in.p[i] = static_cast<float>(v - d.p[i].min) / (d.p[i].max - d.p[i].min);
                }
            }
        }
        const float peak = punch::takeBusLevel();
        busLevel = peak > busLevel * 0.85f ? peak : busLevel * 0.85f;
        in.level = busLevel > 1.0f ? 1.0f : busLevel;
    }
    else
    {
        // the LFO's parameter where it is now (as the audio has it while the channel runs)
        const LfoSettings set = lfoSettings(channel, slot);
        if (set.target >= 0 && set.target < d.count && d.p[set.target].max > d.p[set.target].min)
        {
            const insertfx::ParamDesc& p = d.p[set.target];
            const float moved = fx.params[set.target] + lfo::value(windowLfo.run, set.shape) * set.amount * 0.005f * (p.max - p.min);
            const float v = moved < p.min ? p.min : moved > p.max ? p.max : moved;
            in.p[set.target] = (v - p.min) / (p.max - p.min);
        }
        in.held = true;
        in.amount = 1.0f;
        in.macro = -1.0f;
        in.level = windowLevel;
        // CE-CC 1.1.55: the macro (the pattern's Macro fx) where it holds its parameter; an insert
        // Asplode is pressed while it is up
        const insertfx::Channel& ch = insertfx::channel(static_cast<insertfx::ChannelId>(channel));
        const int macro = slot >= 0 && slot < insertfx::kSlots ? ch.macro[slot][0] : -1; // macro A
        if (macro >= 0)
        {
            for (int m = 0; m < insertfx::kMacros; m++)
            {
                const int v = ch.macro[slot][m];
                for (int dd = 0; dd < insertfx::kMacroDests && v > 0; dd++)
                {
                    const uint8_t mt = ch.macroTo[slot][m][dd];
                    if (mt < d.count && d.p[mt].max > d.p[mt].min)
                    {
                        const float moved = in.p[mt] + ch.macroAmt[slot][m][dd] * v * 0.0001f;
                        in.p[mt] = moved < 0.0f ? 0.0f : moved > 1.0f ? 1.0f : moved;
                    }
                }
            }
            in.macro = macro / 100.0f;
        }
        if (type == insertfx::kAsplode || type == insertfx::kAsplode2)
            in.held = macro > 0;
    }

    const int key = channel * 8 + slot;
    if (key != shownKey || in.held != shownHeld)
    {
        shownKey = key;
        shownHeld = in.held;
        changedMs = ms;
    }
    in.since = (ms - changedMs) * 0.001f;
    in.t = ms * 0.001f;
}
} // namespace

void init()
{
    anim::reset(state);
    canvas.clear(0);
    windowView = strAnimView{ kRamAddress, anim::kW, anim::kH, 4, false };
    scopeView = strAnimView{ kScopeAddress, kScopeW, kScopeH, 2, false };
    std::memset(scopeLo, 0, sizeof(scopeLo));
    std::memset(scopeHi, 0, sizeof(scopeHi));
    scopeLfo.valid = false;
    scopeLfo.seed = 0x1234567u;
    windowLfo.valid = false;
    windowLfo.seed = 0x7654321u;
    fullView = strAnimView{ kRamAddress, anim::kW, anim::kH, 8, true };

    strControlProperties prop;
    prop.x = 0;
    prop.y = 0;
    prop.w = 800;
    prop.h = 480;
    prop.style = 0;
    prop.data = &fullView;
    fullControl = display.createControl<cAnimView>(&prop);
    if (fullControl >= 0)
        display.setControlHide(fullControl);
    started = true;
}

strAnimView* windowData()
{
    return &windowView;
}

void setWindow(hControl control, int channel, int slot)
{
    windowControl = control;
    windowChannel = channel;
    windowSlot = slot;
}

strAnimView* scopeData()
{
    return &scopeView;
}

void setScope(hControl control, int channel, int slot)
{
    if (control != scopeControl || channel != scopeChannel || slot != scopeSlot)
    {
        std::memset(scopeLo, 0, sizeof(scopeLo)); // a fresh trace for another slot
        std::memset(scopeHi, 0, sizeof(scopeHi));
    }
    scopeControl = control;
    scopeChannel = channel;
    scopeSlot = slot;
}

void setWindowLevel(float level)
{
    windowLevel = level < 0.0f ? 0.0f : level > 1.0f ? 1.0f : level;
}

void update(uint32_t ms)
{
    if (!started)
        return;

    // full screen while a slot is held by hand; gone as soon as it is let go (its release, if any,
    // carries on in the window)
    fullSlot = punch::handSlot();
    showFull(fullSlot >= 0);

    if (fullSlot < 0 && windowControl < 0 && scopeControl < 0)
        return;
    if (ms - lastFrameMs < kFrameMs)
        return;
    DisplayDriver* drv = display.getDisplayDriver();
    if (drv == nullptr || !drv->isDisplayListWriteDone())
        return; // the screen's list is on its way: next pass
    const uint32_t dt = ms - lastFrameMs;
    lastFrameMs = ms;

    if (scopeControl >= 0 && fullSlot < 0)
    {
        stepScope(dt > 200 ? 200 : dt);
        drv->writeDataRAMG(scopePx, sizeof(scopePx), kScopeAddress);
    }
    if (fullSlot < 0 && windowControl < 0)
        return;
    if (fullSlot < 0 && !insertfx::isPunchChannel(static_cast<insertfx::ChannelId>(windowChannel)))
    {
        // the insert slot's LFO, for its parameter in the animation
        const LfoSettings set = lfoSettings(windowChannel, windowSlot);
        follow(windowLfo, windowChannel, windowSlot);
        bool snap;
        lfo::advance(windowLfo.run, followCycles(windowLfo, set, dt > 200 ? 200 : dt, snap), windowLfo.seed);
        if (snap)
            windowLfo.run = windowLfo.lastReal;
    }

    anim::Input in;
    in.big = fullSlot >= 0;
    if (fullSlot >= 0)
        describe(in, fullSlot < insertfx::kSlots ? insertfx::kPunch : insertfx::kPunch2, fullSlot % insertfx::kSlots, ms);
    else
        describe(in, windowChannel, windowSlot, ms);
    anim::render(canvas, state, in);
    drv->writeDataRAMG(canvas.px, sizeof(canvas.px), kRamAddress);
}

} // namespace animPlayer
