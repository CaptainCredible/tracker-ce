// Master screen, Inserts page: the insert slots of every channel.
// Ported from Tracker Enhanced (github.com/llozd/tracker-enhanced, MIT). Here the slots live in
// mtInsertSlots, saved beside the project in an "inserts" file (FileManager/InsertsFile).

#include "masterParams/masterParams.h"

#include <cr_section_macros.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "core/interfacePopups.h"
#include "fileManager.h"
#include "Platform.h"
#include "eqCurveControl.h"
#include "insertsOverviewControl.h"
#include "fx/insertChannels.h"
#include "fx/insertFx.h"
#include "mtAudioEngine.h"

namespace
{
constexpr int kParamsPerPage = 4;
constexpr uint8_t kPlaceChannel = 0, kPlaceSlot = 1, kPlaceEffect = 2, kPlacePage = 3,
                  kPlaceFirstParam = 4, kPlaces = 8;

__NOINIT(EXTERNAL_RAM) char labelText[kPlaces][24];
__NOINIT(EXTERNAL_RAM) char valueText[kPlaces][24];
__NOINIT(EXTERNAL_RAM) strEqCurve eqCurve;
uint32_t eqColors[4];
__NOINIT(EXTERNAL_RAM) strInsertsOverview overview;
uint32_t overviewColors[cInsertsOverview::kColorCount];

// The overview's rows, and the Channel picker's order: Master first, then the tracks, then the synths.
constexpr uint8_t kMasterChannel = kInsertChannels - 1;
constexpr const char* kRowNames[kInsertChannels] = { "M",  "1",  "2",  "3",  "4",  "5",
                                                     "6",  "7",  "8",  "S1", "S2", "S3" };
static_assert(kInsertChannels == strInsertsOverview::kRows && kInsertSlots == strInsertsOverview::kCols);

int pickerPosOfChannel(uint8_t ch)
{
    return ch == kMasterChannel ? 0 : ch + 1;
}

uint8_t channelAtPickerPos(int pos)
{
    return pos == 0 ? kMasterChannel : static_cast<uint8_t>(pos - 1);
}

// The overview's rows run the other way: Master at the bottom, the last synth at the top, so the
// big + key goes up the grid.
uint8_t overviewRowOfPickerPos(int pos)
{
    return static_cast<uint8_t>(kInsertChannels - 1 - pos);
}

// The frame: around a column, but only around the label under the overview (Channel to Page).
const uint16_t kFramePlaces[8][4] = {
    { 0 + 1, 424, 800 / 8 - 3, 54 },
    { (800 / 8) * 1 + 1, 424, 800 / 8 - 3, 54 },
    { (800 / 8) * 2 + 1, 424, 800 / 8 - 3, 54 },
    { (800 / 8) * 3 + 1, 424, 800 / 8 - 3, 54 },
    { (800 / 8) * 4 + 1, 31, 800 / 8 - 3, 391 },
    { (800 / 8) * 5 + 1, 31, 800 / 8 - 3, 391 },
    { (800 / 8) * 6 + 1, 31, 800 / 8 - 3, 391 },
    { (800 / 8) * 7 + 1, 31, 800 / 8 - 3, 391 },
};

constexpr float kMeterFloorDb = -48.0f;
constexpr float kMaxReductionDb = 24.0f;
constexpr uint32_t kMeterIntervalMs = 40;
float inMeter[kInsertChannels], outMeter[kInsertChannels]; // 0..100 of each channel's meter
uint32_t lastMeterMs = 0;

int toBar(float peak)
{
    if (peak <= 0.0f)
        return 0;
    const float db = 20.0f * std::log10(peak);
    const float v = (db - kMeterFloorDb) / -kMeterFloorDb;
    return static_cast<int>(100.0f * (v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v));
}

// Effect types in picker order: grouped by family, then by ID; Cassette comes last, after Reverb,
// so the big + key reaches it in one press (Off is first, for the big - key).
insertfx::Type pickerOrder[insertfx::kTypeCount];

void buildPickerOrder()
{
    int n = 0;
    for (int f = 0; f < insertfx::kFamilyCount; f++)
    {
        for (int t = 0; t < insertfx::kTypeCount; t++)
        {
            if (t != insertfx::kCassette && insertfx::describe(static_cast<insertfx::Type>(t)).family == f)
                pickerOrder[n++] = static_cast<insertfx::Type>(t);
        }
    }
    pickerOrder[n++] = insertfx::kCassette;
}

// The Mini's big +/- keys turn the encoder by 10; on the effect they jump to the ends of the list.
constexpr int16_t kJumpStep = 10;

int pickerIndexOf(uint8_t type)
{
    for (int i = 0; i < insertfx::kTypeCount; i++)
    {
        if (pickerOrder[i] == type)
            return i;
    }
    return 0;
}

const char* channelName(uint8_t ch, char* buf, size_t size)
{
    if (ch < kSampleTracks)
        snprintf(buf, size, "Track %d", ch + 1);
    else if (ch < kInsertChannels - 1)
        snprintf(buf, size, "Synth %d", ch - kSampleTracks + 1);
    else
        snprintf(buf, size, "Master");
    return buf;
}

int pageCount(const insertfx::Desc& d)
{
    return d.count == 0 ? 1 : (d.count + kParamsPerPage - 1) / kParamsPerPage;
}

void formatValue(const insertfx::ParamDesc& p, int16_t v, char* buf, size_t size)
{
    v = v < p.min ? p.min : v > p.max ? p.max : v;
    switch (p.format)
    {
        case insertfx::kFormatPercent: snprintf(buf, size, "%d%%", (v * 100 + 63) / 127); break;
        case insertfx::kFormatEnum: snprintf(buf, size, "%s", p.names ? p.names[v - p.min] : ""); break;
        default: snprintf(buf, size, "%d%s%s", v, p.unit ? " " : "", p.unit ? p.unit : ""); break;
    }
}

void setInsertsButtons();
} // namespace

