#include "FT812.h"
#include "Platform.h"
#include "TrackerImpl.h"
#include "display.h"
#include "synthVisualControl.h"

#include <algorithm>
#include <math.h>
#include <string.h>

// CE-CC: the visual synth patch editor (see synthVisualControl.h)

namespace
{
// left: the page's settings; right: its drawing
constexpr int16_t kPanelTop = 29;
constexpr int16_t kPanelH = 394;
constexpr int16_t kLeftX = 1;
constexpr int16_t kLeftW = 398;
constexpr int16_t kRightX = 401;
constexpr int16_t kRightW = 397;

constexpr int16_t kTitleY = 44;
constexpr int16_t kRowsY = 66;
constexpr int16_t kRowH = 78;
constexpr int16_t kRowX = 16;
constexpr int16_t kRowW = 370;
constexpr int16_t kBarH = 12;

constexpr int16_t kWidgetX = 412;
constexpr int16_t kWidgetY = 66;
constexpr int16_t kWidgetW = 376;
constexpr int16_t kWidgetH = 306;

constexpr int16_t kHelpY = 394;

// fonts[]: 0 14 regular, 1 17 regular, 2 14 bold, 3 17 bold, 4 12 regular
constexpr int kFontSmall = 0;
constexpr int kFontName = 2;
constexpr int kFontValue = 3;

uint32_t microsNow()
{
    auto* tracker = TrackerImpl::getInstance();
    return tracker != nullptr && tracker->getPlatform() != nullptr ? tracker->getPlatform()->getTimer()->micros() : 0;
}

inline float clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

void rect(int16_t x0, int16_t y0, int16_t x1, int16_t y1)
{
    API_BEGIN(RECTS);
    API_VERTEX2F(x0, y0);
    API_VERTEX2F(x1, y1);
    API_END();
}

// CE-CC 1.1.113: a colour part way to another (0..1)
uint32_t mixColor(uint32_t a, uint32_t b, float t)
{
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    uint32_t out = 0;
    for (int shift = 0; shift <= 16; shift += 8)
    {
        const float ca = static_cast<float>((a >> shift) & 0xFF);
        const float cb = static_cast<float>((b >> shift) & 0xFF);
        out |= static_cast<uint32_t>(ca + (cb - ca) * t + 0.5f) << shift;
    }
    return out;
}

void line(int16_t x0, int16_t y0, int16_t x1, int16_t y1)
{
    API_BEGIN(LINES);
    API_VERTEX2F(x0, y0);
    API_VERTEX2F(x1, y1);
    API_END();
}
} // namespace

cSynthVisual::cSynthVisual(strControlProperties* properties)
  : cDisplayControl(controlIdSynthVisual, 1)
{
    colorsCount = kColorsCount;
    if (properties == nullptr)
        return;
    colors = properties->colors;
    visual = static_cast<strSynthVisual*>(properties->data);
    posX = properties->x;
    posY = properties->y;
    width = properties->w;
    height = properties->h;
    style = properties->style;
}

void cSynthVisual::update()
{
    if (visual == nullptr || colors == nullptr)
        return;
    const uint32_t startUs = visual->showDebug ? microsNow() : 0;

    API_SAVE_CONTEXT();

    API_COLOR(colors[6]);
    rect(kLeftX, kPanelTop, kLeftX + kLeftW, kPanelTop + kPanelH);
    rect(kRightX, kPanelTop, kRightX + kRightW, kPanelTop + kPanelH);

    API_COLOR(colors[0]);
    API_CMD_TEXT(kRowX, kTitleY, fonts[kFontValue].handle, OPT_CENTERY, visual->pageName, 0);
    API_COLOR(colors[1]);
    API_CMD_TEXT(kWidgetX, kTitleY, fonts[kFontName].handle, OPT_CENTERY, visual->widgetName, 0);
    if (visual->compare)
    {
        API_COLOR(colors[5]);
        API_CMD_TEXT(kWidgetX + kWidgetW, kTitleY, fonts[kFontName].handle, OPT_CENTERY | OPT_RIGHTX,
                     "Compare: saved", 0);
    }

    if (visual->listMode)
    {
        drawList();
        if (visual->pickCount > 0)
            drawPick(kWidgetX, kWidgetY, kWidgetW, kWidgetH);
        else
            drawWidget(kWidgetX, kWidgetY, kWidgetW, kWidgetH);
    }
    else
    {
        drawRows();
        drawWidget(kWidgetX, kWidgetY, kWidgetW, kWidgetH);
    }

    API_COLOR(colors[1]);
    API_CMD_TEXT(400, kHelpY, fonts[kFontSmall].handle, OPT_CENTER, visual->help, 0);

    if (visual->showDebug)
    {
        API_COLOR(colors[5]);
        API_CMD_TEXT(kRightX + kRightW - 8, kPanelTop + kPanelH - 14, fonts[4].handle, OPT_CENTERY | OPT_RIGHTX,
                     visual->debug, 0);
    }

    API_RESTORE_CONTEXT();

    if (visual->showDebug)
    {
        const uint32_t us = microsNow() - startUs;
        visual->drawUs = static_cast<uint16_t>(us > 65535 ? 65535 : us);
        visual->listBytes = ramSize; // the last picture's
    }
}

