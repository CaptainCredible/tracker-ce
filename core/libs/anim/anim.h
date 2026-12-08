#ifndef LIBS_ANIM_ANIM_H_
#define LIBS_ANIM_ANIM_H_

// CE-CC: the effects' animations. Each frame is drawn in software into a small canvas, kW x kH
// pixels of one byte each (RGB332, which the FT812 shows as it is), and the display chip scales it
// up with nearest-neighbour sampling: 4x in the Inserts page's window, 8x full screen. The chunky
// 8-bit look costs nothing: the scaling is the chip's, and the frame is only 4.6 KB to draw and send.
//
// Animations are code (animEffects.cpp: one function per effect or family, drawing with the Canvas
// below) and may use sprites made from PNGs (tools/png_to_sprite.py, sprites.h). They react to the
// effect's parameters, to the punch-in's state and to the input's level.
//
// No dependencies, so the same code runs in the simulator on a computer (tools/animsim).

#include <cstdint>

namespace anim
{

constexpr int kW = 96;
constexpr int kH = 48;
constexpr int kFps = 25;

// RGB332: rrrgggbb.
constexpr uint8_t rgb(int r, int g, int b)
{
    return static_cast<uint8_t>((r & 0xE0) | ((g & 0xE0) >> 3) | ((b & 0xC0) >> 6));
}

// The palette (a classic 16-colour set, as near as RGB332 gets).
enum Colour : uint8_t
{
    kBlack,
    kNavy,
    kPurple,
    kDarkGreen,
    kBrown,
    kDarkGrey,
    kLightGrey,
    kWhite,
    kRed,
    kOrange,
    kYellow,
    kGreen,
    kBlue,
    kLavender,
    kPink,
    kPeach,
    kColours
};
extern const uint8_t kPalette[kColours];
inline uint8_t pal(int colour)
{
    return kPalette[colour & 15];
}
// A darker colour of the palette (for fades and trails): kBlack stays.
uint8_t darker(int colour);

// A sprite: palette indexes, row by row; kClear is see-through.
constexpr uint8_t kClear = 0xFF;
struct Sprite
{
    uint8_t w, h;
    const uint8_t* px;
};

struct Canvas
{
    uint8_t px[kW * kH]; // RGB332, row by row

    void clear(uint8_t c);
    void set(int x, int y, uint8_t c)
    {
        if (static_cast<unsigned>(x) < static_cast<unsigned>(kW) && static_cast<unsigned>(y) < static_cast<unsigned>(kH))
            px[y * kW + x] = c;
    }
    uint8_t get(int x, int y) const
    {
        return static_cast<unsigned>(x) < static_cast<unsigned>(kW) && static_cast<unsigned>(y) < static_cast<unsigned>(kH)
                 ? px[y * kW + x]
                 : 0;
    }
    void fill(int x, int y, int w, int h, uint8_t c);
    void frame(int x, int y, int w, int h, uint8_t c);
    void line(int x0, int y0, int x1, int y1, uint8_t c);
    void circle(int cx, int cy, int r, uint8_t c);
    void disc(int cx, int cy, int r, uint8_t c);
    // level 0..16 of the pixels, in an ordered 4x4 pattern
    void dither(int x, int y, int w, int h, uint8_t c, int level);
    void sprite(const Sprite& s, int x, int y, bool flipX = false, int tint = -1);
    // 3x5 capitals, digits and a few signs, one pixel apart; returns the width drawn.
    int text(const char* s, int x, int y, uint8_t c, int scale = 1);
    static int textWidth(const char* s, int scale = 1);
};

// True when pixel (x, y) is lit at level 0..16 of the ordered 4x4 pattern.
bool ditherOn(int x, int y, int level);

// What an animation draws from. Parameters are 0..1 of their ranges (a list's entries evenly).
struct Input
{
    int type;      // insertfx::Type
    float t;       // seconds, always running
    float since;   // seconds since the press while held, since the release otherwise
    bool held;     // a punch-in that is triggered now (an insert channel: always)
    bool punch;    // a punch-in slot (else an insert, always in)
    float amount;  // 0..1: how far the effect is in now
    float macro;   // 0..1, the trigger's macro value; below 0 for none
    float level;   // 0..1: the input's level
    float p[16];   // the effect's parameters
    bool big;      // full screen: room for its name
    const char* name;
};

// One view's memory: particles, phases and the like. Plain data (no initialisers), reset() it.
struct State
{
    uint32_t seed;
    int type;
    bool started;
    bool wasHeld;
    float clock;   // free-running phase helpers
    float f[256];
    int16_t i[32];
};

void reset(State& s);
uint32_t random(State& s);
float frand(State& s); // 0..1

// One frame of in.type's animation (it may build on the canvas's last frame).
void render(Canvas& c, State& s, const Input& in);

} // namespace anim

#endif // LIBS_ANIM_ANIM_H_
