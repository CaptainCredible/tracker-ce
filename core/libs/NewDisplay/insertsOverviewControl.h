#ifndef LIBS_NEWDISPLAY_INSERTSOVERVIEWCONTROL_H_
#define LIBS_NEWDISPLAY_INSERTSOVERVIEWCONTROL_H_

// CE-CC: the Inserts page's overview, a grid of every channel's insert slots: one row per channel
// (its name on the left), one cell per slot with the effect's short name, coloured by family.
// The selected channel's name and the selected slot are highlighted. Left of the names, each row
// has its channel's level meters: input on top, output below.

#include "displayControls.h"

struct strInsertsOverview
{
    static constexpr uint8_t kRows = 17; // 15 channels (CE-CC: + the line in, + groups G1, G2) and the punch-in rows PFX1, PFX2
    static constexpr uint8_t kCols = 3;
    static constexpr uint8_t kFamilies = 7; // family 0 is an empty slot
    // No member defaults: the one instance is __NOINIT in EXTERNAL_RAM (see strInsertSlot in
    // mtStructs.h). Everything is filled before the control is shown.
    const char* rowName[kRows];
    const char* cell[kRows][kCols];
    uint8_t family[kRows][kCols];
    uint8_t bypassed[kRows][kCols]; // CE-CC 1.1.61: 1: the name in the background colour on an empty slot
    uint8_t selRow, selCol;
    int8_t meter; // 0..100 down the strip on the right (gain reduction), -1: none
    uint8_t inLevel[kRows], outLevel[kRows]; // 0..100 of the row's meters
    uint8_t group[kRows]; // CE-CC 1.1.92: the group bus the row goes to (1 G1, 2 G2), 0 the mix or none
    // CE-CC 1.1.101: the CPU view: each row's and slot's share of the audio time in tenths of a
    // percent. cpuView: the rows' meters show it (Shift + CPU); cpuCells: the slots show it (Shift
    // held). Either way the strip on the right is the total.
    uint8_t cpuView;
    uint8_t cpuCells;
    uint16_t cpuRow[kRows];
    uint16_t cpuCell[kRows][kCols];
    uint16_t cpuTotal;
};

// colors: 0 background, 1 empty slot and empty meter, 2 channel name, 3 selected channel name and
// slot frame, 4 text on a filled slot, 5.. one per family from 1 (kFamilies - 1 of them), then
// input meter, output meter, meter near full scale. The rows fill the height; a strip on the right
// shows meter. The meters take the left kMeterAreaWidth pixels. CE-CC 1.1.92: then the colours of G1
// and G2: a row sent to a group has the group's tag after its name, and the group rows' names are in it.
class cInsertsOverview : public cDisplayControl
{
  public:
    static constexpr uint8_t kColorMeterIn = 5 + strInsertsOverview::kFamilies - 1;
    static constexpr uint8_t kColorMeterOut = kColorMeterIn + 1;
    static constexpr uint8_t kColorMeterHot = kColorMeterIn + 2;
    static constexpr uint8_t kColorGroup1 = kColorMeterIn + 3; // and G2 the next
    static constexpr uint8_t kColorCount = kColorMeterIn + 5;
    static constexpr int16_t kMeterAreaWidth = 198; // the Channel and Slot columns

    cInsertsOverview(strControlProperties* properties = nullptr);
    virtual ~cInsertsOverview() {}

    virtual void update();
    virtual void setStyle(uint32_t style) { this->style = style; }
    virtual void setText(const char* text) { this->text = text; }
    virtual void setValue(int value) { this->value = value; }
    virtual void setColors(const uint32_t* colors) { this->colors = colors; }
    virtual void setData(void* data) { overview = static_cast<strInsertsOverview*>(data); }

  private:
    strInsertsOverview* overview = nullptr;
};

#endif // LIBS_NEWDISPLAY_INSERTSOVERVIEWCONTROL_H_
