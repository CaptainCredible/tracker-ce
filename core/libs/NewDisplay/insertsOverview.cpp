#include "FT812.h"
#include "display.h"
#include "insertsOverviewControl.h"

namespace
{
constexpr int16_t kNameWidth = 30;
constexpr int16_t kMeterWidth = 8; // and a gap of 2 before it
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
    const int16_t cellW = (width - kNameWidth - kMeterWidth - 2) / cols;
    // rows fill the height: row r spans rowTop(r) to rowTop(r + 1)
    auto rowTop = [this](int r) { return static_cast<int16_t>(posY + r * height / strInsertsOverview::kRows); };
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
        const int16_t y = rowTop(r), y2 = rowTop(r + 1);
        for (int c = 0; c < cols; c++)
        {
            const uint8_t f = overview->family[r][c];
            API_COLOR(f > 0 && f < strInsertsOverview::kFamilies ? colors[4 + f] : colors[1]);
            const int16_t x = posX + kNameWidth + c * cellW;
            API_VERTEX2F(x + 1, y + 1);
            API_VERTEX2F(x + cellW - 2, y2 - 2);
        }
    }
    API_END();

    for (int r = 0; r < rows; r++)
    {
        const int16_t y = (rowTop(r) + rowTop(r + 1)) / 2;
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
        const int16_t y = rowTop(overview->selRow), y2 = rowTop(overview->selRow + 1);
        API_COLOR(colors[3]);
        API_LINE_WIDTH(24);
        API_BEGIN(LINE_STRIP);
        API_VERTEX2F(x, y);
        API_VERTEX2F(x + cellW - 1, y);
        API_VERTEX2F(x + cellW - 1, y2 - 1);
        API_VERTEX2F(x, y2 - 1);
        API_VERTEX2F(x, y);
        API_END();
    }

    // the meter strip: empty, then filled from the top
    {
        const int16_t x = posX + width - kMeterWidth;
        API_BEGIN(RECTS);
        API_COLOR(colors[1]);
        API_VERTEX2F(x, posY + 1);
        API_VERTEX2F(x + kMeterWidth - 1, posY + height - 2);
        if (overview->meter > 0)
        {
            const int m = overview->meter > 100 ? 100 : overview->meter;
            API_COLOR(colors[6]); // the dynamics colour
            API_VERTEX2F(x, posY + 1);
            API_VERTEX2F(x + kMeterWidth - 1, posY + 1 + (height - 3) * m / 100);
        }
        API_END();
    }

    API_RESTORE_CONTEXT();
}
