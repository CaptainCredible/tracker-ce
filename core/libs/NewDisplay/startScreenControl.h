#ifndef LIBS_STARTSCREEN_CONTROL_H_
#define LIBS_STARTSCREEN_CONTROL_H_

#include "displayControls.h"

//--------------------------------------------------------------------
//--------------------------------------------------------------------
//--------------------------------------------------------------------
// CE-CC: Captain Credible's splash's opacity (0..255) on the start screen; the interface fades it in
// before the project loads (refresh the control after a change). No Polyend logo here: the Mini
// shows its own before the firmware's start screen.
extern uint8_t startScreenSplashLevel;
// CE-CC: the splash's rainbow copies, behind its lettering and stepping down and to the right. They
// grow with the loading progress instead of a bar: startScreenTrail copies (up to kStartScreenTrailMax),
// their colours starting at startScreenHue (0..255 round the rainbow), which the interface turns.
constexpr int kStartScreenTrailMax = 24;
extern uint8_t startScreenTrail;
extern uint8_t startScreenHue;

class cStartScreen : public cDisplayControl
{
  public:
    cStartScreen(strControlProperties* properties = nullptr);
    virtual ~cStartScreen();

    virtual void update();

    virtual void setStyle(uint32_t style);
    virtual void setText(const char* text);
    virtual void setValue(int value);
    virtual void setColors(const uint32_t* colors);
    virtual void setData(void* data);

    char* data;

    uint8_t dots;
    uint16_t textStyle;
    int16_t textFont;
};

#endif