void cSynthVisual::drawRows()
{
    for (int i = 0; i < strSynthVisual::kRows; i++)
    {
        const auto& row = visual->rows[i];
        if (!row.used)
            continue;
        drawRow(row, kRowsY + i * kRowH, i == visual->selectedRow);
    }
}

// CE-CC 1.1.115: list mode (strSynthVisual::listMode)
namespace
{
constexpr int16_t kListY = 70;
constexpr int16_t kLineH = 24;

// a line's selection: bright where the encoder and arrows are, dim on the other side
void lineFrame(const uint32_t* colors, int16_t x0, int16_t x1, int16_t y, bool active)
{
    API_COLOR(active ? colors[4] : colors[3]);
    API_LINE_WIDTH(16);
    API_BEGIN(LINE_STRIP);
    API_VERTEX2F(x0, y - kLineH / 2 + 1);
    API_VERTEX2F(x1, y - kLineH / 2 + 1);
    API_VERTEX2F(x1, y + kLineH / 2 - 2);
    API_VERTEX2F(x0, y + kLineH / 2 - 2);
    API_VERTEX2F(x0, y - kLineH / 2 + 1);
    API_END();
}
} // namespace

void cSynthVisual::drawList()
{
    const int16_t x0 = kRowX - 8, x1 = kRowX + kRowW + 6;
    const int16_t barX0 = 270, barX1 = kRowX + kRowW;
    for (int i = 0; i < visual->listCount && i < strSynthVisual::kListLines; i++)
    {
        const auto& ln = visual->list[i];
        const int16_t y = kListY + i * kLineH;
        if (i == visual->listSel)
            lineFrame(colors, x0, x1, y, !visual->focusRight);
        API_COLOR(colors[1]);
        API_CMD_TEXT(kRowX, y, fonts[kFontSmall].handle, OPT_CENTERY, ln.name, 0);
        API_COLOR(ln.dim ? colors[1] : colors[0]);
        if (ln.kind == 0)
        {
            API_CMD_TEXT(kRowX + kRowW, y, fonts[kFontName].handle, OPT_CENTERY | OPT_RIGHTX, ln.value, 0);
            continue;
        }
        API_CMD_TEXT(barX0 - 10, y, fonts[kFontName].handle, OPT_CENTERY | OPT_RIGHTX, ln.value, 0);
        const auto xOf = [&](float v01) { return static_cast<int16_t>(barX0 + clamp01(v01) * (barX1 - barX0)); };
        API_COLOR(colors[3]);
        rect(barX0, y - 4, barX1, y + 4);
        API_COLOR(ln.dim ? colors[1] : colors[2]);
        if (ln.kind == 2)
        {
            const int16_t mid = xOf(0.5f), v = xOf(ln.bar01);
            rect(v < mid ? v : mid, y - 4, v < mid ? mid : v, y + 4);
            API_COLOR(colors[1]);
            API_LINE_WIDTH(16);
            line(mid, y - 7, mid, y + 7);
        }
        else
        {
            rect(barX0, y - 4, xOf(ln.bar01), y + 4);
        }
    }
}

