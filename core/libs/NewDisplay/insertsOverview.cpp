#include "FT812.h"
#include "display.h"
#include "insertsOverviewControl.h"

#include <stdio.h>

namespace
{
constexpr int16_t kNameWidth = 42; // "PFX1"
constexpr int16_t kMeterWidth = 8; // and a gap of 2 before it
constexpr uint8_t kFont = 0; // 14 Regular
constexpr uint8_t kHotLevel = 97; // about -1.5 dB on the -48 dB scale
constexpr uint16_t kCpuFull = 250; // CE-CC 1.1.101: a row's bar is full at 25 % of the audio time
constexpr uint16_t kCpuHot = 800;  // the total from 80 %

// tenths of a percent as text: "4.2%", "12%"
void cpuText(uint16_t tenths, char* out, int len)
{
    if (tenths >= 100)
        snprintf(out, len, "%u%%", static_cast<unsigned>((tenths + 5) / 10));
    else
        snprintf(out, len, "%u.%u%%", static_cast<unsigned>(tenths / 10), static_cast<unsigned>(tenths % 10));
}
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
    // the grid sits right of the meters; gridX is where the row names start
    const int16_t gridX = posX + kMeterAreaWidth + 4;
    const int16_t cellW = (posX + width - gridX - kNameWidth - kMeterWidth - 2) / cols;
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
            const int16_t x = gridX + kNameWidth + c * cellW;
            API_VERTEX2F(x + 1, y + 1);
            API_VERTEX2F(x + cellW - 2, y2 - 2);
        }
    }
    API_END();

    const bool cpu = overview->cpuView != 0;
    const bool cpuCells = overview->cpuCells != 0;
    char text[12];

    // CE-CC 1.1.101, the CPU view: each row's share of the audio time, a bar and its number
    if (cpu)
    {
        API_BEGIN(RECTS);
        for (int r = 0; r < rows; r++)
        {
            const int16_t y = rowTop(r) + 3, y2 = rowTop(r + 1) - 4;
            const int16_t x = posX + 2, w = kMeterAreaWidth - 52;
            API_COLOR(colors[1]);
            API_VERTEX2F(x, y);
            API_VERTEX2F(x + w, y2);
            const uint16_t c = overview->cpuRow[r];
            if (c > 0)
            {
                API_COLOR(c >= kCpuFull ? colors[kColorMeterHot] : colors[kColorMeterOut]);
                API_VERTEX2F(x, y);
                API_VERTEX2F(x + w * (c > kCpuFull ? kCpuFull : c) / kCpuFull, y2);
            }
        }
        API_END();
        API_COLOR(colors[2]);
        for (int r = 0; r < rows; r++)
        {
            cpuText(overview->cpuRow[r], text, sizeof(text));
            API_CMD_TEXT(posX + kMeterAreaWidth - 4, (rowTop(r) + rowTop(r + 1)) / 2, font.handle, OPT_CENTERY | OPT_RIGHTX,
                         text, 0);
        }
    }

    // each row's meters: input in the upper half, output in the lower, filling left to right
    if (!cpu)
    {
        API_BEGIN(RECTS);
        for (int r = 0; r < rows; r++)
        {
            const int16_t y = rowTop(r) + 2, y2 = rowTop(r + 1) - 3;
            const int16_t mid = (y + y2) / 2;
            const int16_t x = posX + 2, w = kMeterAreaWidth - 4;
            for (int k = 0; k < 2; k++)
            {
                const int16_t top = k == 0 ? y : mid + 1, bottom = k == 0 ? mid - 1 : y2;
                const uint8_t level = k == 0 ? overview->inLevel[r] : overview->outLevel[r];
                API_COLOR(colors[1]);
                API_VERTEX2F(x, top);
                API_VERTEX2F(x + w, bottom);
                if (level > 0)
                {
                    const int l = level > 100 ? 100 : level;
                    API_COLOR(l >= kHotLevel ? colors[kColorMeterHot]
                                             : colors[k == 0 ? kColorMeterIn : kColorMeterOut]);
                    API_VERTEX2F(x, top);
                    API_VERTEX2F(x + w * l / 100, bottom);
                }
            }
        }
        API_END();
    }

    for (int r = 0; r < rows; r++)
    {
        const int16_t y = (rowTop(r) + rowTop(r + 1)) / 2;
        if (overview->rowName[r] != nullptr)
        {
            const char* name = overview->rowName[r];
            const bool groupRow = name[0] == 'G' && (name[1] == '1' || name[1] == '2') && name[2] == 0;
            API_COLOR(r == overview->selRow ? colors[3]
                      : groupRow           ? colors[kColorGroup1 + (name[1] - '1')]
                                           : colors[2]);
            API_CMD_TEXT(gridX + 2, y, font.handle, OPT_CENTERY, name, 0);
        }
        // CE-CC 1.1.92: where the row goes, if to a group: its tag, in its colour, right of the name
        if (overview->group[r] == 1 || overview->group[r] == 2)
        {
            static const char* const kTags[] = { "G1", "G2" };
            API_COLOR(colors[kColorGroup1 + overview->group[r] - 1]);
            API_CMD_TEXT(gridX + kNameWidth - 3, y, font.handle, OPT_CENTERY | OPT_RIGHTX, kTags[overview->group[r] - 1], 0);
        }
        for (int c = 0; c < cols; c++)
        {
            const bool bypassed = overview->bypassed[r][c] != 0;
            if ((overview->family[r][c] == 0 && !bypassed) || overview->cell[r][c] == nullptr)
                continue;
            // CE-CC 1.1.61: a bypassed slot keeps its name, in the background colour on an empty slot
            API_COLOR(bypassed ? colors[0] : colors[4]);
            if (cpuCells)
            {
                // CE-CC 1.1.102: the slot's share in place of its name (a bypassed slot: nothing)
                if (!bypassed)
                {
                    cpuText(overview->cpuCell[r][c], text, sizeof(text));
                    API_CMD_TEXT(gridX + kNameWidth + c * cellW + cellW / 2, y, font.handle, OPT_CENTER, text, 0);
                }
                continue;
            }
            const int16_t x = gridX + kNameWidth + c * cellW + cellW / 2;
            API_CMD_TEXT(x, y, font.handle, OPT_CENTER, overview->cell[r][c], 0);
        }
    }

    // the selected slot
    if (overview->selRow < rows && overview->selCol < cols)
    {
        const int16_t x = gridX + kNameWidth + overview->selCol * cellW;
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
        if ((cpu || cpuCells) && overview->cpuTotal > 0)
        {
            // CE-CC 1.1.101: the total, filled from the bottom
            const int m = overview->cpuTotal > 1000 ? 1000 : overview->cpuTotal;
            API_COLOR(m >= kCpuHot ? colors[kColorMeterHot] : colors[kColorMeterOut]);
            API_VERTEX2F(x, posY + height - 2 - (height - 3) * m / 1000);
            API_VERTEX2F(x + kMeterWidth - 1, posY + height - 2);
        }
        else if (!cpu && !cpuCells && overview->meter > 0)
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
