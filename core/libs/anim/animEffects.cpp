// CE-CC: the effects' animations (anim.h). One function per effect or family of effects, each
// drawing a whole frame of the 96 x 48 canvas. Tune them in the simulator (tools/animsim), which
// rebuilds this file as you save it.

#include <cr_section_macros.h>
#include <cmath>
#include <initializer_list>

#include "anim.h"
#include "sprites.h"

namespace anim
{
namespace
{
// Same numbers as insertfx::Type (append only there, so here too).
enum Effect
{
    kOff,
    kEq3,
    kPeq,
    kComp,
    kLimit,
    kGlue,
    kFet,
    kOverdrive,
    kDigital,
    kCrush,
    kTape,
    kTube,
    kTransformer,
    kConsole,
    kFlanger,
    kPhaser,
    kChorus,
    kSoftClip,
    kSaturate,
    kDiode,
    kExciter,
    kReverb,
    kCassette,
    kAsplode,
    kTapeStop,
    kGrey,
    kFilter,
    kComb,
    kAsplode2,
    kTwinBand,
    kScSend,
    kVocoder,
    kNoiseRect,
    kDisperser,
    kGate,
    kShifter,
    kSpeechChip,
    kSmear,
    kWaveFilter,
    kRingMod,
    kNoiseGate,
    kLoopr,
};

constexpr float kTwoPi = 6.2831853f;

// State.f: particles from 0 (kParticles of 5: x, y, vx, vy, life), misc from kMisc
constexpr int kParticles = 40;
constexpr int kMisc = 200;
constexpr int kLastT = 255; // the last frame's time, for dt

float clamp01(float v)
{
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

// sine of a phase in turns, from a table (cheap)
float sn(float turns)
{
    __BSS(SRAM_OC) static float table[256]; // CE-CC 1.1.106: out of DTCM
    static bool made = false;
    if (!made)
    {
        for (int i = 0; i < 256; i++)
            table[i] = std::sin(kTwoPi * i / 256.0f);
        made = true;
    }
    const float x = (turns - std::floor(turns)) * 256.0f;
    const int i = static_cast<int>(x);
    const float f = x - i;
    return table[i & 255] + f * (table[(i + 1) & 255] - table[i & 255]);
}

uint32_t hash(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

// RGB332 to a grey of the palette
uint8_t grey332(uint8_t v)
{
    const int r = (v >> 5) & 7, g = (v >> 2) & 7, b = v & 3;
    const int lum = r * 2 + g * 3 + b * 2; // 0..41
    return lum < 6 ? pal(kBlack) : lum < 16 ? pal(kDarkGrey) : lum < 30 ? pal(kLightGrey) : pal(kWhite);
}

float stepDt(State& s, const Input& in)
{
    float dt = in.t - s.f[kLastT];
    s.f[kLastT] = in.t;
    return dt < 0.0f ? 0.0f : dt > 0.1f ? 0.1f : dt;
}

void stars(Canvas& c, const Input& in, int count, float bright)
{
    for (int i = 0; i < count; i++)
    {
        const uint32_t h = hash(static_cast<uint32_t>(i) * 7919u + 13u);
        const int x = h % kW, y = (h >> 8) % kH;
        const float tw = 0.5f + 0.5f * sn(in.t * (0.3f + (h >> 20 & 7) * 0.1f) + (h & 255) / 256.0f);
        if (tw * bright > 0.7f)
            c.set(x, y, pal(kWhite));
        else if (tw * bright > 0.35f)
            c.set(x, y, pal(kDarkGrey));
    }
}

// --------------------------------------------------------------------------------------------
// Particles

void spawnBurst(State& s, float x, float y, float speed)
{
    for (int i = 0; i < kParticles; i++)
    {
        float* p = &s.f[i * 5];
        const float a = frand(s) * kTwoPi;
        const float v = speed * (0.3f + 0.7f * frand(s));
        p[0] = x;
        p[1] = y;
        p[2] = std::cos(a) * v;
        p[3] = std::sin(a) * v * 0.7f - speed * 0.2f;
        p[4] = 0.6f + 0.4f * frand(s);
    }
}

void runParticles(Canvas& c, State& s, float dt, float gravity)
{
    for (int i = 0; i < kParticles; i++)
    {
        float* p = &s.f[i * 5];
        if (p[4] <= 0.0f)
            continue;
        p[0] += p[2] * dt;
        p[1] += p[3] * dt;
        p[3] += gravity * dt;
        p[4] -= dt * 0.7f;
        const int frame = p[4] > 0.75f ? 0 : p[4] > 0.5f ? 1 : p[4] > 0.25f ? 2 : 3;
        if (i % 3 == 0)
            c.sprite(kSpriteSpark[frame], static_cast<int>(p[0]) - 2, static_cast<int>(p[1]) - 2);
        else
            c.set(static_cast<int>(p[0]), static_cast<int>(p[1]),
                  pal(frame == 0 ? kYellow : frame == 1 ? kOrange : frame == 2 ? kRed : kDarkGrey));
    }
}

// --------------------------------------------------------------------------------------------
// Effects

void drawOff(Canvas& c, State& s, const Input& in)
{
    c.clear(pal(kBlack));
    for (int i = 0; i < 40; i++)
    {
        const int x = random(s) % kW, y = random(s) % kH;
        c.set(x, y, pal(i & 1 ? kNavy : kDarkGrey));
    }
    const char* t = "NO FX";
    c.text(t, (kW - Canvas::textWidth(t)) / 2, kH / 2 - 3, pal(kDarkGrey));
    (void)in;
}

// Asplode's picture, centred at cy and scaled: a bomb waits; the press blows it up, and rings pulse
// out at the loop's rate (loopSec), the right channel's ring further out (Spread); Pitch below the
// middle plays backwards: the rings fall inwards. s.f[kMisc] is its flash.
void drawAsplodeBurst(Canvas& c, State& s, const Input& in, float dt, int cy, float scale, float loopSec)
{
    const int cx = kW / 2;
    if (in.held && !s.wasHeld)
    {
        spawnBurst(s, cx, cy, 55.0f * scale);
        s.f[kMisc] = 1.0f; // flash
    }

    if (!in.held && s.f[kMisc] <= 0.0f)
    {
        // the bomb, its fuse sparking with the input
        const int wob = in.level > 0.3f ? (static_cast<int>(in.t * 20) & 1) : 0;
        c.sprite(kSpriteBomb, cx - 6 + wob, cy - 6);
        const int frame = static_cast<int>(in.t * 12) % 3;
        c.sprite(kSpriteSpark[frame], cx + 2 + wob, cy - 9);
    }

    if (in.held)
    {
        const float pitch = -5.0f + 10.0f * in.p[5];
        const float speed = std::exp2(std::fabs(pitch) - 5.0f);
        const float period = loopSec / (speed > 0.03f ? speed : 0.03f);
        float phase = std::fmod(in.since / period, 1.0f);
        if (pitch < 0.0f)
            phase = 1.0f - phase;
        const float maxR = (8.0f + 40.0f * clamp01(loopSec / 2.0f + 0.2f)) * scale;
        static const uint8_t kRing[] = { kWhite, kYellow, kOrange, kRed, kPurple, kNavy };
        for (int k = 0; k < 3; k++)
        {
            const float ph = std::fmod(phase + k / 3.0f, 1.0f);
            const int col = kRing[static_cast<int>(ph * 5.99f)];
            c.circle(cx, cy, static_cast<int>(ph * maxR), pal(col));
            const float spread = 1.0f + in.p[1] * 0.25f;
            c.circle(cx, cy, static_cast<int>(ph * maxR * spread), pal(k == 0 ? kPink : kPurple));
        }
        const int core = 2 + static_cast<int>((3.0f * in.level + 2.0f * (1.0f - phase)) * scale);
        c.disc(cx, cy, core, pal(kYellow));
        c.disc(cx, cy, core / 2, pal(kWhite));
    }

    runParticles(c, s, dt, 30.0f * scale);

    if (s.f[kMisc] > 0.0f)
    {
        c.dither(0, 0, kW, kH, pal(kWhite), static_cast<int>(s.f[kMisc] * 16.0f));
        s.f[kMisc] -= dt * 4.0f;
    }
}

// Asplode: the burst, full size; the loop opens from Start (Level, Time).
void drawAsplode(Canvas& c, State& s, const Input& in, float dt)
{
    c.clear(pal(kBlack));
    stars(c, in, 30, 0.6f + in.level);
    float loopSec = 0.02f;
    if (in.held)
    {
        const float levelV = 0.01f + 9.99f * in.p[0];
        const float attack = std::exp2(15.0f - 9.0f * in.p[2] - 10.0f);
        const float open = clamp01(in.since / (attack > 0.01f ? attack : 0.01f)) * levelV / 10.0f;
        const float start = 1.0f - (0.94f + 0.06f * in.p[3]); // the loop before it opens, 0..0.06 of 2 s
        loopSec = 2.0f * clamp01(start + open) + 0.02f;
    }
    drawAsplodeBurst(c, s, in, dt, kH / 2 + 2, 1.0f, loopSec);
}

// Asplode2: Asplode's burst in the top half (its rings at this pass's loop length), and below it a
// strip of tape recording from the press (the bright edge). The loop runs from the press (green) to an
// end (red) that moves out pass by pass; the playhead (white) runs round it. Drift moves the start
// along the tape. Its own state from s.f[kMisc + 10] (the burst's flash is s.f[kMisc]).
void drawAsplode2(Canvas& c, State& s, const Input& in, float dt)
{
    constexpr int kTape = kMisc + 10;
    c.clear(pal(kBlack));
    constexpr float kPxPerSec = 36.0f;
    const int y0 = 31, y1 = 43, mid = (y0 + y1) / 2;
    const float pitch = -5.0f + 10.0f * in.p[5];
    const float speed = std::exp2(std::fabs(pitch) - 5.0f);
    const float drift = in.p[6] * in.p[6];

    // passes: each one keeps the length the loop had when it began
    const float levelV = 0.01f + 9.99f * in.p[0];
    const float attack = std::exp2(15.0f - 9.0f * in.p[2] - 10.0f);
    auto lenAt = [&](float t) {
        const float env = clamp01(t / (attack > 0.01f ? attack : 0.01f)) * levelV;
        const float v = 5.0f * in.p[3] * in.p[3] + env;
        const float sec = v * 0.2f; // 10 V = 2 s
        return sec < 0.01f ? 0.01f : sec > 1.9f ? 1.9f : sec;
    };
    float pos = 0.0f;
    if (in.held)
    {
        if (!s.wasHeld)
        {
            s.f[kTape] = 0.0f;                 // this pass began (since)
            s.f[kTape + 1] = lenAt(0.0f);      // its length
            s.f[kTape + 2] = 0.0f;             // its start on the tape
            s.i[0] = 0;                        // passes
        }
        pos = (in.since - s.f[kTape]) * speed;
        const float maxPos = in.since - s.f[kTape + 2];
        if (pos >= s.f[kTape + 1] || pos > maxPos)
        {
            s.f[kTape] = in.since;
            s.f[kTape + 2] = drift * in.since;
            s.f[kTape + 1] = lenAt(in.since);
            s.i[0]++;
            pos = 0.0f;
        }
    }

    // the top half: Asplode's burst
    stars(c, in, 20, 0.6f + in.level);
    drawAsplodeBurst(c, s, in, dt, 13, 0.5f, in.held ? s.f[kTape + 1] : 0.02f);
    c.fill(0, 26, kW, kH - 26, pal(kBlack));
    c.fill(0, 26, kW, 1, pal(kDarkGrey));

    // world time on screen: the live edge sits at most at x = 88
    const float live = in.held ? in.since : in.t;
    const float view0 = live * kPxPerSec > 88.0f ? live - 88.0f / kPxPerSec : 0.0f;
    auto xOf = [&](float sec) { return 4 + static_cast<int>((sec - view0) * kPxPerSec); };

    // the recorded material
    const float anchor = in.held ? in.t - in.since : 0.0f; // so the bars stay put
    for (int x = 4; x < kW - 4; x++)
    {
        const float sec = view0 + (x - 4) / kPxPerSec;
        if (sec > live)
            break;
        const uint32_t h = hash(static_cast<uint32_t>((anchor + sec) * kPxPerSec));
        const int amp = 1 + static_cast<int>((h % 6) * (0.35f + in.level));
        c.line(x, mid - amp, x, mid + amp, pal(in.held ? kBlue : kNavy));
    }
    c.fill(4, y0 - 1, kW - 8, 1, pal(kDarkGrey));
    c.fill(4, y1 + 1, kW - 8, 1, pal(kDarkGrey));
    const int edge = xOf(live);
    c.fill(edge, y0, 1, y1 - y0 + 1, pal(kWhite));

    if (!in.held)
    {
        c.text("REC", kW - 16, 28 - 0, pal((static_cast<int>(in.t * 2) & 1) ? kRed : kDarkGrey));
        return;
    }

    const float start = s.f[kTape + 2];
    const float end = start + s.f[kTape + 1];
    const int xs = xOf(start), xe = xOf(end);
    c.dither(xs, y0, (xe < edge ? xe : edge) - xs, y1 - y0 + 1, pal(kDarkGreen), 6);
    c.fill(xs, y0 - 3, 1, y1 - y0 + 7, pal(kGreen));
    c.fill(xe, y0 - 3, 1, y1 - y0 + 7, pal(kRed));
    const float ph = pitch < 0.0f ? end - pos : start + pos;
    const int xp = xOf(ph);
    c.fill(xp, y0 - 2, 1, y1 - y0 + 5, pal(kWhite));
    c.fill(xp - 1, y0 - 3, 3, 1, pal(kWhite));
    if (s.i[0] > 0 && pos * kPxPerSec < 2.0f)
        c.frame(xs, y0 - 1, xe - xs + 1, y1 - y0 + 3, pal(kYellow)); // a pass begins
    char buf[8] = { 'X', 0, 0, 0 };
    int n = s.i[0] + 1;
    buf[1] = static_cast<char>('0' + (n / 10) % 10);
    buf[2] = static_cast<char>('0' + n % 10);
    c.text(buf, kW - 15, 28, pal(kLightGrey));
}

// Tape stop: two reels slowing to a standstill as the stop's curve says; released with Spin-up
// they start again.
void drawTapeStop(Canvas& c, State& s, const Input& in, float dt)
{
    c.clear(pal(kBlack));
    const float stopSec = 0.05f * std::exp2(in.p[0] * 5.9069f);
    const float curve = std::exp2((in.p[1] - 0.5f) * 2.0f * 1.585f);
    const float spinSec = in.p[2] <= 0.0f ? 0.0f : 0.05f * std::exp2(in.p[2] * 5.3219f);
    float speed = 1.0f;
    if (in.held)
    {
        const float x = in.since / stopSec;
        speed = x >= 1.0f ? 0.0f : std::pow(1.0f - x, curve);
    }
    else if (in.punch && spinSec > 0.0f && in.since < spinSec && s.f[kMisc + 1] > 0.0f)
    {
        speed = in.since / spinSec;
    }
    s.f[kMisc + 1] = in.held ? 1.0f : (in.since > spinSec ? 0.0f : s.f[kMisc + 1]);
    s.f[kMisc] += speed * dt * 1.4f; // reel turns

    const bool quiet = speed < 0.12f;
    const int body = quiet ? kDarkGrey : kLightGrey;
    const int reels[2][2] = { { 26, 20 }, { 70, 20 } };
    for (int r = 0; r < 2; r++)
    {
        const int x = reels[r][0], y = reels[r][1];
        c.disc(x, y, r == 0 ? 13 : 10, pal(kBrown)); // tape pack
        c.circle(x, y, 15, pal(body));
        for (int k = 0; k < 3; k++)
        {
            const float a = s.f[kMisc] + k / 3.0f;
            c.line(x, y, x + static_cast<int>(sn(a) * 12.0f), y + static_cast<int>(sn(a + 0.25f) * 12.0f), pal(body));
        }
        c.disc(x, y, 3, pal(quiet ? kDarkGrey : kWhite));
        c.disc(x, y, 1, pal(kBlack));
    }
    c.line(26, 33, 44, 40, pal(kBrown));
    c.line(70, 30, 52, 40, pal(kBrown));
    c.fill(44, 40, 9, 3, pal(kLightGrey)); // the head
    // speed meter
    c.fill(8, kH - 3, 80, 1, pal(kNavy));
    c.fill(8, kH - 3, static_cast<int>(80 * speed), 1, pal(quiet ? kRed : kGreen));
    if (in.held && speed <= 0.0f && (static_cast<int>(in.t * 3) & 1))
        c.text("STOP", kW - 2 - Canvas::textWidth("STOP"), 2, pal(kRed));
}

// Grey: a colourful scene narrows, washes out in echoes and loses its colour as Amount rises.
void greyScene(Canvas& c, const Input& in, float narrow, int dx, float lag, int darken)
{
    auto col = [&](int colour) {
        for (int k = 0; k < darken; k++)
            colour = darker(colour);
        return pal(colour);
    };
    static const uint8_t kBars[] = { kRed, kOrange, kYellow, kGreen, kBlue, kLavender, kPink };
    const float t = in.t - lag;
    for (int b = 0; b < 7; b++)
    {
        const float cx = kW / 2 + (b - 3) * 11.0f * narrow + dx;
        const int h = 6 + static_cast<int>((10.0f + 10.0f * in.level) * (0.6f + 0.4f * sn(t * 0.7f + b * 0.13f)));
        c.fill(static_cast<int>(cx) - 3, kH - 4 - h, static_cast<int>(7 * narrow), h, col(kBars[b]));
    }
    const int sx = kW / 2 + dx, sy = 12 + static_cast<int>(2.0f * sn(t * 0.3f));
    c.disc(sx, sy, 7, col(kYellow));
    c.disc(sx, sy, 4, col(kWhite));
}

void drawGrey(Canvas& c, State& s, const Input& in, float dt)
{
    (void)dt;
    (void)s;
    c.clear(pal(kBlack));
    const float g = clamp01(in.p[0] * in.amount);
    const float narrow = 1.0f - 0.6f * in.p[3] * g;
    // echoes: earlier and further along, darker each time (Time spaces them, Feedback adds more)
    const int echoes = static_cast<int>(in.p[2] * g * 3.99f);
    const int step = 3 + static_cast<int>(in.p[1] * 4.0f);
    for (int k = echoes; k >= 1; k--)
        greyScene(c, in, narrow, k * step, k * 0.25f, k);
    // the direct sound, fading with Fade
    greyScene(c, in, narrow, 0, 0.0f, static_cast<int>(in.p[4] * g * 2.5f));
    // colour drains away
    const int level = static_cast<int>(g * 16.0f);
    for (int y = 0; y < kH; y++)
        for (int x = 0; x < kW; x++)
            if (ditherOn(x, y, level))
                c.px[y * kW + x] = grey332(c.px[y * kW + x]);
}

// Filter: the wave before (dim) and after (bright), and the response with its cutoff and peak.
void drawFilter(Canvas& c, State& s, const Input& in, float dt)
{
    (void)s;
    (void)dt;
    c.clear(pal(kBlack));
    const int mode = in.p[0] < 0.25f ? 0 : in.p[0] < 0.75f ? 1 : 2;
    const float cutoff = in.p[3];
    const float reso = in.p[4];
    const float drive = in.p[5];
    // a state-variable filter run along the wave
    const float f = 0.03f + 0.9f * cutoff * cutoff;
    const float q = 1.0f - 0.92f * reso;
    float low = 0.0f, band = 0.0f;
    int lastRaw = -1, lastOut = -1;
    for (int pass = 0; pass < 2; pass++)
    {
        for (int x = 0; x < kW; x++)
        {
            const float ph = in.t * 0.8f + x / 24.0f;
            float v = 2.0f * (ph - std::floor(ph)) - 1.0f; // saw
            v = 0.6f * v + 0.4f * (sn(ph * 3.0f) > 0.0f ? 1.0f : -1.0f);
            v *= 0.5f + 0.6f * in.level + drive * 0.5f;
            const float high = v - low - q * band;
            band += f * high;
            low += f * band;
            const float out = mode == 0 ? low : mode == 1 ? high : band;
            if (pass == 1)
            {
                const int yr = 13 - static_cast<int>(v * 8.0f);
                const int yo = 13 - static_cast<int>(out * 8.0f);
                if (lastRaw >= 0)
                {
                    c.line(x - 1, lastRaw, x, yr, pal(kDarkGrey));
                }
                lastRaw = yr;
                if (lastOut >= 0)
                    c.line(x - 1, lastOut, x, yo, pal(kGreen));
                lastOut = yo;
            }
        }
    }
    // the response, log frequency across
    const int base = kH - 2, top = 26;
    const float fcX = 4.0f + cutoff * 88.0f;
    int lastY = -1;
    const float slope = in.p[1] < 0.25f ? 1.0f : in.p[1] < 0.75f ? 2.0f : 4.0f;
    for (int x = 0; x < kW; x++)
    {
        const float r = std::exp2((x - fcX) / 12.0f); // f / fc
        float mag;
        if (mode == 0)
            mag = 1.0f / std::sqrt(1.0f + std::pow(r, 2.0f * slope));
        else if (mode == 1)
            mag = 1.0f / std::sqrt(1.0f + std::pow(1.0f / (r > 1e-3f ? r : 1e-3f), 2.0f * slope));
        else
            mag = 1.0f / (1.0f + std::fabs(std::log2(r > 1e-3f ? r : 1e-3f)) * slope);
        const float bump = reso * 1.2f * std::exp(-((x - fcX) * (x - fcX)) / 18.0f);
        mag = clamp01((mag + bump) / 1.6f);
        const int y = base - static_cast<int>(mag * (base - top));
        c.dither(x, y, 1, base - y + 1, pal(kNavy), 8);
        if (lastY >= 0)
            c.line(x - 1, lastY, x, y, pal(kBlue));
        lastY = y;
    }
    for (int y = top; y <= base; y += 2)
        c.set(static_cast<int>(fcX), y, pal(kYellow));
}

// Comb: the teeth of the comb's response, + on the note's harmonics, - between them.
// TwinBand: its plugin's picture. Left cutoff across, right cutoff up (both log, 20 Hz to 20 kHz):
// the rectangle spans the left band (its HP to its LP) by the right one, and leaves a fading trail.
// The four LFOs run here as in the effect (fx/insertFx.cpp), from the same parameters.
float twinLfo(int shape, float x, int seed)
{
    const float fl = std::floor(x), f = x - fl;
    if (shape == 1)
        return f < 0.5f ? 2.0f * f : 2.0f - 2.0f * f;
    if (shape == 2)
    {
        auto hash = [seed](int n) {
            uint32_t h = static_cast<uint32_t>(n) * 0x9E3779B1u ^ static_cast<uint32_t>(seed) * 0x85EBCA6Bu;
            h ^= h >> 15;
            h *= 0x2C1B3C6Du;
            h ^= h >> 12;
            return (h & 0xFFFF) / 65535.0f;
        };
        const int k = static_cast<int>(fl);
        const float a = hash(k), b = hash(k + 1);
        return a + (b - a) * (0.5f - 0.5f * std::cos(3.14159265f * f));
    }
    return 0.5f - 0.5f * std::cos(kTwoPi * f);
}

void drawTwinBand(Canvas& c, State& s, const Input& in, float dt)
{
    (void)dt;
    constexpr int kTrail = 12, kTrailAt = kMisc; // kTrail rectangles of 4 (x0, x1, y0, y1), 0..1
    const int shape = in.p[12] < 0.25f ? 0 : in.p[12] < 0.75f ? 1 : 2;
    float pos[4];
    for (int i = 0; i < 4; i++)
    {
        const float lo = in.p[2 * i], hi = in.p[2 * i + 1];
        const float hz = 0.05f * std::exp2(in.p[8 + i] * 8.6439f);
        const float x = in.t * hz + (i >= 2 ? in.p[13] : 0.0f);
        pos[i] = lo + (hi - lo) * twinLfo(shape, x, 0x1234 + i * 7919);
    }
    const float lx0 = std::fmin(pos[0], pos[1]), lx1 = std::fmax(pos[0], pos[1]);
    const float ry0 = std::fmin(pos[2], pos[3]), ry1 = std::fmax(pos[2], pos[3]);

    if (!s.started)
    {
        for (int i = 0; i < kTrail * 4; i++)
            s.f[kTrailAt + i] = -1.0f;
        s.i[0] = 0;
        s.started = true;
    }
    float* h = &s.f[kTrailAt + s.i[0] * 4];
    h[0] = lx0, h[1] = lx1, h[2] = ry0, h[3] = ry1;
    s.i[0] = static_cast<int16_t>((s.i[0] + 1) % kTrail);

    c.clear(pal(kBlack));
    // the plane: grid at 100 Hz, 1 kHz and 10 kHz, and the diagonal where both sides match
    auto px = [](float v) { return 1 + static_cast<int>(v * (kW - 3)); };
    auto py = [](float v) { return kH - 2 - static_cast<int>(v * (kH - 3)); };
    for (float g : { 0.233f, 0.566f, 0.9f })
    {
        for (int y = 0; y < kH; y += 2)
            c.set(px(g), y, pal(kNavy));
        for (int x = 0; x < kW; x += 2)
            c.set(x, py(g), pal(kNavy));
    }
    for (int x = 0; x < kW; x += 3)
        c.set(x, py(static_cast<float>(x) / (kW - 1)), pal(kNavy));

    // the trail, oldest first
    for (int n = 1; n < kTrail; n++)
    {
        const float* r = &s.f[kTrailAt + ((s.i[0] + n - 1) % kTrail) * 4];
        if (r[0] < 0.0f)
            continue;
        const int x0 = px(r[0]), x1 = px(r[1]), y0 = py(r[3]), y1 = py(r[2]);
        c.frame(x0, y0, x1 - x0 + 1, y1 - y0 + 1, pal(n > kTrail * 2 / 3 ? kLavender : kBlue));
    }
    // now: filled by the input's level, outlined, its centre marked
    const int x0 = px(lx0), x1 = px(lx1), y0 = py(ry1), y1 = py(ry0);
    c.dither(x0, y0, x1 - x0 + 1, y1 - y0 + 1, pal(kBlue), 3 + static_cast<int>(in.level * 6.0f));
    c.frame(x0, y0, x1 - x0 + 1, y1 - y0 + 1, pal(kWhite));
    c.fill((x0 + x1) / 2 - 1, (y0 + y1) / 2 - 1, 2, 2, pal(kYellow));
}

// SC Send: the channel's wave runs on to the right and drips down into its bus.
void drawScSend(Canvas& c, State& s, const Input& in, float dt)
{
    (void)s;
    (void)dt;
    c.clear(pal(kBlack));
    const int bus = in.p[0] < 0.25f ? 0 : in.p[0] < 0.75f ? 1 : 2;
    static const int kBusColour[3] = { kOrange, kGreen, kLavender };
    const int colour = kBusColour[bus];
    const float amp = 2.0f + 8.0f * in.level;
    int last = -1;
    for (int x = 0; x < kW; x++)
    {
        const int y = 12 + static_cast<int>(amp * sn(in.t * 1.5f + x / 16.0f) * sn(x / 40.0f + in.t * 0.2f));
        if (last >= 0)
            c.line(x - 1, last, x, y, pal(kLightGrey));
        last = y;
    }
    // the tap: drops falling into the bus, as many as the level sends
    const int tapX = 40;
    c.line(tapX, 14, tapX, 30, pal(darker(colour)));
    const float level = in.p[1];
    for (int d = 0; d < 4; d++)
    {
        const float ph = in.t * (1.0f + level) + d * 0.25f;
        const float f = ph - std::floor(ph);
        if (level > 0.05f)
            c.fill(tapX - 1, 15 + static_cast<int>(f * 16.0f), 2, 2, pal(colour));
    }
    c.fill(18, 32, 46, 13, pal(darker(colour)));
    c.frame(18, 32, 46, 13, pal(colour));
    const char* names[3] = { "SC1", "SC2", "SC3" };
    c.text(names[bus], 41 - Canvas::textWidth(names[bus]) / 2, 36, pal(kWhite));
    // how much it sends
    c.fill(70, 44 - static_cast<int>(level * 30.0f), 4, 1 + static_cast<int>(level * 30.0f), pal(colour));
}

// Vocoder: 16 bands. The modulator's levels in grey from the bottom, the carrier's sound in its bus's
// colour shaped by them; the formant shift slides the coloured bars across.
void drawVocoder(Canvas& c, State& s, const Input& in, float dt)
{
    (void)s;
    (void)dt;
    c.clear(pal(kBlack));
    const int bus = in.p[0] < 0.25f ? 0 : in.p[0] < 0.75f ? 1 : 2;
    static const int kBusColour[3] = { kOrange, kGreen, kLavender };
    const int colour = kBusColour[bus];
    const float shift = (in.p[3] - 0.5f) * 2.0f; // -1..1 = -12..+12 st
    const float speed = 0.6f + 2.0f * (1.0f - in.p[2]);
    for (int b = 0; b < 16; b++)
    {
        // a voice-like moving spectrum: two formants wandering, scaled by the input's level
        const float f1 = 4.0f + 3.0f * sn(in.t * 0.31f * speed);
        const float f2 = 10.0f + 3.0f * sn(in.t * 0.23f * speed + 0.3f);
        const float d1 = (b - f1) / 2.0f, d2 = (b - f2) / 2.5f;
        float v = std::exp(-d1 * d1) + 0.8f * std::exp(-d2 * d2);
        v *= 0.25f + 0.75f * in.level;
        v = clamp01(v);
        const int x = 2 + b * 6;
        const int h = static_cast<int>(v * 40.0f);
        c.fill(x, kH - 2 - h, 4, h, pal(kDarkGrey));
        // the carrier's bar, moved by the formant
        const int cx = x + static_cast<int>(shift * 6.0f);
        c.fill(cx + 1, kH - 2 - h, 2, h, pal(colour));
        if (h > 0)
            c.fill(cx, kH - 3 - h, 4, 1, pal(kWhite));
    }
    // the sibilance: specks up high
    const int specks = static_cast<int>(in.p[5] * 10.0f * in.level);
    for (int k = 0; k < specks; k++)
        c.set(70 + static_cast<int>(random(s) % 24), 2 + static_cast<int>(random(s) % 10), pal(kWhite));
}

// Noise Rect: a wave whose bottom half is clean and whose top half above THRESH breaks into noise.
void drawNoiseRect(Canvas& c, State& s, const Input& in, float dt)
{
    (void)dt;
    c.clear(pal(kBlack));
    const int mid = kH / 2 + 4;
    const float amp = 6.0f + 9.0f * (0.3f + 0.7f * in.level);
    const float thr = in.p[1] * 0.5f * amp;
    const float amount = in.p[0];
    c.fill(0, mid, kW, 1, pal(kDarkGrey));
    int last = mid;
    for (int x = 0; x < kW; x++)
    {
        const float v = amp * sn(x / 32.0f - in.t * 0.5f);
        float y = v;
        bool noisy = false;
        if (v > thr)
        {
            const float n = frand(s);
            y = thr + (v - thr) * (1.0f - amount + amount * n * 1.6f);
            noisy = amount > 0.05f;
        }
        const int py = mid - static_cast<int>(y);
        c.line(x - 1, last, x, py, pal(noisy ? (in.p[2] > 0.5f ? kWhite : kLightGrey) : kOrange));
        if (noisy && (random(s) & 3) == 0)
            c.set(x, mid - static_cast<int>(v), pal(kDarkGrey)); // where the clean wave would be
        last = py;
    }
}

// Disperser: a hit smeared into a chirp. A click travels across, its frequencies spread out behind it
// as far as STAGES says; PINCH sharpens it, SPREAD makes it sweep wider.
void drawDisperser(Canvas& c, State& s, const Input& in, float dt)
{
    (void)s;
    (void)dt;
    c.clear(pal(kBlack));
    const int mid = kH / 2;
    const float stages = in.p[0];
    const float pinch = in.p[3];
    const float head = std::fmod(in.t * 40.0f, kW + 40.0f);
    const float tail = 24.0f + 70.0f * stages; // the smear behind the click
    int last = mid;
    for (int x = 0; x < kW; x++)
    {
        const float d = head - x; // how far behind the click
        float y = 0.0f;
        int colour = kDarkGrey;
        if (d >= 0.0f && d < tail)
        {
            const float u = d / tail;
            // the chirp: high first, low later; the spread widens the sweep
            const float freq = 0.5f + (1.0f + 2.0f * in.p[2]) * (1.0f - u) * (1.0f - u);
            const float env = (1.0f - u * u) * (0.6f + 0.4f * in.level) * (0.7f + 0.3f * pinch);
            y = 20.0f * env * sn(d * freq * 0.25f);
            colour = u < 0.3f ? kWhite : u < 0.6f ? kLavender : kPurple;
        }
        const int py = mid - static_cast<int>(y);
        c.line(x - 1, last, x, py, pal(colour));
        last = py;
    }
    if (head < kW)
        c.fill(static_cast<int>(head), mid - 12, 1, 24, pal(kYellow));
}

// Gater: the pattern's steps in a row, lit as the cursor passes (at 120 BPM: the animation does
// not know the song's position). The right side's row is below it when R SHIFT is on.
void drawGate(Canvas& c, State& s, const Input& in, float dt)
{
    (void)s;
    (void)dt;
    static const char* const kPatterns[] = {
        "xxxxxxxxxxxxxxxx", "x.x.x.x.x.x.x.x.", "..x...x...x...x.", "xx.xx.x.xx.xx.x.",
        "x.xxx.xx.xx.x.xx", "x.xxx.xxx.xxx.xx", "x..x..x.x..x..x.", "xxxx....xx..x...",
        "x.....x.....x...", "x.x..x.x..x.x.x.", ".x.x.x.x.x.x.x.x", "x...x...x...xxxx",
    };
    c.clear(pal(kBlack));
    const int pattern = static_cast<int>(in.p[0] * 12.0f + 0.5f); // 12: CUSTOM, from its bits
    static const float kRowsPerStep[] = { 0.5f, 1.0f, 2.0f, 4.0f };
    const float rowsPerStep = kRowsPerStep[static_cast<int>(in.p[1] * 3.0f + 0.5f)];
    const int length = 1 + static_cast<int>(in.p[2] * 15.0f + 0.5f);
    const int shift = static_cast<int>(in.p[9] * 15.0f + 0.5f);
    const float depth = in.p[6], accent = in.p[7], width = in.p[3] * 4.0f; // CE-CC 1.1.80: WIDTH up to 4 steps
    const int step = static_cast<int>(in.t * 8.0f / rowsPerStep); // 120 BPM: 8 rows a second
    char custom[17];
    const char* steps = custom;
    // CE-CC 1.1.80: the BITS parameters span the whole int16 (their top bytes and BITS LEN hold the
    // steps' lengths: 2 bits each, 0 one step, 1 a quarter, 2 a half, 3 two)
    const auto raw = [&in](int k) { return static_cast<uint16_t>(static_cast<int>(in.p[k] * 65535.0f + 0.5f) - 32768); };
    const uint16_t lo = raw(12), hi = raw(13), lens = raw(15);
    static const float kLenSteps[] = { 1.0f, 0.25f, 0.5f, 2.0f };
    float stepLen[16];
    for (int i = 0; i < 16; i++)
    {
        const unsigned code = i < 8 ? lens >> (2 * i) & 3u : (i < 12 ? lo : hi) >> (8 + 2 * (i % 4)) & 3u;
        stepLen[i] = kLenSteps[code] * width;
    }
    if (pattern >= 12)
    {
        const int mask = (lo & 0xFF) | (hi & 0xFF) << 8;
        for (int i = 0; i < 16; i++)
            custom[i] = (mask >> i & 1) ? 'x' : '.';
        custom[16] = 0;
    }
    else
    {
        steps = kPatterns[pattern < 0 ? 0 : pattern];
    }
    const int edit = static_cast<int>(in.p[10] * 15.0f + 0.5f); // the step ON/OFF sets
    const int rows = shift > 0 ? 2 : 1;
    for (int row = 0; row < rows; row++)
    {
        const int now = ((step - row * shift) % length + length) % length;
        const int y0 = rows == 1 ? 14 : 6 + row * 20;
        for (int i = 0; i < 16; i++)
        {
            const int x = i * 6;
            const bool on = steps[i] == 'x' && i < length;
            const int h = on ? (i % 4 == 0 ? 18 : 6 + static_cast<int>(12.0f * accent)) : 2;
            const int y = y0 + 18 - h;
            const int w = !on ? 5 : stepLen[i] >= 1.0f ? 6 : 1 + static_cast<int>(4.0f * stepLen[i]); // 6: tied on
            if (i >= length)
                c.fill(x, y0 + 16, 5, 2, pal(kNavy));
            else if (i == now && on)
                c.fill(x, y, w, h, pal(kWhite));
            else if (on)
                c.fill(x, y, w, h, pal(row == 0 ? kPink : kLavender));
            else
                c.fill(x, y, 5, h, pal(depth > 0.9f ? kDarkGrey : kLightGrey));
            if (i == now)
                c.fill(x, y0 + 20, 5, 1, pal(kYellow));
            if (row == 0 && i == edit && pattern >= 12)
                c.frame(x - 1, y0 - 1, 7, 20, pal(kGreen));
        }
    }
}

// Shifter: grains (bumps) laid down at the new pitch's spacing, as wide as the formant shift makes
// them; PITCH and FORMANT as two sliders on the right, chained when LOCK is on.
void drawShifter(Canvas& c, State& s, const Input& in, float dt)
{
    (void)s;
    (void)dt;
    c.clear(pal(kBlack));
    const float pitch = (in.p[0] - 0.5f) * 24.0f + (in.p[1] - 0.5f);  // semitones
    const bool lock = in.p[3] > 0.5f;
    const float formant = (in.p[2] - 0.5f) * 24.0f + (lock ? pitch : 0.0f);
    const float ratio = std::exp2(pitch / 12.0f), fmt = std::exp2(formant / 12.0f);
    const float period = 16.0f; // the input's, in pixels
    const float spacing = period / ratio, width = 2.0f * period / (fmt < 0.5f ? 0.5f : fmt > 2.0f ? 2.0f : fmt);
    const float scroll = std::fmod(in.t * 20.0f, spacing);
    const int base = 40;
    const float amp = 10.0f + 16.0f * in.level;
    const float slop = in.p[4];
    for (int g = -4; g < 14; g++)
    {
        const float x0 = g * spacing - scroll + slop * 4.0f * sn(g * 0.37f + in.t * 0.9f);
        const int colour = g % 2 == 0 ? kOrange : kYellow;
        int last = base;
        for (int k = 0; k <= static_cast<int>(width); k++)
        {
            const float u = k / width;
            const float h = sn(u * 0.5f);
            const int x = static_cast<int>(x0 + k), y = base - static_cast<int>(amp * h * h);
            if (x >= 0 && x < 70)
                c.line(x - 1, last, x, y, pal(colour));
            last = y;
        }
    }
    c.fill(0, base + 1, 70, 1, pal(kDarkGrey));
    // the sliders
    auto slider = [&](int x, float semis, const char* name) {
        c.fill(x + 2, 6, 1, 32, pal(kDarkGrey));
        const int y = 22 - static_cast<int>(semis / 12.0f * 15.0f);
        c.fill(x, y < 6 ? 6 : y > 37 ? 37 : y, 5, 2, pal(kWhite));
        c.text(name, x, 40, pal(kLightGrey));
    };
    slider(76, pitch, "P");
    slider(88, formant, "F");
    if (lock)
        c.fill(81, 21, 7, 1, pal(kGreen));
}

// SpeechChip: the filter as a chip would hold it: ORDER bars, each to BITS levels, a new set each
// frame (RATE); the buzz's pulses tick along the bottom.
void drawSpeechChip(Canvas& c, State& s, const Input& in, float dt)
{
    (void)s;
    (void)dt;
    c.clear(pal(kBlack));
    const int order = 4 + static_cast<int>(in.p[4] * 12.0f + 0.5f);
    const int bits = 2 + static_cast<int>(in.p[3] * 6.0f + 0.5f);
    const int levels = 1 << bits;
    const float frameRate = 10.0f * std::exp2(in.p[2] * 4.32f); // 10..200 Hz, slowed for the eye
    const int frame = static_cast<int>(in.t * frameRate * 0.25f);
    const int w = 84 / order;
    for (int i = 0; i < order; i++)
    {
        // a vowel-ish shape that moves frame to frame, held between frames
        const uint32_t h = hash(static_cast<uint32_t>(frame) * 131u + static_cast<uint32_t>(i) * 7u);
        float v = 0.5f + 0.35f * sn(frame * 0.13f + i * 0.21f) * (0.4f + 0.6f * in.level) + ((h & 255) / 255.0f - 0.5f) * 0.2f;
        v = clamp01(v);
        const int q = static_cast<int>(v * (levels - 1) + 0.5f);
        const int hgt = 2 + q * 30 / (levels - 1);
        const int x = 6 + i * w;
        c.fill(x, 36 - hgt, w - 1, hgt, pal(i < 2 ? kGreen : kDarkGreen));
        c.fill(x, 36 - hgt, w - 1, 1, pal(kWhite));
    }
    // the excitation: buzz pulses, or noise specks
    const bool noise = in.p[0] > 0.75f;
    for (int x = 0; x < kW; x += 2)
    {
        if (noise)
        {
            if ((hash(static_cast<uint32_t>(x) + static_cast<uint32_t>(in.t * 25.0f) * 977u) & 3) == 0)
                c.set(x, 42 + static_cast<int>(hash(static_cast<uint32_t>(x) * 3u + static_cast<uint32_t>(in.t * 25.0f)) % 4), pal(kLightGrey));
        }
        else if ((x + static_cast<int>(in.t * 40.0f)) % 12 == 0)
        {
            c.fill(x, 40, 1, 6, pal(kYellow));
        }
    }
    c.fill(0, 46, kW, 1, pal(kDarkGrey));
}

// Smear: a spectrum whose bars are grouped, stepped and thinned as QUALITY drops, and that follows the
// sound slowly as SMEAR rises (a trail behind). LOW..HIGH marked below.
void drawSmear(Canvas& c, State& s, const Input& in, float dt)
{
    c.clear(pal(kBlack));
    const float q = in.p[0], smear = in.p[1];
    const int group = 1 + static_cast<int>(q * q * 5.0f + 0.5f);
    const int steps = 2 + static_cast<int>((1.0f - q) * 22.0f);
    const float follow = 1.0f - 0.97f * smear * (2.0f - smear);
    constexpr int kBars = 48;
    float* level = &s.f[kMisc];
    for (int b = 0; b < kBars; b += group)
    {
        // a moving, roughly pink spectrum, louder with the input
        const float x = b / static_cast<float>(kBars);
        float target = (0.9f - 0.6f * x) * (0.5f + 0.5f * sn(in.t * 1.3f + x * 3.0f + 0.5f * sn(in.t * 0.7f + x * 7.0f)));
        target *= 0.4f + 0.6f * in.level;
        level[b] += (target - level[b]) * clamp01(follow * dt * 25.0f);
        float v = clamp01(level[b]);
        v = std::floor(v * steps) / steps;
        if (v < q * 0.25f)
            v = 0.0f; // the quiet bands dropped
        const int h = static_cast<int>(v * 38.0f);
        const bool inside = x >= in.p[3] && x <= in.p[4];
        const int colour = !inside ? kDarkGrey : q > 0.66f ? kPeach : q > 0.33f ? kPink : kLavender;
        c.fill(b * 2, 42 - h, group * 2 - 1, h, pal(colour));
        if (h > 0 && smear > 0.2f)
            c.fill(b * 2, 42 - h - 2, group * 2 - 1, 1, pal(kDarkGrey)); // the trail
    }
    c.fill(0, 44, kW, 1, pal(kDarkGrey));
    c.fill(static_cast<int>(in.p[3] * kW), 44, static_cast<int>((in.p[4] - in.p[3]) * kW) + 1, 1, pal(kLightGrey));
}

// WaveFilter: the peaks at the note's harmonics, as tall as the table says at SCAN; RESO thins them.
void drawWaveFilter(Canvas& c, State& s, const Input& in, float dt)
{
    (void)s;
    (void)dt;
    c.clear(pal(kBlack));
    const int table = static_cast<int>(in.p[0] * 5.0f + 0.5f);
    const float scan = clamp01(in.p[1] + 0.03f * sn(in.t * 0.4f));
    const int harms = 4 + static_cast<int>(in.p[3] * 28.0f + 0.5f);
    const float stretch = 1.0f + 0.3f * (in.p[5] * 2.0f - 1.0f);
    const float width = 1.0f + 3.0f * (1.0f - in.p[4]);
    float amp[32];
    float loudest = 0.0f;
    for (int k = 1; k <= harms; k++)
    {
        const float kf = static_cast<float>(k);
        float a;
        switch (table)
        {
            case 1: a = std::fabs(sn(0.5f * kf * (0.5f - 0.45f * scan))) / kf; break;
            case 2:
            {
                const float f = kf * 110.0f, f1 = 800.0f - 500.0f * scan, f2 = 1200.0f + 1000.0f * sn(scan * 0.5f);
                const float d1 = (f - f1) / (0.15f * f1), d2 = (f - f2) / (0.12f * f2);
                a = 1.0f / (1.0f + d1 * d1) + 0.7f / (1.0f + d2 * d2) + 0.02f;
                break;
            }
            case 3:
            {
                const float d = kf - (1.0f + 11.0f * scan);
                a = (1.0f / (1.0f + 0.5f * d * d) + 0.1f) / std::sqrt(kf);
                break;
            }
            case 4: a = ((k & 1) ? 1.0f - scan : scan) / kf + 0.01f; break;
            case 5: a = std::fabs(sn(0.25f + 0.25f * (kf - 1.0f) * scan)) / std::sqrt(kf) + 0.01f; break;
            default: a = std::pow(kf, -(1.0f + 3.0f * scan)); break;
        }
        amp[k - 1] = a;
        loudest = a > loudest ? a : loudest;
    }
    const float wobble = 0.85f + 0.15f * in.level;
    for (int k = 1; k <= harms; k++)
    {
        // a log axis: 1..32 harmonics across the window
        const float x = 4.0f + 88.0f * std::log2(std::pow(static_cast<float>(k), stretch)) / 5.0f;
        if (x > kW - 2)
            break;
        const float v = amp[k - 1] / loudest * wobble;
        const int h = 2 + static_cast<int>(v * 38.0f);
        const int colour = v > 0.66f ? kWhite : v > 0.33f ? kGreen : kDarkGreen;
        c.fill(static_cast<int>(x - width * 0.5f), 44 - h, static_cast<int>(width), h, pal(colour));
    }
    c.fill(0, 44, kW, 1, pal(kDarkGrey));
}

void drawComb(Canvas& c, State& s, const Input& in, float dt)
{
    (void)s;
    (void)dt;
    c.clear(pal(kBlack));
    const bool minus = in.p[0] > 0.5f;
    const float spacing = 4.0f + 20.0f * (1.0f - in.p[1]);
    const float g = 0.3f + 0.65f * in.p[2];
    const float damp = in.p[3];
    for (int x = 0; x < kW; x++)
    {
        const float w = kTwoPi * (x + (minus ? spacing / 2.0f : 0.0f)) / spacing;
        // |1 / (1 - g e^-jw)| with the damping lowering the top
        const float re = 1.0f - g * std::cos(w), im = g * std::sin(w);
        float mag = 1.0f / std::sqrt(re * re + im * im);
        mag *= 1.0f - damp * x / static_cast<float>(kW) * 0.7f;
        const float norm = clamp01((mag - 0.5f) / (1.0f / (1.0f - g) - 0.5f));
        const float wob = 0.85f + 0.15f * sn(in.t * 2.0f + x * 0.05f) + in.level * 0.3f;
        const int h = static_cast<int>(norm * wob * (kH - 6));
        const int col = norm > 0.8f ? kWhite : norm > 0.5f ? kPink : norm > 0.25f ? kLavender : kPurple;
        c.fill(x, kH - 2 - h, 1, h, pal(col));
    }
    c.fill(0, kH - 2, kW, 1, pal(kDarkGrey));
    c.text(minus ? "-" : "+", 2, 2, pal(kLightGrey));
}

// Reverb: drops on a dark pool; rings spread as far as Size, die away as Damp says.
void drawReverb(Canvas& c, State& s, const Input& in, float dt)
{
    c.clear(pal(kBlack));
    for (int y = 0; y < kH; y += 2)
        c.dither(0, y, kW, 1, pal(kNavy), 4);
    // rings: 12 of x, y, radius, life at f[0..47]
    const float rate = 0.8f + in.level * 6.0f;
    s.f[kMisc] += dt * rate;
    if (s.f[kMisc] >= 1.0f)
    {
        s.f[kMisc] = 0.0f;
        const int k = s.i[0]++ % 12;
        s.f[k * 4 + 0] = 8.0f + frand(s) * (kW - 16);
        s.f[k * 4 + 1] = 8.0f + frand(s) * (kH - 16);
        s.f[k * 4 + 2] = 0.0f;
        s.f[k * 4 + 3] = 1.0f;
    }
    const float grow = 6.0f + in.p[0] * 30.0f;
    const float fade = 0.25f + in.p[1] * 1.2f;
    for (int k = 0; k < 12; k++)
    {
        float* r = &s.f[k * 4];
        if (r[3] <= 0.0f)
            continue;
        r[2] += grow * dt;
        r[3] -= fade * dt;
        const int col = r[3] > 0.66f ? kWhite : r[3] > 0.33f ? kBlue : kNavy;
        c.circle(static_cast<int>(r[0]), static_cast<int>(r[1]), static_cast<int>(r[2]), pal(col));
        if (in.p[3] > 0.4f && r[2] > 4.0f)
            c.circle(static_cast<int>(r[0]), static_cast<int>(r[1]), static_cast<int>(r[2] * 0.6f), pal(kNavy));
    }
}

// Cassette: a tape in its shell, reels wobbling with Wow and Flutter, hiss in the window.
void drawCassette(Canvas& c, State& s, const Input& in, float dt)
{
    c.clear(pal(kBlack));
    const float wobble = 1.0f + in.p[1] * 0.35f * sn(in.t * 0.9f) + in.p[2] * 0.12f * sn(in.t * 9.0f);
    s.f[kMisc] += dt * 0.8f * wobble;
    const bool drop = in.p[4] > 0.05f && (hash(static_cast<uint32_t>(in.t * 8.0f)) % 100) < in.p[4] * 25.0f;
    const int shell = drop ? kDarkGrey : kBrown;
    c.fill(10, 5, 76, 38, pal(shell));
    c.frame(10, 5, 76, 38, pal(kBlack));
    c.fill(16, 8, 64, 9, pal(drop ? kLightGrey : kPeach));
    c.text("C-60", 20, 10, pal(kBrown));
    c.fill(26, 20, 44, 14, pal(kNavy));
    for (int r = 0; r < 2; r++)
    {
        const int x = r == 0 ? 36 : 60, y = 27;
        c.disc(x, y, 5, pal(kBlack));
        c.circle(x, y, 5, pal(kLightGrey));
        for (int k = 0; k < 6; k++)
        {
            const float a = s.f[kMisc] + k / 6.0f;
            c.set(x + static_cast<int>(sn(a) * 3.5f), y + static_cast<int>(sn(a + 0.25f) * 3.5f), pal(kWhite));
        }
    }
    const int hiss = static_cast<int>(in.p[3] * 30.0f);
    for (int i = 0; i < hiss; i++)
        c.set(26 + random(s) % 44, 20 + random(s) % 14, pal(kLightGrey));
    c.fill(30, 39, 36, 4, pal(kBlack));
}

// The effects that share a drawing each have their own colours (palette indexes, by role).
struct Scheme
{
    uint8_t c[5];
};

const Scheme& scheme(int type)
{
    // Dynamics: the blob, its shine, the press, the press's rod
    static const Scheme kCompS{ { kPink, kWhite, kLightGrey, kDarkGrey, 0 } };
    static const Scheme kLimitS{ { kRed, kPeach, kWhite, kDarkGrey, 0 } };
    static const Scheme kGlueS{ { kYellow, kWhite, kOrange, kBrown, 0 } };
    static const Scheme kFetS{ { kBlue, kLavender, kLightGrey, kNavy, 0 } };
    // Drive: the rails, the wave, the wave clipped, the sparks
    static const Scheme kOverdriveS{ { kPurple, kOrange, kRed, kYellow, 0 } };
    static const Scheme kDigitalS{ { kDarkGrey, kBlue, kWhite, kLavender, 0 } };
    static const Scheme kCrushS{ { kBrown, kYellow, kPeach, kWhite, 0 } };
    static const Scheme kSoftClipS{ { kNavy, kLavender, kPink, kWhite, 0 } };
    static const Scheme kDiodeS{ { kDarkGreen, kGreen, kYellow, kWhite, 0 } };
    // Warm: the glass's glow (dither), the filament cool, warm and hot, the heat rising
    static const Scheme kTubeS{ { kBrown, kRed, kOrange, kYellow, kOrange } };
    static const Scheme kTapeS{ { kDarkGrey, kBrown, kPeach, kWhite, kPeach } };
    static const Scheme kTransformerS{ { kNavy, kBlue, kLavender, kWhite, kLavender } };
    static const Scheme kConsoleS{ { kDarkGreen, kDarkGreen, kGreen, kYellow, kGreen } };
    static const Scheme kSaturateS{ { kPurple, kPurple, kPink, kPeach, kPink } };
    // Motion: the five bands, dark to light
    static const Scheme kFlangerS{ { kNavy, kPurple, kLavender, kBlue, kWhite } };
    static const Scheme kPhaserS{ { kBrown, kRed, kOrange, kPeach, kWhite } };
    static const Scheme kChorusS{ { kNavy, kDarkGreen, kGreen, kYellow, kWhite } };
    // EQ: low, mid and high bands
    static const Scheme kEq3S{ { kRed, kGreen, kBlue, 0, 0 } };
    static const Scheme kPeqS{ { kPurple, kPink, kPeach, 0, 0 } };
    switch (type)
    {
        case kLimit: return kLimitS;
        case kGlue: return kGlueS;
        case kFet: return kFetS;
        case kOverdrive: return kOverdriveS;
        case kDigital: return kDigitalS;
        case kCrush: return kCrushS;
        case kSoftClip: return kSoftClipS;
        case kDiode: return kDiodeS;
        case kTube: return kTubeS;
        case kTape: return kTapeS;
        case kTransformer: return kTransformerS;
        case kConsole: return kConsoleS;
        case kSaturate: return kSaturateS;
        case kFlanger: return kFlangerS;
        case kPhaser: return kPhaserS;
        case kChorus: return kChorusS;
        case kEq3: return kEq3S;
        case kPeq: return kPeqS;
        default: return kCompS;
    }
}

// Compressors and limiters: a blob of sound under a press that comes down past the threshold.
void drawDynamics(Canvas& c, State& s, const Input& in, float dt)
{
    (void)dt;
    c.clear(pal(kBlack));
    const float thresh = in.type == kComp ? in.p[0] : 0.4f + 0.4f * (1.0f - in.p[0]);
    const float ratio = in.type == kLimit ? 20.0f : 1.0f + in.p[1] * 9.0f;
    float level = in.level;
    s.f[kMisc] += (level - s.f[kMisc]) * 0.4f;
    level = s.f[kMisc];
    const float over = level > thresh ? level - thresh : 0.0f;
    const float out = level - over + over / ratio;
    const int floorY = kH - 4;
    const int h = static_cast<int>(out * 34.0f) + 4;
    const int w = 18 + static_cast<int>((level - out) * 40.0f);
    const Scheme& sc = scheme(in.type);
    c.fill(kW / 2 - w / 2, floorY - h, w, h, pal(sc.c[0]));
    c.fill(kW / 2 - w / 2 + 2, floorY - h + 2, 3, 3, pal(sc.c[1]));
    const int plateY = floorY - h - 3;
    c.fill(kW / 2 - 22, plateY, 44, 3, pal(sc.c[2]));
    c.fill(kW / 2 - 2, 0, 4, plateY, pal(sc.c[3]));
    c.fill(0, floorY, kW, 4, pal(kDarkGrey));
    // in and gain reduction meters
    c.fill(4, floorY - static_cast<int>(level * 40.0f), 3, static_cast<int>(level * 40.0f), pal(kGreen));
    const int gr = static_cast<int>((level - out) * 60.0f);
    c.fill(kW - 7, 2, 3, gr, pal(kRed));
}

// Drive: a wave pushed into its rails, clipped hard, softly or unevenly; Bit Crush in steps.
void drawDrive(Canvas& c, State& s, const Input& in, float dt)
{
    (void)s;
    (void)dt;
    c.clear(pal(kBlack));
    const int mid = kH / 2;
    const float drive = 1.0f + in.p[0] * 4.0f;
    const float amp = (0.4f + in.level * 0.8f) * drive;
    const Scheme& sc = scheme(in.type);
    c.fill(0, mid - 14, kW, 1, pal(sc.c[0]));
    c.fill(0, mid + 14, kW, 1, pal(sc.c[0]));
    int last = -1;
    for (int x = 0; x < kW; x++)
    {
        float v = sn(in.t * 0.7f + x / 32.0f) * amp;
        switch (in.type)
        {
            case kDigital: v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v; break;
            case kDiode: v = v > 0.0f ? std::tanh(v * 1.5f) : std::tanh(v * 0.5f); break;
            case kCrush:
            {
                const float steps = 2.0f + (1.0f - in.p[0]) * 10.0f;
                const int hold = 1 + static_cast<int>(in.p[1] * 6.0f);
                const float xv = sn(in.t * 0.7f + (x - x % hold) / 32.0f) * (0.5f + in.level * 0.5f);
                v = std::round(xv * steps) / steps;
                break;
            }
            default: v = std::tanh(v); break;
        }
        const int y = mid - static_cast<int>(v * 14.0f);
        const bool clip = std::fabs(v) > 0.9f;
        if (last >= 0)
            c.line(x - 1, last, x, y, pal(clip ? sc.c[2] : sc.c[1]));
        last = y;
        if (clip && (hash(static_cast<uint32_t>(x + static_cast<int>(in.t * 30) * 97)) & 3) == 0)
            c.set(x, y + (v > 0 ? -2 : 2), pal(sc.c[3]));
    }
}

// Tape, tube and the like: a valve's filament glowing with the input, heat rising.
void drawWarm(Canvas& c, State& s, const Input& in, float dt)
{
    (void)dt;
    c.clear(pal(kBlack));
    const int cx = kW / 2;
    c.frame(cx - 12, 6, 24, 36, pal(kLightGrey));
    c.fill(cx - 12, 6, 1, 1, pal(kBlack));
    c.fill(cx + 11, 6, 1, 1, pal(kBlack));
    c.fill(cx - 14, 42, 28, 4, pal(kDarkGrey));
    const float heat = clamp01(0.3f + in.level * 0.9f + in.p[0] * 0.3f);
    const Scheme& sc = scheme(in.type);
    const int glow = heat > 0.8f ? sc.c[3] : heat > 0.55f ? sc.c[2] : sc.c[1];
    c.dither(cx - 10, 10, 20, 30, pal(sc.c[0]), static_cast<int>(heat * 6.0f));
    for (int y = 14; y < 36; y++)
        c.set(cx + static_cast<int>(sn(y / 6.0f) * 4.0f), y, pal(glow));
    c.fill(cx - 8, 12, 16, 1, pal(kDarkGrey));
    c.fill(cx - 8, 37, 16, 1, pal(kDarkGrey));
    for (int i = 0; i < 8; i++)
    {
        const float life = std::fmod(in.t * 0.6f + i * 0.125f, 1.0f);
        const int x = cx - 10 + static_cast<int>(hash(static_cast<uint32_t>(i) * 31u) % 20) + static_cast<int>(sn(life * 2.0f + i) * 2.0f);
        const int y = 4 - static_cast<int>(life * 8.0f) + 4;
        if (heat > 0.4f)
            c.set(x, y, pal(life < 0.5f ? sc.c[4] : static_cast<uint8_t>(kDarkGrey)));
    }
    (void)s;
}

// Exciter: sparks over a dark sky, more of them as it brightens.
void drawExciter(Canvas& c, State& s, const Input& in, float dt)
{
    (void)dt;
    c.clear(pal(kBlack));
    stars(c, in, 20, 0.5f);
    const int n = 3 + static_cast<int>((in.p[1] + in.level) * 12.0f);
    for (int i = 0; i < n; i++)
    {
        const uint32_t h = hash(static_cast<uint32_t>(i) * 2654435761u + static_cast<uint32_t>(in.t * 6.0f));
        const int x = h % (kW - 5), y = (h >> 10) % (kH - 5);
        c.sprite(kSpriteSpark[(h >> 20) % kSpriteSparkFrames], x, y);
    }
    (void)s;
}

// Flanger, phaser, chorus: two waves of colour sweeping through each other.
// CE-CC 1.1.59: Chorus: its voices as copies of one wave, each drifting on its own slow LFO (DEPTH how
// far, RATE how fast), fanned apart by SPREAD, in their own colours; the sum on top in white.
void drawChorus(Canvas& c, State& s, const Input& in, float dt)
{
    (void)dt;
    c.clear(pal(kBlack));
    const int voices = 2 + static_cast<int>(in.p[3] * 2.0f + 0.5f); // 2..4
    const float rate = 0.15f + in.p[0] * 1.2f;
    const float depth = 2.0f + in.p[1] * 9.0f;  // pixels of drift
    const float fan = in.p[4] * 7.0f;           // pixels apart
    const float amp = 6.0f + in.level * 9.0f;
    static const uint8_t kVoiceCol[4] = { kBlue, kLavender, kPink, kPeach };
    const int mid = kH / 2;
    int lastY[4] = { 0, 0, 0, 0 };
    int lastSum = 0;
    for (int x = 0; x < kW; x++)
    {
        float sum = 0.0f;
        for (int v = 0; v < voices; v++)
        {
            const float drift = depth * sn(in.t * rate * (0.8f + 0.23f * v) + v * 0.31f);
            const float xx = (x + drift) / static_cast<float>(kW);
            const float w = sn(xx * 2.0f + in.t * 0.25f) * 0.7f + sn(xx * 5.0f - in.t * 0.4f) * 0.3f;
            sum += w;
            const int y = mid + static_cast<int>((v - (voices - 1) * 0.5f) * fan + w * amp);
            if (x > 0)
                c.line(x - 1, lastY[v], x, y, pal(kVoiceCol[v]));
            lastY[v] = y;
        }
        const int ys = mid + static_cast<int>(sum / voices * amp);
        if (x > 0)
            c.line(x - 1, lastSum, x, ys, pal(kWhite));
        lastSum = ys;
    }
    (void)s;
}

// Flanger: the comb its short delay makes, its teeth sweeping together and apart as the delay moves
// (RATE, DEPTH from DELAY); FEEDBK sharpens them (minus moves them half a tooth). A jet of blues.
void drawFlanger(Canvas& c, State& s, const Input& in, float dt)
{
    (void)dt;
    (void)s;
    c.clear(pal(kBlack));
    const float sweep = 0.5f + 0.5f * sn(in.t * (0.08f + in.p[0] * 0.6f));
    const float delay = 0.25f + in.p[3] * 0.5f + (sweep - 0.5f) * in.p[1] * 0.7f; // 0..1
    const float teeth = 2.0f + delay * 9.0f;                                     // across the width
    const float fb = (in.p[2] - 0.5f) * 1.9f;                                      // -0.95..0.95
    const float g = 0.35f + 0.6f * std::fabs(fb);
    const float shift = fb < 0.0f ? 0.5f : 0.0f;
    for (int x = 0; x < kW; x++)
    {
        const float w = kTwoPi * (x / static_cast<float>(kW) * teeth + shift);
        const float re = 1.0f - g * std::cos(w), im = g * std::sin(w);
        const float mag = 1.0f / std::sqrt(re * re + im * im);
        const float norm = clamp01((mag - 1.0f / (1.0f + g)) / (1.0f / (1.0f - g) - 1.0f / (1.0f + g)));
        const int h = 2 + static_cast<int>(norm * (0.75f + 0.25f * in.level) * (kH - 6));
        for (int y = 0; y < h; y++)
        {
            const float k = y / static_cast<float>(kH - 6);
            const int col = k > 0.8f ? kWhite : k > 0.55f ? kLightGrey : k > 0.3f ? kBlue : kNavy;
            c.set(x, kH - 2 - y, pal(col));
        }
    }
    // where the sweep is
    c.fill(static_cast<int>(sweep * (kW - 5)), 1, 5, 2, pal(kWhite));
}

// Phaser: a few smooth notches (STAGES / 2) gliding up and down the spectrum together (RATE, DEPTH),
// deeper and sharper with FEEDBK; warm colours, the curve in white.
void drawPhaser(Canvas& c, State& s, const Input& in, float dt)
{
    (void)dt;
    (void)s;
    c.clear(pal(kBlack));
    const int notches = 2 + static_cast<int>(in.p[3] * 2.0f + 0.5f); // 4, 6, 8 stages
    const float lfo = 0.5f + 0.5f * sn(in.t * (0.08f + in.p[0] * 0.6f));
    const float centre = 0.2f + 0.15f * (1.0f - in.p[1]) + lfo * 0.5f * in.p[1] + 0.05f; // of the width
    const float fb = std::fabs(in.p[2] - 0.5f) * 2.0f;
    const float width = 0.09f - 0.05f * fb;
    int lastY = 0;
    for (int x = 0; x < kW; x++)
    {
        const float fx = x / static_cast<float>(kW);
        float mag = 1.0f;
        for (int k = 0; k < notches; k++)
        {
            const float at = centre * (1.0f + k * 0.55f) - 0.1f * k * k * 0.1f;
            const float d = (fx - at) / width;
            mag *= 1.0f - (0.75f + 0.25f * fb) / (1.0f + d * d);
        }
        mag = mag * (1.0f + 0.4f * fb * 0.5f);
        const int h = 2 + static_cast<int>(clamp01(mag) * (0.7f + 0.3f * in.level) * (kH - 8));
        for (int y = 0; y < h; y++)
        {
            const float k = y / static_cast<float>(kH - 8);
            c.set(x, kH - 2 - y, pal(k > 0.66f ? kYellow : k > 0.33f ? kOrange : kRed));
        }
        const int top = kH - 2 - h;
        if (x > 0)
            c.line(x - 1, lastY, x, top, pal(kWhite));
        lastY = top;
    }
}

// Ring Mod: a scope: the input (lavender, top), the carrier (blue, its frequency from FREQ; a bus's
// sound with SC1-SC3), and their product (yellow, big, at the bottom).
// CE-CC 1.1.69: two doors that slide apart while the level is over THRESH; the wave gets through
void drawNoiseGate(Canvas& c, State& s, const Input& in, float dt)
{
    c.clear(pal(kBlack));
    const float thresh = 0.1f + 0.8f * in.p[0];
    const float want = in.level > thresh ? 1.0f : 0.0f;
    const float speed = want > s.f[kMisc] ? 14.0f : 3.0f;
    s.f[kMisc] += (want - s.f[kMisc]) * clamp01(dt * speed);
    const float open = s.f[kMisc];

    const int floorY = kH - 4, top = 6;
    const int postL = kW / 2 - 22, postR = kW / 2 + 20;
    // the wave: full on the left, through the doorway as far as it is open
    const float amp = 3.0f + 9.0f * in.level;
    int last = -1;
    for (int x = 0; x < kW; x++)
    {
        const float a = x < postL ? 1.0f : open;
        const int y = (top + floorY) / 2 + static_cast<int>(amp * a * sn(x / 9.0f - in.t * 1.3f));
        if (last >= 0)
            c.line(x - 1, last, x, y, pal(x < postL ? kLightGrey : open > 0.3f ? kGreen : kDarkGrey));
        last = y;
    }
    // the doors
    const int half = (postR - postL - 2) / 2;
    const int doorW = 2 + static_cast<int>((1.0f - open) * (half - 2));
    const uint8_t door = pal(open > 0.5f ? kDarkGreen : kRed), edge = pal(kWhite);
    c.fill(postL + 2, top, doorW, floorY - top, door);
    c.fill(postR - doorW, top, doorW, floorY - top, door);
    c.fill(postL + 1 + doorW, top, 1, floorY - top, edge);
    c.fill(postR - doorW - 1, top, 1, floorY - top, edge);
    c.fill(postL, top - 2, 2, floorY - top + 2, pal(kLightGrey));
    c.fill(postR, top - 2, 2, floorY - top + 2, pal(kLightGrey));
    c.fill(0, floorY, kW, 4, pal(kDarkGrey));
    // the level and its threshold
    const int meterH = floorY - top;
    c.fill(4, floorY - static_cast<int>(in.level * meterH), 3, static_cast<int>(in.level * meterH), pal(kGreen));
    c.fill(2, floorY - static_cast<int>(thresh * meterH), 7, 1, pal(kYellow));
}

// CE-CC 1.1.79: Loopr: a loop of tape, red while it records, a head going round it while it plays
// (faster with PITCH)
void drawLoopr(Canvas& c, State& s, const Input& in, float dt)
{
    c.clear(pal(kBlack));
    const bool playing = in.p[0] > 0.5f;
    const float speed = std::exp2((in.p[2] - 0.5f) * 4.0f); // PITCH: -24..24 st
    if (playing)
        s.f[kMisc] += dt * 0.5f * speed;
    s.f[kMisc] -= std::floor(s.f[kMisc]);
    const int cx = kW / 2, cy = kH / 2, rad = kH / 2 - 6;
    // the tape: its wobble the input's level while it records, frozen while it plays
    const int steps = 48;
    for (int k = 0; k < steps; k++)
    {
        const float a0 = static_cast<float>(k) / steps, a1 = static_cast<float>(k + 1) / steps;
        if (!playing)
            s.f[kMisc + 1 + k] = in.level * sn(a0 * 7.0f + in.t * 3.0f);
        const float w0 = 4.0f * s.f[kMisc + 1 + k], w1 = 4.0f * s.f[kMisc + 1 + (k + 1) % steps];
        c.line(cx + static_cast<int>((rad + w0) * sn(a0 + 0.25f)), cy + static_cast<int>((rad + w0) * sn(a0)),
               cx + static_cast<int>((rad + w1) * sn(a1 + 0.25f)), cy + static_cast<int>((rad + w1) * sn(a1)),
               pal(playing ? kLightGrey : kRed));
    }
    if (playing)
    {
        const float a = s.f[kMisc];
        c.disc(cx + static_cast<int>(rad * sn(a + 0.25f)), cy + static_cast<int>(rad * sn(a)), 3, pal(kGreen));
    }
    else
    {
        c.disc(cx, cy, 3 + static_cast<int>(2.0f * in.level), pal(kRed));
    }
}

void drawRingMod(Canvas& c, State& s, const Input& in, float dt)
{
    (void)dt;
    (void)s;
    c.clear(pal(kBlack));
    const bool sc = in.p[0] > 0.5f; // SC1-SC3 (3..5 of 0..5)
    const int shape = static_cast<int>(in.p[0] * 5.0f + 0.5f);
    const float cycles = 1.0f + in.p[1] * in.p[1] * 22.0f; // carrier cycles across the width
    const float amp = 4.0f + in.level * 4.0f;
    int last[3] = { 0, 0, 0 };
    for (int x = 0; x < kW; x++)
    {
        const float fx = x / static_cast<float>(kW);
        const float input = 0.7f * sn(fx * 1.5f + in.t * 0.3f) + 0.3f * sn(fx * 3.7f - in.t * 0.2f);
        float car;
        if (sc)
            car = 0.6f * sn(fx * 4.3f + in.t * 0.7f) + 0.4f * sn(fx * 9.1f - in.t * 1.1f);
        else
        {
            const float ph = fx * cycles + in.t * 0.5f;
            const float frac = ph - std::floor(ph);
            car = shape == 0 ? sn(ph) : shape == 1 ? (frac < 0.5f ? 4.0f * frac - 1.0f : 3.0f - 4.0f * frac)
                                                  : (frac < 0.5f ? 1.0f : -1.0f);
        }
        const int y[3] = { 8 + static_cast<int>(input * amp * 0.8f), 20 + static_cast<int>(car * 4.0f),
                           36 + static_cast<int>(input * car * (amp + 4.0f)) };
        static const uint8_t kCol[3] = { kLavender, kBlue, kYellow };
        for (int k = 0; k < 3; k++)
        {
            if (x > 0)
                c.line(x - 1, last[k], x, y[k], pal(kCol[k]));
            last[k] = y[k];
        }
    }
    c.fill(0, 28, kW, 1, pal(kDarkGrey));
    if (sc)
    {
        static const char* const kBus[3] = { "SC1", "SC2", "SC3" };
        c.text(kBus[(shape - 3) < 0 ? 0 : (shape - 3) > 2 ? 2 : (shape - 3)], 2, 14, pal(kLightGrey));
    }
}

// EQs: bands bouncing, under their gains.
void drawEq(Canvas& c, State& s, const Input& in, float dt)
{
    (void)dt;
    c.clear(pal(kBlack));
    for (int b = 0; b < 16; b++)
    {
        float target = (0.25f + 0.6f * in.level) * (0.5f + 0.5f * sn(in.t * (0.6f + b * 0.07f) + b * 0.21f));
        s.f[kMisc + b] += (target - s.f[kMisc + b]) * 0.3f;
        const int h = static_cast<int>(clamp01(s.f[kMisc + b]) * (kH - 6));
        const int col = scheme(in.type).c[b < 5 ? 0 : b < 11 ? 1 : 2];
        c.fill(2 + b * 6, kH - 2 - h, 5, h, pal(col));
    }
}
} // namespace

void render(Canvas& c, State& s, const Input& in)
{
    if (s.type != in.type)
    {
        const uint32_t seed = s.seed;
        reset(s);
        s.seed = seed ^ static_cast<uint32_t>(in.t * 1000.0f);
        s.type = in.type;
        s.f[kLastT] = in.t;
        c.clear(pal(kBlack));
    }
    const float dt = stepDt(s, in);

    switch (in.type)
    {
        case kOff: drawOff(c, s, in); break;
        case kEq3:
        case kPeq: drawEq(c, s, in, dt); break;
        case kComp:
        case kLimit:
        case kGlue:
        case kFet: drawDynamics(c, s, in, dt); break;
        case kOverdrive:
        case kDigital:
        case kCrush:
        case kSoftClip:
        case kDiode: drawDrive(c, s, in, dt); break;
        case kTape:
        case kTube:
        case kTransformer:
        case kConsole:
        case kSaturate: drawWarm(c, s, in, dt); break;
        case kExciter: drawExciter(c, s, in, dt); break;
        case kFlanger: drawFlanger(c, s, in, dt); break;
        case kPhaser: drawPhaser(c, s, in, dt); break;
        case kChorus: drawChorus(c, s, in, dt); break;
        case kRingMod: drawRingMod(c, s, in, dt); break;
        case kNoiseGate: drawNoiseGate(c, s, in, dt); break;
        case kLoopr: drawLoopr(c, s, in, dt); break;
        case kReverb: drawReverb(c, s, in, dt); break;
        case kCassette: drawCassette(c, s, in, dt); break;
        case kAsplode: drawAsplode(c, s, in, dt); break;
        case kTapeStop: drawTapeStop(c, s, in, dt); break;
        case kGrey: drawGrey(c, s, in, dt); break;
        case kFilter: drawFilter(c, s, in, dt); break;
        case kComb: drawComb(c, s, in, dt); break;
        case kAsplode2: drawAsplode2(c, s, in, dt); break;
        case kTwinBand: drawTwinBand(c, s, in, dt); break;
        case kScSend: drawScSend(c, s, in, dt); break;
        case kVocoder: drawVocoder(c, s, in, dt); break;
        case kNoiseRect: drawNoiseRect(c, s, in, dt); break;
        case kDisperser: drawDisperser(c, s, in, dt); break;
        case kGate: drawGate(c, s, in, dt); break;
        case kShifter: drawShifter(c, s, in, dt); break;
        case kSpeechChip: drawSpeechChip(c, s, in, dt); break;
        case kSmear: drawSmear(c, s, in, dt); break;
        case kWaveFilter: drawWaveFilter(c, s, in, dt); break;
        default: drawOff(c, s, in); break;
    }

    // a punch-in at rest is shown dimmed
    if (in.punch && in.type != kOff && !in.held && in.amount < 0.5f)
        c.dither(0, 0, kW, kH, pal(kBlack), 6 - static_cast<int>(in.amount * 12.0f));

    if (in.big && in.name != nullptr)
    {
        c.text(in.name, 3, 3, pal(kBlack));
        c.text(in.name, 2, 2, pal(kWhite));
        if (in.macro >= 0.0f)
        {
            c.fill(2, kH - 3, 30, 2, pal(kNavy));
            c.fill(2, kH - 3, static_cast<int>(30 * clamp01(in.macro)), 2, pal(kYellow));
        }
    }
    s.wasHeld = in.held;
}

} // namespace anim
