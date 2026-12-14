#ifndef LIBS_NEWDISPLAY_SOURCEICONSCONTROL_H_
#define LIBS_NEWDISPLAY_SOURCEICONSCONTROL_H_

// CE-CC: the Global Mixer's Source column: a minijack (line in, value 0) above a microphone (value 1),
// drawn with the display chip's own shapes, the one in use bright inside a cursor box, the other dim.
// colors: [0] the column's background, [1] the panel, [2] the dim icon, [3] the bright icon, [4] the
// cursor.

#include "displayControls.h"

class cSourceIcons : public cDisplayControl
{
  public:
    cSourceIcons(strControlProperties* properties = nullptr);
    virtual ~cSourceIcons() {}

    virtual void update();
    virtual void setStyle(uint32_t style) { this->style = style; }
    virtual void setText(const char* text) { this->text = text; }
    virtual void setValue(int value) { this->value = value; }
    virtual void setColors(const uint32_t* colors) { this->colors = colors; }
    virtual void setData(void* data) { (void)data; }
};

#endif // LIBS_NEWDISPLAY_SOURCEICONSCONTROL_H_