strEqCurve* insertsEqCurveData()
{
    return &eqCurve;
}

strInsertsOverview* insertsOverviewData()
{
    return &overview;
}

void cMasterParams::switchToInserts()
{
    static bool pickerReady = false;
    if (!pickerReady)
    {
        buildPickerOrder();
        pickerReady = true;
    }

    keyboardManager.deactivateKeyboard();
    displayType = displayMode::inserts;
    isDelayScreen = false;
    isReverbScreen = false;
    isLimiterScreen = false;
    isEqualizerScreen = false;

    setInsertsButtons();
    showInsertsScreen();
}

void cMasterParams::showInsertsScreen()
{
    display.setControlHide(delayPingpongEnableList);
    display.setControlHide(delaySyncEnableList);
    display.setControlHide(delaySyncRateList);
    display.setControlHide(limiterSidechainList);
    display.setControlHide(saturationList);

    titleBar->show();
    titleBar->setTitle("Inserts");

    resizeToDefaultMaster();
    resizeBarControl(displayMode::masterValues);

    for (uint8_t i = 0; i < kPlaces; i++)
    {
        display.setControlValue(label[i], 1);
        display.setControlStyle2(label[i],
                                 controlStyleCenterX | controlStyleCenterY | controlStyleFont2);
        display.setControlShow(label[i]);
        display.setControlHide(trackNameLabel[i]);
        display.refreshControl(trackNameLabel[i]);
        display.setControlHide(trackVolumeBar[i]);
        display.refreshControl(trackVolumeBar[i]);
    }
    for (auto& cover : blankSpaceCover)
    {
        display.setControlHide(cover);
        display.refreshControl(cover);
    }
    display.setControlValue(bgLabel, 255);
    display.refreshControl(bgLabel);

    if (insertsOverviewControl >= 0)
    {
        const auto& theme = display.getTheme();
        overviewColors[0] = theme.activeBarColors[4];
        overviewColors[1] = theme.frameColors[1];
        overviewColors[2] = theme.inactiveLabelsColors[0];
        overviewColors[3] = theme.frameColors[0];
        overviewColors[4] = 0x101010;
        overviewColors[5] = 0x4FA8E8;  // EQ
        overviewColors[6] = 0xF0A030;  // dynamics
        overviewColors[7] = 0xE8505B;  // drive
        overviewColors[8] = 0xE0C050;  // colour
        overviewColors[9] = 0xA080E8;  // motion
        overviewColors[10] = 0x40C8A8; // space
        overviewColors[cInsertsOverview::kColorMeterIn] = (theme.green >> 1) & 0x7F7F7F; // dimmer
        overviewColors[cInsertsOverview::kColorMeterOut] = theme.green;
        overviewColors[cInsertsOverview::kColorMeterHot] = theme.red;
        // start the meters from silence, not from whatever peaked while the page was closed
        for (int ch = 0; ch < kInsertChannels; ch++)
        {
            float in, out;
            insertfx::takeLevels(static_cast<insertfx::ChannelId>(ch), in, out);
            inMeter[ch] = outMeter[ch] = 0.0f;
        }
        memset(overview.inLevel, 0, sizeof(overview.inLevel));
        memset(overview.outLevel, 0, sizeof(overview.outLevel));
        display.setControlColors(insertsOverviewControl, overviewColors);
        display.setControlShow(insertsOverviewControl);
    }

    setFramePlaces(kPlaces, selectedPlaceInserts);
    for (uint8_t i = 0; i < kPlaces; i++)
    {
        frameData.places[i] = &kFramePlaces[i][0];
    }

    showInsertsValues();
    display.synchronizeRefresh();
    lightUpPadBoard();
}

