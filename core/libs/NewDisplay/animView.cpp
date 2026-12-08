#include "FT812.h"
#include "FT81x.h"
#include "animViewControl.h"
#include "display.h"

cAnimView::cAnimView(strControlProperties* properties)
  : cDisplayControl(controlIdAnimView, 1)
{
    colorsCount = 0;
    if (properties == nullptr)
        return;
    view = static_cast<strAnimView*>(properties->data);
    posX = properties->x;
    posY = properties->y;
    width = properties->w;
    height = properties->h;
    style = properties->style;
}

void cAnimView::update()
{
    if (view == nullptr || view->scale == 0)
        return;

    const uint16_t w = view->w * view->scale, h = view->h * view->scale;

    API_SAVE_CONTEXT();
    if (view->fullScreen)
    {
        API_COLOR(0x000000);
        API_BEGIN(RECTS);
        API_VERTEX2F(0, 0);
        API_VERTEX2F(800, 480);
        API_END();
    }
    API_COLOR(0xFFFFFF);
    API_BITMAP_HANDLE(0);
    API_BITMAP_SOURCE(view->address);
    API_BITMAP_LAYOUT(RGB332, view->w, view->h);
    API_BITMAP_LAYOUT_H(0, 0);
    API_BITMAP_SIZE(NEAREST, BORDER, BORDER, w & 511, h & 511);
    API_BITMAP_SIZE_H(w >> 9, h >> 9);
    API_BITMAP_TRANSFORM_A(256 / view->scale);
    API_BITMAP_TRANSFORM_E(256 / view->scale);
    API_BEGIN(BITMAPS);
    API_VERTEX2F(posX + (width - w) / 2, posY + (height - h) / 2);
    API_END();
    API_BITMAP_SIZE_H(0, 0); // as other bitmaps expect
    API_RESTORE_CONTEXT();
}
