#ifndef LIBS_NEWDISPLAY_SYNTHVISUALCONTROL_H_
#define LIBS_NEWDISPLAY_SYNTHVISUALCONTROL_H_

// CE-CC: the visual synth patch editor's screen (instrument editor, Edit Patch): four settings
// down the left, a drawing of the page on the right and a help line (the page buttons' dots
// are the labels' own).
// One control draws all of it, so the screen costs one entry of the display's control table.
// The instrument editor fills strSynthVisual; this only draws it.

#include "displayControls.h"

#include <math.h>

struct strSynthVisual
{
    static constexpr int kRows = 4;
    static constexpr int kGraphPoints = 128;
    static constexpr int kTextLen = 24;
    static constexpr int kHelpLen = 96;

    enum Widget : uint8_t
    {
        kWidgetBars,
        kWidgetEnvelope,
        kWidgetFilter,
        kWidgetLfo,
        kWidgetWave,
        kWidgetCustom, // CE-CC 1.1.111: the plugin draws it (psyn voice_draw)
    };

    // CE-CC 1.1.111: a plugin's drawing command, as psyn's PsynDrawCmd (op 1 line, 2 rect,
    // 3 frame, 4 point, 5 strip, 6 to), in pixels inside the drawing's box
    struct DrawCmd
    {
        uint8_t op;
        uint8_t color;
        uint8_t width;
        uint8_t reserved;
        int16_t x0, y0, x1, y1;
    };
    static constexpr int kDrawMax = 160;
    static constexpr int16_t kDrawW = 376; // the drawing's box
    static constexpr int16_t kDrawH = 306;

    // which part of an envelope a row sets (envPart)
    enum EnvPart : uint8_t
    {
        kEnvNone,
        kEnvAttack,
        kEnvHold,
        kEnvDecay,
        kEnvSustain,
        kEnvRelease,
    };

    struct Row
    {
        char name[kTextLen];
        char value[kTextLen];
        float value01;    // the bar, along the edit curve (0..1)
        float default01;  // the default tick
        float final01;    // with the macros applied
        float macroLo01;  // the reach of the macros on it
        float macroHi01;
        bool used;
        bool textOnly;    // a sample slot: a name and no bar
        bool bipolar;     // the bar grows from the middle
        bool hasDefault;
        bool hasMacro;
        bool changed;     // differs from the saved patch
        bool locked;      // CE-CC 1.1.113: Randomize and Page Rnd leave it (Copy)
        // CE-CC 1.1.101: moved by an envelope or LFO (the editor works it out): its reach and now
        bool modulated;
        float modLo01;
        float modHi01;
        float mod01;
    };