void cSynthVisual::drawPick(int16_t x, int16_t, int16_t w, int16_t)
{
    const int16_t top = kListY;
    for (int i = 0; i < visual->pickCount && i < strSynthVisual::kPickLines; i++)
    {
        const int16_t ly = top + i * kLineH;
        const bool sel = i == visual->pickSel;
        if (sel)
            lineFrame(colors, x - 4, x + w - 14, ly, visual->focusRight);
        API_COLOR(sel ? colors[0] : colors[1]);
        API_CMD_TEXT(x + 6, ly, fonts[sel ? kFontName : kFontSmall].handle, OPT_CENTERY, visual->pick[i], 0);
    }
    // where the window is in the whole list
    if (visual->pickTotal > visual->pickCount && visual->pickTotal > 0)
    {
        const int16_t sx = x + w - 4, sy0 = top - kLineH / 2, sy1 = top + strSynthVisual::kPickLines * kLineH - kLineH / 2;
        const float a = static_cast<float>(visual->pickFirst) / visual->pickTotal;
        const float b = static_cast<float>(visual->pickFirst + visual->pickCount) / visual->pickTotal;
        API_COLOR(colors[3]);
        rect(sx - 2, sy0, sx + 2, sy1);
        API_COLOR(colors[1]);
        rect(sx - 2, static_cast<int16_t>(sy0 + a * (sy1 - sy0)), sx + 2, static_cast<int16_t>(sy0 + b * (sy1 - sy0)));
    }
}

void cSynthVisual::drawRow(const strSynthVisual::Row& row, int16_t y, bool selected)
{
    if (selected)
    {
        API_COLOR(colors[4]);
        API_LINE_WIDTH(24);
        API_BEGIN(LINE_STRIP);
        API_VERTEX2F(kRowX - 10, y - 4);
        API_VERTEX2F(kRowX + kRowW + 8, y - 4);
        API_VERTEX2F(kRowX + kRowW + 8, y + kRowH - 12);
        API_VERTEX2F(kRowX - 10, y + kRowH - 12);
        API_VERTEX2F(kRowX - 10, y - 4);
        API_END();
    }

    if (row.changed)
    {
        API_COLOR(colors[5]);
        API_POINT_SIZE(4 * 16);
        API_BEGIN(FTPOINTS);
        API_VERTEX2F(kRowX - 2, y + 11);
        API_END();
    }

    const int16_t nameX = kRowX + 6;
    API_COLOR(colors[0]);
    API_CMD_TEXT(nameX, y + 11, fonts[kFontName].handle, OPT_CENTERY, row.name, 0);
    int16_t markX = nameX + getTextWidth(&fonts[kFontName], row.name, strlen(row.name)) + 8;
    if (row.hasMacro)
    {
        API_COLOR(colors[9]);
        API_CMD_TEXT(markX, y + 11, fonts[kFontName].handle, OPT_CENTERY, "M", 0);
        markX += getTextWidth(&fonts[kFontName], "M", 1) + 8;
    }
    if (row.locked) // CE-CC 1.1.113: a padlock
    {
        API_COLOR(colors[0]);
        API_LINE_WIDTH(16);
        API_BEGIN(RECTS);
        API_VERTEX2F(markX, y + 10);
        API_VERTEX2F(markX + 10, y + 18);
        API_END();
        API_LINE_WIDTH(20);
        API_BEGIN(LINE_STRIP);
        API_VERTEX2F(markX + 2, y + 10);
        API_VERTEX2F(markX + 2, y + 6);
        API_VERTEX2F(markX + 3, y + 4);
        API_VERTEX2F(markX + 7, y + 4);
        API_VERTEX2F(markX + 8, y + 6);
        API_VERTEX2F(markX + 8, y + 10);
        API_END();
    }

    if (row.textOnly)
    {
        API_COLOR(colors[0]);
        API_CMD_TEXT(nameX, y + 40, fonts[kFontValue].handle, OPT_CENTERY, row.value, 0);
        return;
    }

    API_COLOR(colors[0]);
    API_CMD_TEXT(kRowX + kRowW, y + 11, fonts[kFontValue].handle, OPT_CENTERY | OPT_RIGHTX, row.value, 0);

    // the bar
    const int16_t barY = y + 30;
    const auto xOf = [](float v01) { return static_cast<int16_t>(kRowX + clamp01(v01) * kRowW); };
    API_COLOR(colors[3]);
    rect(kRowX, barY, kRowX + kRowW, barY + kBarH);
    API_COLOR(colors[2]);
    if (row.bipolar)
    {
        const int16_t mid = xOf(0.5f);
        const int16_t v = xOf(row.value01);
        rect(v < mid ? v : mid, barY, v < mid ? mid : v, barY + kBarH);
    }
    else
    {
        rect(kRowX, barY, xOf(row.value01), barY + kBarH);
    }

    // with the macros applied, if that moves it
    if (fabsf(row.final01 - row.value01) > 0.004f)
    {
        API_COLOR(colors[9]);
        API_LINE_WIDTH(32);
        const int16_t f = xOf(row.final01);
        line(f, barY - 3, f, barY + kBarH + 3);
    }

    // the default
    if (row.hasDefault)
    {
        API_COLOR(colors[1]);
        API_LINE_WIDTH(24);
        const int16_t d = xOf(row.default01);
        line(d, barY + kBarH + 2, d, barY + kBarH + 9);
    }

    // CE-CC 1.1.101: an envelope's or LFO's reach above the bar, and where it has the setting now
    if (row.modulated)
    {
        const int16_t lo = xOf(row.modLo01);
        const int16_t hi = xOf(row.modHi01);
        API_COLOR(colors[10]);
        rect(lo, barY - 5, hi > lo + 1 ? hi : lo + 2, barY - 2);
        const int16_t m = xOf(row.mod01);
        API_LINE_WIDTH(40);
        line(m, barY - 7, m, barY + kBarH + 2);
    }

    // how far the macros reach
    if (row.hasMacro)
    {
        API_COLOR(colors[9]);
        API_LINE_WIDTH(16);
        const int16_t lo = xOf(row.macroLo01);
        const int16_t hi = xOf(row.macroHi01);
        const int16_t by = barY + kBarH + 14;
        API_BEGIN(LINE_STRIP);
        API_VERTEX2F(lo, by - 4);
        API_VERTEX2F(lo, by);
        API_VERTEX2F(hi, by);
        API_VERTEX2F(hi, by - 4);
        API_END();
    }
}

