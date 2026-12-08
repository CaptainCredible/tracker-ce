#ifndef INTERFACE_CORE_ANIMPLAYER_H_
#define INTERFACE_CORE_ANIMPLAYER_H_

// CE-CC: plays the effects' animations (libs/anim) on the screen, from the main loop.
// - The Inserts page's window: the selected slot's effect, 4x (setWindow).
// - Full screen, 8x: while a punch-in is held by hand (perform, Shift+FX1/FX2 or the preview),
//   gone as soon as it is let go. Not for the pattern's punch fx (they would hide the pattern).
// Each frame (kFps a second) is drawn in software and its 4.6 KB written into the display chip's
// memory; the controls showing it are not refreshed for that, so the screen's lists stay as they
// are. Nothing of this runs in the audio interrupt.

#include <cstdint>

#include "animViewControl.h"
#include "displayStructs.h"

namespace animPlayer
{

// Once, at the start of the run mode, before the modules' controls: creates the full screen view.
void init();

// The data for a window control (cAnimView, 4x).
strAnimView* windowData();

// The Inserts page: control shows the animation of channel's slot (insertfx::ChannelId); -1 stops.
void setWindow(hControl control, int channel, int slot);
// The Inserts page's meter for the window's channel (0..1).
void setWindowLevel(float level);

// The Inserts page's LFO scope (in LFO WAVE's place): the data for its control (cAnimView, 2x,
// kScopeW x kScopeH), and which slot it follows (insertfx::ChannelId); control -1 stops it.
constexpr int kScopeW = 48;
constexpr int kScopeH = 96;
strAnimView* scopeData();
void setScope(hControl control, int channel, int slot);

// From the main loop.
void update(uint32_t ms);

} // namespace animPlayer

#endif // INTERFACE_CORE_ANIMPLAYER_H_