    // the LFO drawing's cycles for a rate (0..1 along its edit curve), and a shape's value (-1..1) at a
    // phase (0..1) of a cycle; the editor's modulation uses the same so its dot sits on the curve
    // CE-CC 1.1.110: an envelope's parts as drawn, u 0..1 along the part. Exponential unless the
    // synth says its envelope is straight: the attack aims past the top (as an analog one does) and
    // bends over, decay and release fall fast then slow (as OXIDE's: exp(-5 u)).
    static float envRise(float u, bool linear)
    {
        u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
        return linear ? u : fminf(1.0f, 1.02f * (1.0f - expf(-3.9318256f * u)));
    }
    static float envFall(float u, bool linear) // 1 at the start of the part, 0 at its end
    {
        u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u);
        return linear ? 1.0f - u : (expf(-5.0f * u) - 0.006737947f) / (1.0f - 0.006737947f);
    }

    static int lfoCycles(float rate01)
    {
        rate01 = rate01 < 0.0f ? 0.0f : (rate01 > 1.0f ? 1.0f : rate01);
        return 1 + static_cast<int>(rate01 * 5.0f + 0.5f);
    }
    static float lfoShapeValue(uint8_t shape, float ph, uint32_t cycle)
    {
        switch (shape)
        {
            case 1: return ph < 0.5f ? (ph * 4.0f - 1.0f) : (3.0f - ph * 4.0f);
            case 2: return ph * 2.0f - 1.0f;
            case 3: return ph < 0.5f ? 1.0f : -1.0f;
            case 4:
            {
                // a held random value each cycle
                uint32_t s = (cycle + 1) * 2654435761u;
                s ^= s >> 13;
                return static_cast<float>(s % 2001) / 1000.0f - 1.0f;
            }
            case 5: return 1.0f - ph * 2.0f;
            default: return sinf(ph * 6.2831853f);
        }
    }

    Row rows[kRows];
    uint8_t selectedRow;

    char pageName[kTextLen];
    char widgetName[kTextLen];
    char help[kHelpLen];

    bool compare; // the saved patch is playing (Insert)

    Widget widget;
    // envelope: 0..1 for each part, -1 where the synth has no such setting
    float env[6];
    uint8_t envPartOfRow[kRows];
    // filter
    float filterCutoff01;
    float filterRes01;
    uint8_t filterType; // 0 low pass, 1 high pass, 2 band pass, 3 notch
    // LFO
    float lfoRate01;
    float lfoDepth01;
    uint8_t lfoShape; // 0 sine, 1 triangle, 2 saw, 3 square, 4 random, 5 ramp down
    // waveform from the synth (voice_render_graph), -100..100
    int8_t wave[kGraphPoints];

    // CE-CC 1.1.101: live modulation, worked out by the editor from the patch and the notes played
    int8_t envStage;    // -1 none; else 0 attack, 1 hold, 2 decay, 3 sustain, 4 release
    float envStageFrac; // 0..1 through it
    float envLevel;     // 0..1
    bool envLinear;     // CE-CC 1.1.110: the page's envelope is straight lines (CHIP), else curves
    float lfoPos01;     // -1 none; else where the LFO is along the drawing
    float lfoValue;     // -1..1
    uint32_t lfoCycleBase; // the LFO's cycle the drawing starts with (a random LFO's values follow it)
    float filterMod01;  // -1 none; else the cutoff now

    // CE-CC 1.1.113: how hard the last note was played, while it sounds (0..1): the drawing
    // brightens with it
    float glow;

    // CE-CC 1.1.111: a custom drawing (the editor's buffer, in external RAM)
    const DrawCmd* draw;
    uint16_t drawCount;

    // CE-CC 1.1.115: list mode (the macros page, laid out as the classic editor's): a list of
    // lines on the left and, for a line that picks from a list, that list on the right (else the
    // drawing); Left / Right move between them
    struct ListLine
    {
        char name[kTextLen];
        char value[kTextLen];
        float bar01;   // kind 1, 2
        uint8_t kind;  // 0 text, 1 bar, 2 bar from the middle
        bool dim;      // nothing set
    };
    static constexpr int kListLines = 13;
    static constexpr int kPickLines = 12;
    bool listMode;
    ListLine list[kListLines];
    uint8_t listCount;
    uint8_t listSel;
    bool focusRight;
    char pick[kPickLines][kTextLen]; // the window of the right list
    uint8_t pickCount;               // lines in the window; 0 shows the drawing
    int8_t pickSel;                  // the chosen one within the window, -1 none
    uint16_t pickFirst;              // the window's first line, of
    uint16_t pickTotal;

    // the timing readout (Config > General > Synth editor debug)
    bool showDebug;
    char debug[64];
    uint16_t drawUs;   // written by the control: building its picture
    uint16_t listBytes; // and the picture's size, as last drawn
};

class cSynthVisual : public cDisplayControl
{
  public:
    // colors: 0 text, 1 dim text, 2 bar, 3 bar background, 4 selection frame, 5 changed (gold),
    // 6 panel background, 7 drawing, 8 grid, 9 macro, 10 modulation
    static constexpr int kColorsCount = 11;

    cSynthVisual(strControlProperties* properties = nullptr);
    virtual ~cSynthVisual() {}

    virtual void update();
    virtual void setStyle(uint32_t style) { this->style = style; }
    virtual void setText(const char* text) { this->text = text; }
    virtual void setValue(int value) { this->value = value; }
    virtual void setColors(const uint32_t* colors) { this->colors = colors; }
    virtual void setData(void* data) { visual = static_cast<strSynthVisual*>(data); }

  private:
    strSynthVisual* visual = nullptr;

    void drawRows();
    void drawList();
    void drawPick(int16_t x, int16_t y, int16_t w, int16_t h);
    void drawRow(const strSynthVisual::Row& row, int16_t y, bool selected);
    void drawWidget(int16_t x, int16_t y, int16_t w, int16_t h);
    void drawEnvelope(int16_t x, int16_t y, int16_t w, int16_t h);
    void drawFilter(int16_t x, int16_t y, int16_t w, int16_t h);
    void drawLfo(int16_t x, int16_t y, int16_t w, int16_t h);
    void drawWave(int16_t x, int16_t y, int16_t w, int16_t h);
    void drawCustom(int16_t x, int16_t y, int16_t w, int16_t h);
    uint32_t drawingColor() const;
    void drawBars(int16_t x, int16_t y, int16_t w, int16_t h);
};

#endif // LIBS_NEWDISPLAY_SYNTHVISUALCONTROL_H_