void cMasterParams::showInsertsValues()
{
    const strInsertSlot& slot = mtInsertSlots[insertsChannel][insertsSlot];
    const insertfx::Desc& d = insertfx::describe(static_cast<insertfx::Type>(slot.type));
    const int pages = pageCount(d);
    if (insertsPage >= pages)
        insertsPage = pages - 1;

    snprintf(labelText[kPlaceChannel], sizeof(labelText[0]), "Channel");
    channelName(insertsChannel, valueText[kPlaceChannel], sizeof(valueText[0]));
    snprintf(labelText[kPlaceSlot], sizeof(labelText[0]), "Slot");
    snprintf(valueText[kPlaceSlot], sizeof(valueText[0]), "%d", insertsSlot + 1);
    snprintf(labelText[kPlaceEffect], sizeof(labelText[0]), "Effect");
    snprintf(valueText[kPlaceEffect], sizeof(valueText[0]), "%s", d.name);
    snprintf(labelText[kPlacePage], sizeof(labelText[0]), "Page");
    snprintf(valueText[kPlacePage], sizeof(valueText[0]), "%d/%d", insertsPage + 1, pages);

    for (int i = 0; i < kParamsPerPage; i++)
    {
        const int param = insertsPage * kParamsPerPage + i;
        char* lt = labelText[kPlaceFirstParam + i];
        char* vt = valueText[kPlaceFirstParam + i];
        if (param < d.count)
        {
            snprintf(lt, sizeof(labelText[0]), "%s", d.p[param].label);
            formatValue(d.p[param], slot.params[param], vt, sizeof(valueText[0]));
        }
        else
        {
            lt[0] = ' ';
            lt[1] = 0;
            vt[0] = ' ';
            vt[1] = 0;
        }
    }

    for (uint8_t i = 0; i < kPlaces; i++)
    {
        display.setControlText(label[i], labelText[i]);
        display.setControlText2(label[i], valueText[i]);
        display.refreshControl(label[i]);
    }

    // Bars: parameter positions; an EQ draws its curve. The levels and gain reduction are in the overview.
    const uint32_t shadow = display.getTheme().bottomScreenShadow > 0 ? controlStyleBottomShadow : 0;
    const uint32_t gradient = display.getTheme().barShadow > 0 ? controlStyleGradient : 0;
    const bool eq = insertfx::isEq(static_cast<insertfx::Type>(slot.type));
    const bool dynamics = insertfx::isDynamics(static_cast<insertfx::Type>(slot.type));
    for (uint8_t i = 0; i < kPlaces; i++)
    {
        // the overview covers Channel to Page: its meters are the levels, its strip the gain reduction
        bool show = false;
        if (i >= kPlaceFirstParam)
            show = !eq && insertsPage * kParamsPerPage + (i - kPlaceFirstParam) < d.count;
        display.setControlStyle(barControl[i],
                                (i == kPlaceEffect ? controlStyleReverse_0_100 : controlStyleValue_0_100) |
                                  controlStyleBackground | shadow | gradient);
        barData[i].value = i <= kPlaceSlot   ? display.getTheme().green
                           : i == kPlaceEffect ? display.getTheme().cyan
                                               : display.getTheme().white;
        if (i >= kPlaceFirstParam && show)
        {
            const int param = insertsPage * kParamsPerPage + (i - kPlaceFirstParam);
            const insertfx::ParamDesc& p = d.p[param];
            const int v = std::clamp<int>(slot.params[param], p.min, p.max);
            display.setControlValue(barControl[i], p.max > p.min ? (v - p.min) * 100 / (p.max - p.min) : 0);
        }
        if (show)
            display.setControlShow(barControl[i]);
        else
            display.setControlHide(barControl[i]);
        display.refreshControl(barControl[i]);
    }

    if (eq && eqCurveControl >= 0)
    {
        insertfx::Slot fx;
        fx.type = static_cast<insertfx::Type>(slot.type);
        memcpy(fx.params, slot.params, sizeof(fx.params));
        eqCurve.count = strEqCurve::kMaxPoints;
        for (int k = 0; k < eqCurve.count; k++)
        {
            const float hz = 20.0f * std::pow(1000.0f, static_cast<float>(k) / (eqCurve.count - 1));
            const float db = insertfx::responseDb(fx, hz);
            eqCurve.tenthsDb[k] = static_cast<int16_t>(std::clamp(db, -30.0f, 30.0f) * 10.0f);
        }
        const auto& theme = display.getTheme();
        eqColors[0] = theme.patternTrackerColors[2]; // the note colour
        eqColors[1] = theme.frameColors[1];
        eqColors[2] = theme.activeBarColors[4];
        eqColors[3] = theme.activeLabelsColors[0];
        display.setControlColors(eqCurveControl, eqColors);
        display.setControlShow(eqCurveControl);
        display.refreshControl(eqCurveControl);
    }
    else if (eqCurveControl >= 0)
    {
        display.setControlHide(eqCurveControl);
        display.refreshControl(eqCurveControl);
    }

    if (insertsOverviewControl >= 0)
    {
        for (int row = 0; row < kInsertChannels; row++)
        {
            const int pos = kInsertChannels - 1 - row; // see overviewRowOfPickerPos
            const uint8_t ch = channelAtPickerPos(pos);
            overview.rowName[row] = kRowNames[pos];
            for (int s = 0; s < strInsertsOverview::kCols; s++)
            {
                const uint8_t type = mtInsertSlots[ch][s].type;
                const insertfx::Desc& od = insertfx::describe(static_cast<insertfx::Type>(type));
                const bool on = type != insertfx::kOff && type < insertfx::kTypeCount;
                overview.cell[row][s] = od.abbr;
                overview.family[row][s] = on ? static_cast<uint8_t>(od.family) : 0;
            }
        }
        overview.selRow = overviewRowOfPickerPos(pickerPosOfChannel(insertsChannel));
        overview.selCol = insertsSlot;
        overview.meter = dynamics ? 0 : -1;
        display.refreshControl(insertsOverviewControl);
    }

    if (selectedPlaceInserts >= kPlaces)
        selectedPlaceInserts = kPlaceEffect;
    display.setControlValue(frameControl, selectedPlaceInserts);
    display.setControlShow(frameControl);
    display.refreshControl(frameControl);
}