void cSynthVisual::drawWidget(int16_t x, int16_t y, int16_t w, int16_t h)
{
    API_SCISSOR_XY(x - 4, y - 4);
    API_SCISSOR_SIZE(w + 8, h + 8);

    switch (visual->widget)
    {
        case strSynthVisual::kWidgetEnvelope: drawEnvelope(x, y, w, h); break;
        case strSynthVisual::kWidgetFilter: drawFilter(x, y, w, h); break;
        case strSynthVisual::kWidgetLfo: drawLfo(x, y, w, h); break;
        case strSynthVisual::kWidgetWave: drawWave(x, y, w, h); break;
        case strSynthVisual::kWidgetCustom: drawCustom(x, y, w, h); break;
        default: drawBars(x, y, w, h); break;
    }

    API_SCISSOR_XY(0, 0);
    API_SCISSOR_SIZE(800, 480);
}

void cSynthVisual::drawEnvelope(int16_t x, int16_t y, int16_t w, int16_t h)
{
    const float* env = visual->env;
    const bool hasSustain = env[strSynthVisual::kEnvSustain] >= 0.0f;
    const bool hasDecay = env[strSynthVisual::kEnvDecay] >= 0.0f;
    const float sustain = hasSustain ? env[strSynthVisual::kEnvSustain] : (hasDecay ? 0.0f : 1.0f);

    // each time part gets up to one unit of width, the held part 0.6
    const uint8_t timeParts[4] = { strSynthVisual::kEnvAttack, strSynthVisual::kEnvHold, strSynthVisual::kEnvDecay,
                                   strSynthVisual::kEnvRelease };
    float units = 0.6f;
    for (uint8_t p : timeParts)
        if (env[p] >= 0.0f)
            units += 1.0f;
    const float unitW = (w - 8) / units;

    const int16_t top = y + 12;
    const int16_t bottom = y + h - 12;
    const auto levelY = [&](float l) { return static_cast<int16_t>(bottom - clamp01(l) * (bottom - top)); };

    API_COLOR(colors[8]);
    API_LINE_WIDTH(16);
    line(x, bottom, x + w, bottom);
    line(x, top, x + w, top);

    // corners: start, after attack, after hold, after decay, end of the held part, after release
    int16_t px[6];
    int16_t py[6];
    float cx = x + 4;
    px[0] = static_cast<int16_t>(cx);
    py[0] = bottom;
    const auto seg = [&](uint8_t part) { return env[part] >= 0.0f ? (2.0f + clamp01(env[part]) * (unitW - 2.0f)) : 0.0f; };
    cx += seg(strSynthVisual::kEnvAttack);
    px[1] = static_cast<int16_t>(cx);
    py[1] = top;
    cx += seg(strSynthVisual::kEnvHold);
    px[2] = static_cast<int16_t>(cx);
    py[2] = top;
    cx += seg(strSynthVisual::kEnvDecay);
    px[3] = static_cast<int16_t>(cx);
    py[3] = levelY(sustain);
    cx += unitW * 0.6f;
    px[4] = static_cast<int16_t>(cx);
    py[4] = py[3];
    cx += env[strSynthVisual::kEnvRelease] >= 0.0f ? seg(strSynthVisual::kEnvRelease) : 2.0f;
    px[5] = static_cast<int16_t>(cx);
    py[5] = bottom;

    // CE-CC 1.1.110: the parts' curves (envRise, envFall), a few points each
    const bool linear = visual->envLinear;
    const auto levelAt = [&](int part, float u) -> float
    {
        switch (part)
        {
            case 0: return strSynthVisual::envRise(u, linear);
            case 2: return sustain + (1.0f - sustain) * strSynthVisual::envFall(u, linear);
            case 4: return sustain * strSynthVisual::envFall(u, linear);
            case 1: return 1.0f;
            default: return sustain;
        }
    };
    const auto partVertices = [&](int part, bool first)
    {
        const bool curved = !linear && (part == 0 || part == 2 || part == 4) && px[part + 1] - px[part] > 3;
        const int steps = curved ? 12 : 1;
        for (int i = first ? 0 : 1; i <= steps; i++)
        {
            const float u = static_cast<float>(i) / steps;
            const int16_t vx = static_cast<int16_t>(px[part] + u * (px[part + 1] - px[part]));
            // the ends stay on the corners, so a part with no decay or release still joins up
            const int16_t vy = i == 0 ? py[part] : i == steps ? py[part + 1] : levelY(levelAt(part, u));
            API_VERTEX2F(vx, vy);
        }
    };

    API_COLOR(drawingColor());
    API_LINE_WIDTH(40);
    API_BEGIN(LINE_STRIP);
    for (int part = 0; part < 5; part++)
        partVertices(part, part == 0);
    API_END();

    // the selected setting's part, in the selection colour
    int seg0 = -1;
    switch (visual->envPartOfRow[visual->selectedRow < strSynthVisual::kRows ? visual->selectedRow : 0])
    {
        case strSynthVisual::kEnvAttack: seg0 = 0; break;
        case strSynthVisual::kEnvHold: seg0 = 1; break;
        case strSynthVisual::kEnvDecay: seg0 = 2; break;
        case strSynthVisual::kEnvSustain: seg0 = 3; break;
        case strSynthVisual::kEnvRelease: seg0 = 4; break;
        default: break;
    }
    if (seg0 >= 0)
    {
        API_COLOR(colors[4]);
        API_LINE_WIDTH(48);
        API_BEGIN(LINE_STRIP);
        partVertices(seg0, true);
        API_END();
    }

    API_COLOR(colors[0]);
    API_POINT_SIZE(5 * 16);
    API_BEGIN(FTPOINTS);
    for (int i = 1; i < 5; i++)
        API_VERTEX2F(px[i], py[i]);
    API_END();

    // CE-CC 1.1.101: where the envelope is now, along its part at its level
    if (visual->envStage >= 0 && visual->envStage <= 4)
    {
        const int st = visual->envStage;
        const int16_t dx = static_cast<int16_t>(px[st] + clamp01(visual->envStageFrac) * (px[st + 1] - px[st]));
        const int16_t dy = levelY(visual->envLevel);
        API_COLOR(colors[10]);
        API_LINE_WIDTH(16);
        line(dx, top, dx, bottom);
        API_POINT_SIZE(9 * 16);
        API_BEGIN(FTPOINTS);
        API_VERTEX2F(dx, dy);
        API_END();
    }
}

