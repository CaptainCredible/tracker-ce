#ifndef LIBS_NEWDISPLAY_ANIMVIEWCONTROL_H_
#define LIBS_NEWDISPLAY_ANIMVIEWCONTROL_H_

// CE-CC: an effect animation's frame (libs/anim, kW x kH RGB332 in the display chip's memory at
// address), drawn scale times larger with nearest sampling: the chunky pixels cost the chip
// nothing. Full screen, it first covers the whole screen in black. The frame's pixels change
// without the control being refreshed (interface/core/animPlayer writes them into the chip).

#include "displayControls.h"

struct strAnimView
{
    uint32_t address; // in the chip's memory
    uint16_t w, h;    // the frame's pixels
    uint8_t scale;
    bool fullScreen;
};

class cAnimView : public cDisplayControl
{
  public:
    cAnimView(strControlProperties* properties = nullptr);
    virtual ~cAnimView() {}

    virtual void update();
    virtual void setStyle(uint32_t style) { this->style = style; }
    virtual void setText(const char* text) { this->text = text; }
    virtual void setValue(int value) { this->value = value; }
    virtual void setColors(const uint32_t* colors) { this->colors = colors; }
    virtual void setData(void* data) { view = static_cast<strAnimView*>(data); }

  private:
    strAnimView* view = nullptr;
};

#endif // LIBS_NEWDISPLAY_ANIMVIEWCONTROL_H_