void cMasterParams::insertsRefreshMeters()
{
    const uint32_t now = platform->getTimer()->millis();
    if (now - lastMeterMs < kMeterIntervalMs)
        return;
    lastMeterMs = now;

    if (insertsOverviewControl < 0)
        return;

    // Every channel's levels: the audio side measures them all the time, so this only reads them.
    bool changed = false;
    for (int row = 0; row < kInsertChannels; row++)
    {
        const uint8_t ch = channelAtPickerPos(kInsertChannels - 1 - row); // see overviewRowOfPickerPos
        float in = 0.0f, out = 0.0f;
        insertfx::takeLevels(static_cast<insertfx::ChannelId>(ch), in, out);
        // peak hold with a quick release, like a VU's ballistics
        inMeter[ch] = std::max(static_cast<float>(toBar(in)), inMeter[ch] * 0.85f);
        outMeter[ch] = std::max(static_cast<float>(toBar(out)), outMeter[ch] * 0.85f);
        const uint8_t inLevel = static_cast<uint8_t>(inMeter[ch]);
        const uint8_t outLevel = static_cast<uint8_t>(outMeter[ch]);
        if (inLevel != overview.inLevel[row] || outLevel != overview.outLevel[row])
        {
            overview.inLevel[row] = inLevel;
            overview.outLevel[row] = outLevel;
            changed = true;
        }
    }

    const strInsertSlot& slot = mtInsertSlots[insertsChannel][insertsSlot];
    if (insertfx::isDynamics(static_cast<insertfx::Type>(slot.type)))
    {
        const auto id = static_cast<insertfx::ChannelId>(insertsChannel);
        const float gr = insertfx::gainReductionDb(id, insertsSlot);
        const int8_t meter = static_cast<int8_t>(std::min(gr / kMaxReductionDb, 1.0f) * 100.0f);
        if (meter != overview.meter)
        {
            overview.meter = meter;
            changed = true;
        }
    }

    // one redraw for all of it, and none while everything is silent
    if (changed)
        display.refreshControl(insertsOverviewControl);
}

