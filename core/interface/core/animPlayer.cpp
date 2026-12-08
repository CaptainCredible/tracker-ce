#include "animPlayer.h"

#include <cr_section_macros.h>

#include "anim/anim.h"
#include "display.h"
#include "fx/insertChannels.h"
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
constexpr uint32_t kFrameMs = 1000 / anim::kFps;

// Plain data (no initialisers) in EXTERNAL_RAM: nothing runs before main() (see mtStructs.h).
__NOINIT(EXTERNAL_RAM) anim::Canvas canvas;
__NOINIT(EXTERNAL_RAM) anim::State state;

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
        // the macro's parameter where the trigger put it
        const uint8_t target = mtPunch.slot[punchSlot].macroTarget;
        if (st.macro > 0 && target < d.count)
            in.p[target] = st.macro / 100.0f;
        const float peak = punch::takeBusLevel();
        busLevel = peak > busLevel * 0.85f ? peak : busLevel * 0.85f;
        in.level = busLevel > 1.0f ? 1.0f : busLevel;
    }
    else
    {
        in.held = true;
        in.amount = 1.0f;
        in.macro = -1.0f;
        in.level = windowLevel;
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

void setWindowLevel(float level)
{
    windowLevel = level < 0.0f ? 0.0f : level > 1.0f ? 1.0f : level;
}

void update(uint32_t ms)
{
    if (!started)
        return;

    // full screen while a slot is held by hand, until it has faded out
    const int hand = punch::handSlot();
    if (hand >= 0)
        fullSlot = hand;
    else if (fullSlot >= 0 && !punch::status(fullSlot).in)
        fullSlot = -1;
    showFull(fullSlot >= 0);

    if (fullSlot < 0 && windowControl < 0)
        return;
    if (ms - lastFrameMs < kFrameMs)
        return;
    DisplayDriver* drv = display.getDisplayDriver();
    if (drv == nullptr || !drv->isDisplayListWriteDone())
        return; // the screen's list is on its way: next pass
    lastFrameMs = ms;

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
