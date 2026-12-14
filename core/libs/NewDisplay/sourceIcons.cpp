#include "sourceIconsControl.h"
#include "FT812.h"
#include "display.h"

namespace
{
void rect(int x0, int y0, int x1, int y1, uint16_t round = 16)
{
    API_LINE_WIDTH(round); // RECTS: the corners rounded by the line width (1/16 px)
    API_BEGIN(RECTS);
    API_VERTEX2F(x0, y0);
    API_VERTEX2F(x1, y1);
    API_END();
}

void line(int x0, int y0, int x1, int y1, uint16_t width)
{
    API_LINE_WIDTH(width);
    API_BEGIN(LINES);
    API_VERTEX2F(x0, y0);
    API_VERTEX2F(x1, y1);
    API_END();
}

// A 3.5 mm plug, tip up, its cable going down: tip, two rings (the dark bands between), sleeve, body.
void minijack(int cx, int cy, uint32_t colour, uint32_t panel)
{
    API_COLOR(colour);
    rect(cx - 4, cy - 44, cx + 4, cy - 4, 4 * 16); // the shaft, its tip rounded
    rect(cx - 11, cy - 4, cx + 11, cy + 28, 3 * 16); // the body
    line(cx, cy + 28, cx, cy + 46, 5 * 16);          // the cable
    API_COLOR(panel);
    line(cx - 5, cy - 32, cx + 5, cy - 32, 3 * 16); // the insulating bands
    line(cx - 5, cy - 20, cx + 5, cy - 20, 3 * 16);
    line(cx - 6, cy + 8, cx + 6, cy + 8, 16);       // grip lines on the body
    line(cx - 6, cy + 14, cx + 6, cy + 14, 16);
    line(cx - 6, cy + 20, cx + 6, cy + 20, 16);
}

// A studio microphone: a rounded head with a grille, in a U-shaped holder on a short stand.
void microphone(int cx, int cy, uint32_t colour, uint32_t panel)
{
    API_COLOR(colour);
    // the holder: a U round the lower half of the head
    API_LINE_WIDTH(3 * 16);
    API_BEGIN(LINE_STRIP);
    static const int8_t kU[][2] = { { -18, -12 }, { -18, 0 }, { -16, 8 }, { -11, 14 }, { -5, 17 }, { 0, 18 },
                                    { 5, 17 },    { 11, 14 }, { 16, 8 },  { 18, 0 },   { 18, -12 } };
    for (const auto& p : kU)
        API_VERTEX2F(cx + p[0], cy + p[1]);
    API_END();
    line(cx, cy + 18, cx, cy + 34, 3 * 16);           // the stand
    line(cx - 14, cy + 36, cx + 14, cy + 36, 4 * 16); // its foot
    rect(cx - 10, cy - 42, cx + 10, cy + 6, 10 * 16); // the head
    API_COLOR(panel);
    for (int y = cy - 30; y <= cy - 6; y += 6) // the grille
        line(cx - 9, y, cx + 9, y, 16);
}
} // namespace

cSourceIcons::cSourceIcons(strControlProperties* properties)
  : cDisplayControl(controlIdSourceIcons, 1)
{
    colorsCount = 5;
    if (properties == nullptr)
        return;
    colors = properties->colors;
    posX = properties->x;
    posY = properties->y;
    width = properties->w;
    height = properties->h;
    value = properties->value;
    style = properties->style;
}

void cSourceIcons::update()
{
    if (colors == nullptr)
        return;
    API_SAVE_CONTEXT();
    API_COLOR(colors[0]);
    rect(posX, posY, posX + width, posY + height);
    API_COLOR(colors[1]);
    rect(posX + 10, posY + 11, posX + width - 10, posY + height - 14);

    const int cx = posX + width / 2;
    const int boxH = (height - 25) / 2;
    for (int k = 0; k < 2; k++)
    {
        const int top = posY + 11 + k * boxH, cy = top + boxH / 2;
        const bool on = value == k;
        if (on)
        {
            // the cursor: a rounded box round the one in use
            API_COLOR(colors[4]);
            rect(posX + 16, top + 8, posX + width - 16, top + boxH - 8, 6 * 16);
            API_COLOR(colors[1]);
            rect(posX + 19, top + 11, posX + width - 19, top + boxH - 11, 4 * 16);
        }
        const uint32_t ink = on ? colors[3] : colors[2];
        if (k == 0)
            minijack(cx, cy, ink, colors[1]);
        else
            microphone(cx, cy, ink, colors[1]);
    }
    API_RESTORE_CONTEXT();
}