void cMasterParams::hideInsertsControls()
{
    if (insertsOverviewControl >= 0)
    {
        display.setControlHide(insertsOverviewControl);
        display.refreshControl(insertsOverviewControl);
    }
    if (eqCurveControl >= 0)
    {
        display.setControlHide(eqCurveControl);
        display.refreshControl(eqCurveControl);
    }
}

void cMasterParams::insertsSelect(uint8_t place)
{
    if (place >= kPlaces)
        return;
    // Only the frame moves; a full redraw here costs one screen swap per control
    selectedPlaceInserts = place;
    display.setControlValue(frameControl, selectedPlaceInserts);
    display.refreshControl(frameControl);
    display.synchronizeRefresh();
}

// The Page button: the next page of the effect's parameters, back to the first after the last.
void cMasterParams::insertsNextPage()
{
    const strInsertSlot& slot = mtInsertSlots[insertsChannel][insertsSlot];
    const int pages = pageCount(insertfx::describe(static_cast<insertfx::Type>(slot.type)));
    if (pages <= 1)
        return;
    insertsPage = static_cast<uint8_t>((insertsPage + 1) % pages);
    showInsertsValues();
    display.synchronizeRefresh();
}

// The arrows move around the overview: up/down through the channels (up is towards Synth 3, the top
// row), left/right through the slots. They stop at the edges.
void cMasterParams::insertsNavigate(int8_t channelStep, int8_t slotStep)
{
    const int pos = pickerPosOfChannel(insertsChannel) + channelStep;
    const int s = insertsSlot + slotStep;
    if (pos < 0 || pos >= kInsertChannels || s < 0 || s >= kInsertSlots)
        return;
    insertsChannel = channelAtPickerPos(pos);
    insertsSlot = static_cast<uint8_t>(s);
    insertsPage = 0;
    showInsertsValues();
    display.synchronizeRefresh();
}