// CE-CC 1.1.111: a plugin's own drawing (psyn voice_draw), in the editor's colours
// CE-CC 1.1.113: the drawing's colour, brighter (towards the text colour) the harder the last
// note was played, while it sounds
uint32_t cSynthVisual::drawingColor() const
{
    return mixColor(colors[7], colors[0], visual->glow * 0.6f);
}

void cSynthVisual::drawCustom(int16_t x, int16_t y, int16_t w, int16_t h)
{
    static_assert(strSynthVisual::kDrawW == kWidgetW && strSynthVisual::kDrawH == kWidgetH, "the plugin's box");
    // PSYN_COLOR_*: drawing, grid, selected, modulation, dim, text, changed, macro
    static constexpr uint8_t kColorOf[8] = { 7, 8, 4, 10, 1, 0, 5, 9 };
    const auto px = [&](int16_t v) { return static_cast<int16_t>(x + std::clamp<int>(v, -32, w + 32)); };
    const auto py = [&](int16_t v) { return static_cast<int16_t>(y + std::clamp<int>(v, -32, h + 32)); };
    const int count = visual->draw == nullptr ? 0 : std::min<int>(visual->drawCount, strSynthVisual::kDrawMax);
    for (int i = 0; i < count; i++)
    {
        const auto& c = visual->draw[i];
        API_COLOR((c.color & 7) == 0 ? drawingColor() : colors[kColorOf[c.color & 7]]);
        const uint16_t width = c.width == 0 ? 16 : c.width;
        switch (c.op)
        {
            case 1: // line
                API_LINE_WIDTH(width);
                line(px(c.x0), py(c.y0), px(c.x1), py(c.y1));
                break;
            case 2: // filled box
                API_LINE_WIDTH(16);
                API_BEGIN(RECTS);
                API_VERTEX2F(px(c.x0), py(c.y0));
                API_VERTEX2F(px(c.x1), py(c.y1));
                API_END();
                break;
            case 3: // frame
                API_LINE_WIDTH(width);
                API_BEGIN(LINE_STRIP);
                API_VERTEX2F(px(c.x0), py(c.y0));
                API_VERTEX2F(px(c.x1), py(c.y0));
                API_VERTEX2F(px(c.x1), py(c.y1));
                API_VERTEX2F(px(c.x0), py(c.y1));
                API_VERTEX2F(px(c.x0), py(c.y0));
                API_END();
                break;
            case 4: // dot
                API_POINT_SIZE(static_cast<uint16_t>(std::clamp<int>(c.x1, 1, 32) * 16));
                API_BEGIN(FTPOINTS);
                API_VERTEX2F(px(c.x0), py(c.y0));
                API_END();
                break;
            case 5: // a line through points: this one and the TOs after it
            {
                API_LINE_WIDTH(width);
                API_BEGIN(LINE_STRIP);
                API_VERTEX2F(px(c.x0), py(c.y0));
                while (i + 1 < count && visual->draw[i + 1].op == 6)
                {
                    i++;
                    API_VERTEX2F(px(visual->draw[i].x0), py(visual->draw[i].y0));
                }
                API_END();
                break;
            }
            default: break; // a TO on its own, or a later op: nothing
        }
    }
}

