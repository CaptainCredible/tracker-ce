
#include "FT812.h"

#include "display.h"
#include "displayControls.h"
#include "startScreenControl.h"
#include "images/cc_splash_ink.h"

//--------------------------------------------------------------------------------
//--------------------------------------------------------------------------------
//--------------------------------------------------------------------------------
uint8_t startScreenLogoLevel = 255;
uint8_t startScreenSplashLevel = 0;
uint8_t startScreenTrail = 0;
uint8_t startScreenHue = 0;

namespace
{
constexpr int kTrailStep = 2;    // pixels down and right per copy
constexpr int kTrailHueStep = 11; // round the rainbow from one copy to the next (0..255 a turn)

// Full saturation round the colour wheel; hue 0..255.
uint32_t rainbow(uint8_t hue)
{
    const int sector = hue * 6 / 256;
    const uint8_t up = static_cast<uint8_t>((hue * 6) & 0xFF), down = static_cast<uint8_t>(255 - up);
    uint8_t r, g, b;
    switch (sector)
    {
        case 0: r = 255, g = up, b = 0; break;
        case 1: r = down, g = 255, b = 0; break;
        case 2: r = 0, g = 255, b = up; break;
        case 3: r = 0, g = down, b = 255; break;
        case 4: r = up, g = 0, b = 255; break;
        default: r = 255, g = 0, b = down; break;
    }
    return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;
}
} // namespace

cStartScreen::cStartScreen(strControlProperties* properties)
  : cDisplayControl(controlIdStartScreen, 1)
{
    colorsCount = 2;
    colors = display.getTheme().startScreenColors;

    if (properties == nullptr)
    {
        posX = 0;
        posY = 0;
        text = nullptr;
        data = nullptr;
        value = 0;
        width = 0;
        height = 0;
        style = 0;
        return;
    }

    colors = (properties->colors == nullptr) ? colors : properties->colors;

    posX = properties->x;
    posY = properties->y;

    text = properties->text;
    value = properties->value;

    width = properties->w;
    height = properties->h;

    data = (char*)(properties->data);

    setStyle(properties->style);
}

cStartScreen::~cStartScreen()
{
}

//--------------------------------------------------------------------------------
//--------------------------------------------------------------------------------
//--------------------------------------------------------------------------------
void cStartScreen::setStyle(uint32_t style)
{
    this->style = style;

    textStyle = (style & controlStyleCenterX ? OPT_CENTERX : 0) |
                (style & controlStyleCenterY ? OPT_CENTERY : 0) |
                (style & controlStyleRightX ? OPT_RIGHTX : 0);

    textFont = FONT_INDEX_FROM_STYLE;
    textFont = (textFont >= 0) ? textFont : 0;
    textFont = fonts[textFont].handle;
}

void cStartScreen::setText(const char* text)
{
    this->text = text;
}

void cStartScreen::setValue(int value)
{
    this->value = value;
}

void cStartScreen::setColors(const uint32_t* colors)
{
    this->colors = colors;
}

void cStartScreen::setData(void* data)
{
    data = (char*)(data);
}

//--------------------------------------------------------------------------------
//--------------------------------------------------------------------------------
//--------------------------------------------------------------------------------
void cStartScreen::update()
{
#define bitmap_index 0

    API_SAVE_CONTEXT();
    if (startScreenLogoLevel > 0)
    {
        // API_BITMAP_HANDLE(0);
        API_COLOR_A(startScreenLogoLevel);
        API_BITMAP_SOURCE(bitmaps[bitmap_index].address);
        API_BITMAP_LAYOUT(
          bitmaps[bitmap_index].format, bitmaps[bitmap_index].linestride, bitmaps[bitmap_index].height);
        API_BITMAP_SIZE(
          NEAREST, BORDER, BORDER, bitmaps[bitmap_index].width, bitmaps[bitmap_index].height);

        API_BEGIN(BITMAPS);
        API_VERTEX2F((800 / 2) - (bitmaps[bitmap_index].width / 2), 100);
        API_END();
    }

    // CE-CC: the rainbow copies behind the splash's lettering, farthest first. Only the box around the
    // lettering is drawn (its black is transparent: an L8 bitmap's value is its alpha), so each copy
    // costs the chip a small bitmap, not the full screen.
    if (startScreenSplashLevel > 0 && startScreenTrail > 0)
    {
        const int trail = startScreenTrail > kStartScreenTrailMax ? kStartScreenTrailMax : startScreenTrail;
        API_COLOR_A(startScreenSplashLevel);
        API_BITMAP_SOURCE(splashRamAddress + cc_splash_800x480_ink_y * 800u + cc_splash_800x480_ink_x);
        API_BITMAP_LAYOUT(L8, 800, cc_splash_800x480_ink_h);
        API_BITMAP_LAYOUT_H(0, 0);
        API_BITMAP_SIZE(NEAREST, BORDER, BORDER, cc_splash_800x480_ink_w, cc_splash_800x480_ink_h);
        API_BITMAP_SIZE_H(0, 0);
        API_BEGIN(BITMAPS);
        for (int i = trail; i >= 1; i--)
        {
            API_COLOR(rainbow(static_cast<uint8_t>(startScreenHue + i * kTrailHueStep)));
            API_VERTEX2F(cc_splash_800x480_ink_x + i * kTrailStep, cc_splash_800x480_ink_y + i * kTrailStep);
        }
        API_END();
        API_COLOR(0xFFFFFF);
    }

    // CE-CC: Captain Credible's splash, fading in over the logo (display.cpp unpacked it at boot)
    if (startScreenSplashLevel > 0)
    {
        API_COLOR_A(startScreenSplashLevel);
        API_CMD_SETBITMAP(splashRamAddress, L8, 800, 480);
        API_BEGIN(BITMAPS);
        API_VERTEX2F(0, 0);
        API_END();
        API_BITMAP_LAYOUT_H(0, 0); // SETBITMAP set the high bits for 800 wide
        API_BITMAP_SIZE_H(0, 0);
    }
    API_COLOR_A(255);

    // CE-CC: no loading bar; the splash's rainbow copies show the progress.
    uint16_t textX = posX + (width / 2);
    uint16_t textY = posY + ((2 * height) / 7);

    API_COLOR(colors[0]);
    if (text != nullptr)
    {
        API_CMD_TEXT(textX, textY, textFont, OPT_CENTER, text);
    }
    if (data != nullptr)
    {
        API_CMD_TEXT(10, 457, textFont, 0, "v");
        API_CMD_TEXT(22, 457, textFont, 0, data);
    }

    API_RESTORE_CONTEXT();
}
