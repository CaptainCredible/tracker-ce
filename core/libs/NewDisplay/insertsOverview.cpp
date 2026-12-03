#include "FT812.h"
#include "display.h"
#include "insertsOverviewControl.h"

namespace
{
constexpr int16_t kNameWidth = 30;
constexpr uint8_t kFont = 0; // 14 Regular
} // namespace

cInsertsOverview::cInsertsOverview(strControlProperties* properties)
  : cDisplayControl(controlIdInsertsOverview, 1)
{
    colorsCount = kColorCount;
    if (properties == nullptr)
        return;
    colors = properties->colors;
    overview = static_cast<strInsertsOverview*>(properties->data);
    posX = properties->x;
    posY = properties->y;
    width = properties->w;
    height = properties->h;
    style = properties->style;
}

void cInsertsOverview::update()
{
    if (overview == nullptr || colors == nullptr)
        return;

    constexpr int rows = strInsertsOverview::kRows, cols = strInsertsOverview::kCols;
    const int16_t rowH = height / rows;
    const int16_t cellW = (width - kNameWidth) / cols;
    const strFont& font = fonts[kFont];

    API_SAVE_CONTEXT();

    API_COLOR(colors[0]);
    API_BEGIN(RECTS);
    API_VERTEX2F(posX, posY);
    API_VERTEX2F(posX + width, posY + height);
    API_END();

    // the slots: filled with the family's colour, or the empty colour
    API_BEGIN(RECTS);
    for (int r = 0; r < rows; r++)
    {
        const int16_t y = posY + r * rowH;
        for (int c = 0; c < cols; c++)
        {
            const uint8_t f = overview->family[r][c];
            API_COLOR(f > 0 && f < strInsertsOverview::kFamilies ? colors[4 + f] : colors[1]);
            const int16_t x = posX + kNameWidth + c * cellW;
            API_VERTEX2F(x + 1, y + 1);
            API_VERTEX2F(x + cellW - 2, y + rowH - 2);
        }
    }
    API_END();

    for (int r = 0; r < rows; r++)
    {
        const int16_t y = posY + r * rowH + rowH / 2;
        if (overview->rowName[r] != nullptr)
        {
            API_COLOR(r == overview->selRow ? colors[3] : colors[2]);
            API_CMD_TEXT(posX + 2, y, font.handle, OPT_CENTERY, overview->rowName[r], 0);
        }
        API_COLOR(colors[4]);
        for (int c = 0; c < cols; c++)
        {
            if (overview->family[r][c] == 0 || overview->cell[r][c] == nullptr)
                continue;
            const int16_t x = posX + kNameWidth + c * cellW + cellW / 2;
            API_CMD_TEXT(x, y, font.handle, OPT_CENTER, overview->cell[r][c], 0);
        }
    }

    // the selected slot
    if (overview->selRow < rows && overview->selCol < cols)
    {
        const int16_t x = posX + kNameWidth + overview->selCol * cellW;
        const int16_t y = posY + overview->selRow * rowH;
        API_COLOR(colors[3]);
        API_LINE_WIDTH(24);
        API_BEGIN(LINE_STRIP);
        API_VERTEX2F(x, y);
        API_VERTEX2F(x + cellW - 1, y);
        API_VERTEX2F(x + cellW - 1, y + rowH - 1);
        API_VERTEX2F(x, y + rowH - 1);
        API_VERTEX2F(x, y);
        API_END();
    }

    API_RESTORE_CONTEXT();
}