void cSynthVisual::drawFilter(int16_t x, int16_t y, int16_t w, int16_t h)
{
    constexpr int kPoints = 96;
    constexpr float kTopDb = 18.0f;
    constexpr float kBottomDb = -36.0f;
    constexpr float kOctaves = 10.0f;

    const float q = 0.5f + clamp01(visual->filterRes01) * 9.5f;
    const float cutoff = clamp01(visual->filterCutoff01);
    const auto yOf = [&](float db)
    {
        float t = (kTopDb - db) / (kTopDb - kBottomDb);
        return static_cast<int16_t>(y + clamp01(t) * h);
    };

    API_COLOR(colors[8]);
    API_LINE_WIDTH(16);
    line(x, yOf(0.0f), x + w, yOf(0.0f));
    const int16_t cx = static_cast<int16_t>(x + cutoff * w);
    line(cx, y, cx, y + h);

    const auto curve = [&](float fc)
    {
        API_BEGIN(LINE_STRIP);
        for (int i = 0; i < kPoints; i++)
        {
            const float pos = static_cast<float>(i) / (kPoints - 1);
            const float r = powf(2.0f, (pos - fc) * kOctaves); // frequency / cutoff
            const float r2 = r * r;
            const float denom = sqrtf((1.0f - r2) * (1.0f - r2) + (r / q) * (r / q));
            float mag;
            switch (visual->filterType)
            {
                case 1: mag = r2 / denom; break;              // high pass
                case 2: mag = (r / q) / denom; break;         // band pass
                case 3: mag = fabsf(1.0f - r2) / denom; break; // notch
                default: mag = 1.0f / denom; break;           // low pass
            }
            const float db = 20.0f * log10f(mag > 1e-6f ? mag : 1e-6f);
            API_VERTEX2F(static_cast<int16_t>(x + pos * w), yOf(db));
        }
        API_END();
    };

    API_COLOR(drawingColor());
    API_LINE_WIDTH(40);
    curve(cutoff);

    // CE-CC 1.1.101: moved by an envelope or LFO: the response now, over the set one
    if (visual->filterMod01 >= 0.0f && fabsf(visual->filterMod01 - cutoff) > 0.002f)
    {
        API_COLOR(colors[10]);
        API_LINE_WIDTH(24);
        curve(clamp01(visual->filterMod01));
    }
}