void cMasterParams::insertsChange(int16_t value)
{
    strInsertSlot slot = mtInsertSlots[insertsChannel][insertsSlot];
    const insertfx::Desc& d = insertfx::describe(static_cast<insertfx::Type>(slot.type));

    switch (selectedPlaceInserts)
    {
        case kPlaceChannel:
        {
            // Master, Track 1-8, Synth 1-3; the big +/- keys jump to the last synth and to Master.
            int pos = pickerPosOfChannel(insertsChannel) + (value > 0 ? 1 : -1);
            if (value >= kJumpStep)
                pos = kInsertChannels - 1;
            else if (value <= -kJumpStep)
                pos = 0;
            if (pos >= 0 && pos < kInsertChannels)
                insertsChannel = channelAtPickerPos(pos);
            insertsPage = 0;
            break;
        }
        case kPlaceSlot:
        {
            const int s = insertsSlot + (value > 0 ? 1 : -1);
            if (s >= 0 && s < kInsertSlots)
                insertsSlot = static_cast<uint8_t>(s);
            insertsPage = 0;
            break;
        }
        case kPlaceEffect:
        {
            int idx = pickerIndexOf(slot.type) + (value > 0 ? 1 : -1);
            if (value >= kJumpStep)
                idx = insertfx::kTypeCount - 1; // the last effect (Cassette)
            else if (value <= -kJumpStep)
                idx = 0; // Off
            if (idx == pickerIndexOf(slot.type))
                break;
            if (idx < 0 || idx >= insertfx::kTypeCount)
                break;
            insertfx::Slot defaults;
            insertfx::setDefaults(defaults, pickerOrder[idx]);
            slot.type = defaults.type;
            memcpy(slot.params, defaults.params, sizeof(slot.params));
            if (!engine.setInsertSlot(insertsChannel, insertsSlot, slot))
            {
                char text[40];
                snprintf(text, sizeof(text), "%d reverbs at most", insertfx::kReverbPool);
                mtPopups.show(0, "No free reverb", text);
                return;
            }
            insertsPage = 0;
            newFileManager.setProjectStructChanged();
            break;
        }
        case kPlacePage:
        {
            const int p = insertsPage + (value > 0 ? 1 : -1);
            if (p >= 0 && p < pageCount(d))
                insertsPage = static_cast<uint8_t>(p);
            break;
        }
        default:
        {
            const int param = insertsPage * kParamsPerPage + (selectedPlaceInserts - kPlaceFirstParam);
            if (param >= d.count)
                return;
            const insertfx::ParamDesc& p = d.p[param];
            // Wide ranges (0..127) follow the encoder's speed; short ones and lists move by one.
            const int step = p.max - p.min > 40 ? value : (value > 0 ? 1 : -1);
            int v = slot.params[param] + step;
            v = v < p.min ? p.min : v > p.max ? p.max : v;
            slot.params[param] = static_cast<int16_t>(v);
            engine.setInsertSlot(insertsChannel, insertsSlot, slot);
            newFileManager.setProjectStructChanged();
            break;
        }
    }
    showInsertsValues();
    display.synchronizeRefresh();
}

// Delete: on the effect, clears the slot; on a parameter, restores its default.
void cMasterParams::insertsClear()
{
    strInsertSlot slot = mtInsertSlots[insertsChannel][insertsSlot];
    if (selectedPlaceInserts == kPlaceEffect)
    {
        slot = strInsertSlot{};
    }
    else if (selectedPlaceInserts >= kPlaceFirstParam)
    {
        const insertfx::Desc& d = insertfx::describe(static_cast<insertfx::Type>(slot.type));
        const int param = insertsPage * kParamsPerPage + (selectedPlaceInserts - kPlaceFirstParam);
        if (param >= d.count)
            return;
        slot.params[param] = d.p[param].def;
    }
    else
    {
        return;
    }
    engine.setInsertSlot(insertsChannel, insertsSlot, slot);
    newFileManager.setProjectStructChanged();
    showInsertsValues();
    display.synchronizeRefresh();
}

namespace
{
void functInsertsButton(uint8_t button)
{
    const uint8_t place = button - interfaceButton0;
    if (place == kPlacePage)
    {
        masterParams.insertsNextPage(); // flips the page; the frame stays where it is
        return;
    }
    masterParams.insertsSelect(place);
}

void setInsertsButtons()
{
    masterParams.ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    masterParams.ip->clearButton(interfaceButtonShift);
    for (uint8_t b = interfaceButton0; b <= interfaceButton7; b++)
    {
        masterParams.ip->setButtonObj(b, buttonPress, functInsertsButton);
    }
}
} // namespace

