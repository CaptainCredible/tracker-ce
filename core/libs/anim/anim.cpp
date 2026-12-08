#include "anim.h"

#include <cstring>

namespace anim
{

const uint8_t kPalette[kColours] = {
    rgb(0x00, 0x00, 0x00), // black
    rgb(0x20, 0x30, 0x60), // navy
    rgb(0x80, 0x20, 0x60), // purple
    rgb(0x00, 0x80, 0x40), // dark green
    rgb(0xA0, 0x50, 0x30), // brown
    rgb(0x60, 0x58, 0x50), // dark grey
    rgb(0xC0, 0xC0, 0xC0), // light grey
    rgb(0xFF, 0xFF, 0xFF), // white
    rgb(0xFF, 0x00, 0x40), // red
    rgb(0xFF, 0xA0, 0x00), // orange
    rgb(0xFF, 0xE0, 0x20), // yellow
    rgb(0x00, 0xE0, 0x40), // green
    rgb(0x20, 0xA0, 0xFF), // blue
    rgb(0x80, 0x70, 0xA0), // lavender
    rgb(0xFF, 0x70, 0xA0), // pink
    rgb(0xFF, 0xC0, 0xA0), // peach
};

uint8_t darker(int colour)
{
    // each colour's next step towards black
    static const uint8_t kDarker[kColours] = { kBlack,    kBlack,  kNavy,  kNavy,     kPurple, kNavy,
                                               kDarkGrey, kLightGrey, kPurple, kBrown, kOrange, kDarkGreen,
                                               kNavy,     kDarkGrey,  kPurple, kPink };
    return kDarker[colour & 15];
}

void Canvas::clear(uint8_t c)
{
    std::memset(px, c, sizeof(px));
}

void Canvas::fill(int x, int y, int w, int h, uint8_t c)
{
    int x1 = x + w, y1 = y + h;
    x = x < 0 ? 0 : x;
    y = y < 0 ? 0 : y;
    x1 = x1 > kW ? kW : x1;
    y1 = y1 > kH ? kH : y1;
    for (int yy = y; yy < y1; yy++)
        for (int xx = x; xx < x1; xx++)
            px[yy * kW + xx] = c;
}

void Canvas::frame(int x, int y, int w, int h, uint8_t c)
{
    fill(x, y, w, 1, c);
    fill(x, y + h - 1, w, 1, c);
    fill(x, y, 1, h, c);
    fill(x + w - 1, y, 1, h, c);
}

void Canvas::line(int x0, int y0, int x1, int y1, uint8_t c)
{
    const int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    const int dy = -(y1 > y0 ? y1 - y0 : y0 - y1), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (int guard = 0; guard < 512; guard++)
    {
        set(x0, y0, c);
        if (x0 == x1 && y0 == y1)
            break;
        const int e2 = 2 * err;
        if (e2 >= dy)
        {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx)
        {
            err += dx;
            y0 += sy;
        }
    }
}

void Canvas::circle(int cx, int cy, int r, uint8_t c)
{
    if (r <= 0)
    {
        set(cx, cy, c);
        return;
    }
    int x = r, y = 0, err = 1 - r;
    while (x >= y)
    {
        set(cx + x, cy + y, c);
        set(cx + y, cy + x, c);
        set(cx - y, cy + x, c);
        set(cx - x, cy + y, c);
        set(cx - x, cy - y, c);
        set(cx - y, cy - x, c);
        set(cx + y, cy - x, c);
        set(cx + x, cy - y, c);
        y++;
        if (err < 0)
            err += 2 * y + 1;
        else
        {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

void Canvas::disc(int cx, int cy, int r, uint8_t c)
{
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++)
            if (x * x + y * y <= r * r + r)
                set(cx + x, cy + y, c);
}

bool ditherOn(int x, int y, int level)
{
    static const uint8_t kBayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    return kBayer[y & 3][x & 3] < level;
}

void Canvas::dither(int x, int y, int w, int h, uint8_t c, int level)
{
    for (int yy = y; yy < y + h; yy++)
        for (int xx = x; xx < x + w; xx++)
            if (ditherOn(xx, yy, level))
                set(xx, yy, c);
}

void Canvas::sprite(const Sprite& s, int x, int y, bool flipX, int tint)
{
    for (int yy = 0; yy < s.h; yy++)
    {
        for (int xx = 0; xx < s.w; xx++)
        {
            const uint8_t i = s.px[yy * s.w + (flipX ? s.w - 1 - xx : xx)];
            if (i != kClear)
                set(x + xx, y + yy, pal(tint >= 0 ? tint : i));
        }
    }
}

namespace
{
// 3x5 glyphs: 15 characters each, three per row, '#' lit.
struct Glyph
{
    char c;
    const char* rows;
};
const Glyph kGlyphs[] = {
    { 'A', ".#.#.#####.##.#" },
    { 'B', "##.#.###.#.###." },
    { 'C', ".###..#..#...##" },
    { 'D', "##.#.##.##.###." },
    { 'E', "####..##.#..###" },
    { 'F', "####..##.#..#.." },
    { 'G', ".###..#.##.#.##" },
    { 'H', "#.##.#####.##.#" },
    { 'I', "###.#..#..#.###" },
    { 'J', "..#..#..##.#.#." },
    { 'K', "#.##.###.#.##.#" },
    { 'L', "#..#..#..#..###" },
    { 'M', "#.########.##.#" },
    { 'N', "##.#.##.##.##.#" },
    { 'O', ".#.#.##.##.#.#." },
    { 'P', "##.#.###.#..#.." },
    { 'Q', ".#.#.##.###..##" },
    { 'R', "##.#.###.#.##.#" },
    { 'S', ".###...#...###." },
    { 'T', "###.#..#..#..#." },
    { 'U', "#.##.##.##.####" },
    { 'V', "#.##.##.##.#.#." },
    { 'W', "#.##.########.#" },
    { 'X', "#.##.#.#.#.##.#" },
    { 'Y', "#.##.#.#..#..#." },
    { 'Z', "###..#.#.#..###" },
    { '0', "####.##.##.####" },
    { '1', ".#.##..#..#.###" },
    { '2', "##...#.#.#..###" },
    { '3', "##...#.#...###." },
    { '4', "#.##.####..#..#" },
    { '5', "####..##...###." },
    { '6', ".###..####.####" },
    { '7', "###..#.#..#..#." },
    { '8', "####.#####.####" },
    { '9', "####.####..###." },
    { '-', "......###......" },
    { '+', "....#.###.#...." },
    { '%', "#.#..#.#.#..#.#" },
    { '.', ".............#." },
    { ':', "....#.....#...." },
    { '!', ".#..#..#.....#." },
    { '/', "..#..#.#.#..#.." },
    { '?', "##...#.#.....#." },
};

const char* glyphOf(char c)
{
    if (c >= 'a' && c <= 'z')
        c = static_cast<char>(c - 'a' + 'A');
    for (const Glyph& g : kGlyphs)
        if (g.c == c)
            return g.rows;
    return nullptr;
}
} // namespace

int Canvas::textWidth(const char* s, int scale)
{
    int n = 0;
    for (; *s; s++)
        n++;
    return n > 0 ? (n * 4 - 1) * scale : 0;
}

int Canvas::text(const char* s, int x, int y, uint8_t c, int scale)
{
    const int x0 = x;
    for (; *s; s++, x += 4 * scale)
    {
        const char* g = glyphOf(*s);
        if (g == nullptr)
            continue;
        for (int row = 0; row < 5; row++)
            for (int col = 0; col < 3; col++)
                if (g[row * 3 + col] == '#')
                    fill(x + col * scale, y + row * scale, scale, scale, c);
    }
    return x - x0 - scale;
}

void reset(State& s)
{
    std::memset(&s, 0, sizeof(s));
    s.seed = 0x1234567u;
    s.type = -1;
}

uint32_t random(State& s)
{
    // xorshift32
    uint32_t x = s.seed ? s.seed : 0x1234567u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s.seed = x;
    return x;
}

float frand(State& s)
{
    return (random(s) >> 8) * (1.0f / 16777216.0f);
}

} // namespace anim
