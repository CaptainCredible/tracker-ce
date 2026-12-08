// CE-CC: the animation simulator's way into core/libs/anim (built as a shared library by
// animsim.py, which calls these through ctypes).

#include <cstring>

#include "anim.h"

namespace
{
anim::Canvas canvas;
anim::State state;
bool ready = false;
} // namespace

extern "C" {

int anim_w()
{
    return anim::kW;
}

int anim_h()
{
    return anim::kH;
}

void anim_reset()
{
    anim::reset(state);
    canvas.clear(0);
    ready = true;
}

// One frame into out (kW * kH bytes of RGB332).
void anim_frame(int type, float t, float since, int held, int punch, float amount, float macro, float level,
                const float* params, int big, const char* name, unsigned char* out)
{
    if (!ready)
        anim_reset();
    anim::Input in;
    in.type = type;
    in.t = t;
    in.since = since;
    in.held = held != 0;
    in.punch = punch != 0;
    in.amount = amount;
    in.macro = macro;
    in.level = level;
    std::memcpy(in.p, params, sizeof(in.p));
    in.big = big != 0;
    in.name = name;
    anim::render(canvas, state, in);
    std::memcpy(out, canvas.px, sizeof(canvas.px));
}
}