void cSynthVisual::drawLfo(int16_t x, int16_t y, int16_t w, int16_t h)
{
    constexpr int kPoints = 128;
    const int cycles = strSynthVisual::lfoCycles(visual->lfoRate01);
    const float depth = 0.15f + 0.85f * clamp01(visual->lfoDepth01);
    const int16_t mid = y + h / 2;
    const float amp = (h / 2 - 12) * depth;

    API_COLOR(colors[8]);
    API_LINE_WIDTH(16);
    line(x, mid, x + w, mid);

    API_COLOR(drawingColor());
    API_LINE_WIDTH(40);
    API_BEGIN(LINE_STRIP);
    for (int i = 0; i < kPoints; i++)
    {
        const float t = static_cast<float>(i) / (kPoints - 1) * cycles;
        const int cycle = static_cast<int>(t);
        const float v = strSynthVisual::lfoShapeValue(visual->lfoShape, t - cycle,
                                                      visual->lfoCycleBase + static_cast<uint32_t>(cycle));
        API_VERTEX2F(static_cast<int16_t>(x + static_cast<float>(i) / (kPoints - 1) * w),
                     static_cast<int16_t>(mid - v * amp));
    }
    API_END();

    // CE-CC 1.1.101: where the LFO is now
    if (visual->lfoPos01 >= 0.0f)
    {
        const int16_t px = static_cast<int16_t>(x + clamp01(visual->lfoPos01) * w);
        API_COLOR(colors[10]);
        API_LINE_WIDTH(16);
        line(px, y, px, y + h);
        API_POINT_SIZE(9 * 16);
        API_BEGIN(FTPOINTS);
        API_VERTEX2F(px, static_cast<int16_t>(mid - visual->lfoValue * amp));
        API_END();
    }
}

void cSynthVisual::drawWave(int16_t x, int16_t y, int16_t w, int16_t h)
{
    const int16_t mid = y + h / 2;
    const float amp = h / 2 - 12;

    API_COLOR(colors[8]);
    API_LINE_WIDTH(16);
    line(x, mid, x + w, mid);

    API_COLOR(drawingColor());
    API_LINE_WIDTH(32);
    API_BEGIN(LINE_STRIP);
    for (int i = 0; i < strSynthVisual::kGraphPoints; i++)
    {
        API_VERTEX2F(static_cast<int16_t>(x + static_cast<int32_t>(w) * i / (strSynthVisual::kGraphPoints - 1)),
                     static_cast<int16_t>(mid - visual->wave[i] / 100.0f * amp));
    }
    API_END();
}

void cSynthVisual::drawBars(int16_t x, int16_t y, int16_t w, int16_t h)
{
    int count = 0;
    for (const auto& row : visual->rows)
        if (row.used)
            count++;
    if (count == 0)
        return;

    const int16_t colW = w / strSynthVisual::kRows;
    const int16_t barW = colW - 28;
    const int16_t bottom = y + h - 24;
    const int16_t top = y + 8;

    for (int i = 0; i < strSynthVisual::kRows; i++)
    {
        const auto& row = visual->rows[i];
        if (!row.used || row.textOnly)
            continue;
        const int16_t bx = x + i * colW + 14;
        API_COLOR(colors[3]);
        rect(bx, top, bx + barW, bottom);
        API_COLOR(i == visual->selectedRow ? colors[4] : colors[2]);
        if (row.bipolar)
        {
            const int16_t mid = (top + bottom) / 2;
            const int16_t v = static_cast<int16_t>(bottom - clamp01(row.value01) * (bottom - top));
            rect(bx, v < mid ? v : mid, bx + barW, v < mid ? mid : v);
        }
        else
        {
            rect(bx, static_cast<int16_t>(bottom - clamp01(row.value01) * (bottom - top)), bx + barW, bottom);
        }
        API_COLOR(colors[1]);
        API_CMD_TEXT(bx + barW / 2, bottom + 12, fonts[kFontSmall].handle, OPT_CENTER, row.name, 0);
    }
}
