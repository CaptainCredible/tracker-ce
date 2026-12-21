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
#include "mtConfig.h"
#include "cpuMeter.h"
#include "fx/insertChannels.h"
#include "fx/insertFx.h"
#include "fx/punch.h"
#include "mtAudioEngine.h"
#include "punchControl.h"
#include "core/animPlayer.h"
#include "InsertsFile.h"

namespace
{
constexpr int kParamsPerPage = 4;
constexpr int kInsertsWindowH = 194; // the animation's (or an EQ curve's) height above the bars
constexpr uint8_t kPlaceChannel = 0, kPlaceSlot = 1, kPlaceEffect = 2, kPlacePage = 3,
                  kPlaceFirstParam = 4, kPlaces = 8;

__NOINIT(EXTERNAL_RAM) char labelText[kPlaces][24];
__NOINIT(EXTERNAL_RAM) char valueText[kPlaces][24];
__NOINIT(EXTERNAL_RAM) strEqCurve eqCurve;
uint32_t eqColors[4];
__NOINIT(EXTERNAL_RAM) strInsertsOverview overview;
uint32_t overviewColors[cInsertsOverview::kColorCount];

// The overview's rows, and the Channel picker's order: Master first, then the tracks, then the synths,
// the line in (CE-CC), then the punch-in chains PFX1 and PFX2 (CE-CC, fx/punch: mtPunch, not mtInsertSlots).
constexpr uint8_t kMasterChannel = kInsertMasterChannel;
constexpr uint8_t kLineInChannel = kInsertLineInChannel;
constexpr uint8_t kPunchChannel = kInsertChannels; // insertsChannel for PFX1; PFX2 is the next
constexpr int kPickerPositions = kInsertChannels + kPunchChains;
constexpr const char* kRowNames[kPickerPositions] = { "M",  "1",  "2",  "3",  "4",  "5",  "6",    "7",   "8",
                                                      "S1", "S2", "S3", "IN", "G1", "G2", "PFX1", "PFX2" };
// CE-CC 1.1.58: the group buses, between the line in and the punch-in rows
constexpr uint8_t kGroupChannel = kInsertGroupChannel;
static_assert(kGroupChannel == insertfx::kGroup0 && kGroupChannel + 1 == insertfx::kGroup1);
static_assert(kMasterChannel == insertfx::kMaster && kLineInChannel == insertfx::kLineIn);
static_assert(kPickerPositions == strInsertsOverview::kRows && kInsertSlots == strInsertsOverview::kCols);
static_assert(kPunchChannel == insertfx::kPunch && kPunchChannel + 1 == insertfx::kPunch2);

bool isPunch(uint8_t ch)
{
    return ch >= kPunchChannel;
}

// mtPunch's slot (0..5) for a punch-in row's slot.
int punchIndex(uint8_t ch, uint8_t s)
{
    return (ch - kPunchChannel) * kInsertSlots + s;
}

// Picker positions: 0 Master, 1-8 the tracks, 9-11 the synths, 12 the line in, then the punch-in rows.
int pickerPosOfChannel(uint8_t ch)
{
    return ch == kMasterChannel ? 0 : ch < kMasterChannel ? ch + 1 : ch;
}

uint8_t channelAtPickerPos(int pos)
{
    return pos == 0 ? kMasterChannel : pos <= kMasterChannel ? static_cast<uint8_t>(pos - 1) : static_cast<uint8_t>(pos);
}

// The overview's rows run the other way: Master at the bottom, the punch-in row at the top, so the
// big + key goes up the grid.
uint8_t overviewRowOfPickerPos(int pos)
{
    return static_cast<uint8_t>(kPickerPositions - 1 - pos);
}

// A slot's effect and parameters, from mtInsertSlots or, for the punch-in row, mtPunch.
strInsertSlot slotAt(uint8_t ch, uint8_t s)
{
    if (!isPunch(ch))
        return mtInsertSlots[ch][s];
    strInsertSlot slot{};
    const strPunchSlot& p = mtPunch.slot[punchIndex(ch, s)];
    slot.type = p.type;
    memcpy(slot.params, p.params, sizeof(slot.params));
    return slot;
}

// The punch-in slots' own settings, on the pages after the effect's.
enum PunchParam : uint8_t
{
    kPunchWet,
    kPunchMacro,
    kPunchEnvTarget,
    kPunchEnvAmount,
    kPunchAttack,
    kPunchDecay,
    kPunchSustain,
    kPunchRelease,
    kPunchMod,
    kPunchLfoAmount,
    kPunchLfoRate,
    kPunchLfoShape,
    kPunchParams
};
// Pages: WET MACRO MOD TO ENV AMT / ATTACK DECAY SUSTAIN RELEASE / MOD LFO AMT LFO RATE LFO WAVE
constexpr const char* kPunchLabels[kPunchParams] = { "WET",    "MACRO",   "MOD TO",  "ENV AMT", "ATTACK",   "DECAY",
                                                     "SUSTAIN", "RELEASE", "MOD",     "LFO AMT", "LFO RATE", "LFO WAVE" };
constexpr int kPunchPages = 3;
constexpr const char* kModNames[punch::kModCount] = { "ENV", "LFO", "BOTH" };
constexpr const char* kLfoShapeNames[punch::kLfoShapeCount] = { "SINE", "TRI", "SQUARE", "SAW", "RANDOM", "MEANDER" };

// An insert slot's LFO page (the punch-in rows have all of PunchParam).
// CE-CC 1.1.55: and the macro (the pattern's Macro 1-3 fx), on a page of its own
constexpr uint8_t kInsertLfoParams[] = { kPunchEnvTarget, kPunchLfoAmount, kPunchLfoRate, kPunchLfoShape };
constexpr int kInsertLfoCount = sizeof(kInsertLfoParams);
// CE-CC 1.1.59: then a page per macro (A, B): first destination and its amount, second and its amount
constexpr int kInsertMacroPages = kInsertMacros;
constexpr int kInsertLfoPages = 1 + kInsertMacroPages;
constexpr int kMacroParamBase = -600; // kMacroParamBase - k: macro k / 4, its k % 4 (TO1 AMT1 TO2 AMT2)
constexpr int kMacroParams = kInsertMacros * 4;
constexpr const char* kMacroLabels[kMacroParams] = { "MACRO A1", "A1 AMT", "MACRO A2", "A2 AMT",
                                                     "MACRO B1", "B1 AMT", "MACRO B2", "B2 AMT" };
bool isMacroParam(int param)
{
    return param <= kMacroParamBase && param > kMacroParamBase - kMacroParams;
}

// An insert slot's macro destination (macro 0 A, 1 B; dest 0, 1): its stored target and amount.
uint8_t& macroToOf(strInsertSlot& s, int macro, int dest)
{
    return macro == 0 ? (dest == 0 ? s.macroTo : s.macroTo2) : (dest == 0 ? s.macroBTo : s.macroBTo2);
}
int8_t& macroAmtOf(strInsertSlot& s, int macro, int dest)
{
    return macro == 0 ? (dest == 0 ? s.macroAmt : s.macroAmt2) : (dest == 0 ? s.macroBAmt : s.macroBAmt2);
}
// The parameter a destination moves, or -1 for none (A's first: 0 is the type's own).
int macroParamOf(const strInsertSlot& s, int macro, int dest)
{
    strInsertSlot& m = const_cast<strInsertSlot&>(s);
    const uint8_t to = macroToOf(m, macro, dest);
    int param;
    if (macro == 0 && dest == 0)
        param = to == 0 ? insertfx::defaultMacro(static_cast<insertfx::Type>(s.type)) : to == kInsertMacroNone ? -1 : to - 1;
    else
        param = to == 0 ? -1 : to - 1;
    return param >= 0 && param < insertfx::describe(static_cast<insertfx::Type>(s.type)).count ? param : -1;
}
void setMacroParam(strInsertSlot& s, int macro, int dest, int param)
{
    uint8_t& to = macroToOf(s, macro, dest);
    if (macro == 0 && dest == 0)
        to = param == insertfx::defaultMacro(static_cast<insertfx::Type>(s.type)) ? 0
             : param < 0                                                          ? kInsertMacroNone
                                                                                  : static_cast<uint8_t>(param + 1);
    else
        to = param < 0 ? 0 : static_cast<uint8_t>(param + 1);
}
// Back to the type's defaults: A's first destination its own at 100 %, the rest none.
void resetMacros(strInsertSlot& s)
{
    const uint8_t bypass = s.bypass;
    setInsertV5Defaults(s);
    s.bypass = bypass;
    s.macroTo = 0;
}

// The targets the macro (withEnvelope) or the envelope can move, in the order the encoder steps
// (an insert slot's LFO: no wet).
// CE-CC 1.1.61: an insert slot's LFO can move macro A or B (UI-only target numbers, past punch's)
constexpr uint8_t kUiTargetMacroA = 30, kUiTargetMacroB = 31;
int punchTargets(uint8_t type, bool withEnvelope, bool withWet, uint8_t* out, bool withMacros = false)
{
    int n = 0;
    const insertfx::Desc& d = insertfx::describe(static_cast<insertfx::Type>(type));
    const int shown = insertfx::shownParams(static_cast<insertfx::Type>(type), d.count);
    for (int p = 0; p < shown; p++)
        out[n++] = static_cast<uint8_t>(insertfx::shownParam(static_cast<insertfx::Type>(type), p));
    if (withWet)
        out[n++] = punch::kTargetWet;
    if (withEnvelope)
    {
        out[n++] = punch::kTargetAttack;
        out[n++] = punch::kTargetDecay;
        out[n++] = punch::kTargetSustain;
        out[n++] = punch::kTargetAmount;
        out[n++] = punch::kTargetLfoRate;
        out[n++] = punch::kTargetLfoAmount;
    }
    if (withMacros)
    {
        out[n++] = kUiTargetMacroA;
        out[n++] = kUiTargetMacroB;
    }
    out[n++] = punch::kTargetNone;
    return n;
}

const char* punchTargetName(uint8_t type, uint8_t target)
{
    const insertfx::Desc& d = insertfx::describe(static_cast<insertfx::Type>(type));
    if (target < d.count)
        return d.p[target].label;
    switch (target)
    {
        case punch::kTargetWet: return "WET";
        case punch::kTargetAttack: return "ATTACK";
        case punch::kTargetDecay: return "DECAY";
        case punch::kTargetAmount: return "ENV AMT";
        case punch::kTargetLfoRate: return "LFO RATE";
        case punch::kTargetSustain: return "SUSTAIN";
        case punch::kTargetLfoAmount: return "LFO AMT";
        case kUiTargetMacroA: return "MACRO A";
        case kUiTargetMacroB: return "MACRO B";
        default: return "NONE";
    }
}

void formatSeconds(float seconds, char* buf, size_t size)
{
    const int ms = static_cast<int>(seconds * 1000.0f + 0.5f);
    if (ms < 1000)
        snprintf(buf, size, "%d ms", ms);
    else
        snprintf(buf, size, "%d.%d s", ms / 1000, (ms % 1000) / 100);
}

// Without floats in printf: 0.05..50 Hz.
void formatHz(float hz, char* buf, size_t size)
{
    const int c = static_cast<int>(hz * 100.0f + 0.5f); // hundredths
    if (c < 100)
        snprintf(buf, size, "0.%02d Hz", c);
    else if (c < 1000)
        snprintf(buf, size, "%d.%d Hz", c / 100, (c % 100) / 10);
    else
        snprintf(buf, size, "%d Hz", (c + 50) / 100);
}

void formatPunchValue(const strPunchSlot& p, int param, char* buf, size_t size)
{
    switch (param)
    {
        case kPunchWet: snprintf(buf, size, "%d%%", p.wet); break;
        case kPunchMacro: snprintf(buf, size, "%s", punchTargetName(p.type, p.macroTarget)); break;
        case kPunchEnvTarget: snprintf(buf, size, "%s", punchTargetName(p.type, p.envTarget)); break;
        case kPunchEnvAmount: snprintf(buf, size, "%+d%%", p.envAmount); break;
        case kPunchAttack: formatSeconds(punch::envelopeSeconds(p.envAttack), buf, size); break;
        case kPunchDecay: formatSeconds(punch::envelopeSeconds(p.envDecay), buf, size); break;
        case kPunchSustain: snprintf(buf, size, "%d%%", p.envSustain); break;
        case kPunchMod: snprintf(buf, size, "%s", kModNames[p.modMode < punch::kModCount ? p.modMode : 0]); break;
        case kPunchLfoAmount: snprintf(buf, size, "%+d%%", p.lfoAmount); break;
        case kPunchLfoRate: formatHz(punch::lfoHz(p.lfoRate), buf, size); break;
        case kPunchLfoShape:
            snprintf(buf, size, "%s", kLfoShapeNames[p.lfoShape < punch::kLfoShapeCount ? p.lfoShape : 0]);
            break;
        default:
            if (p.release == 0)
                snprintf(buf, size, "OFF");
            else
                formatSeconds(punch::releaseSeconds(p.release), buf, size);
            break;
    }
}

// The amounts' bars fill from the middle.
bool punchBipolar(int param)
{
    return param == kPunchEnvAmount || param == kPunchLfoAmount;
}

// The parameter's bar: 0..100, or -100..100 when punchBipolar; -1000 for none (the lists).
constexpr int kNoBar = -1000;
int punchBar(const strPunchSlot& p, int param)
{
    switch (param)
    {
        case kPunchWet: return p.wet;
        case kPunchEnvAmount: return p.envAmount;
        case kPunchSustain: return p.envSustain;
        case kPunchAttack: return p.envAttack * 100 / punch::kTimeMax;
        case kPunchDecay: return p.envDecay * 100 / punch::kTimeMax;
        case kPunchRelease: return p.release * 100 / punch::kTimeMax;
        case kPunchLfoAmount: return p.lfoAmount;
        case kPunchLfoRate: return p.lfoRate * 100 / punch::kLfoRateMax;
        default: return kNoBar;
    }
}

// The frame: around the label under the overview (Channel to Page), around the bar under the window
// (the parameters).
const uint16_t kFramePlaces[8][4] = {
    { 0 + 1, 424, 800 / 8 - 3, 54 },
    { (800 / 8) * 1 + 1, 424, 800 / 8 - 3, 54 },
    { (800 / 8) * 2 + 1, 424, 800 / 8 - 3, 54 },
    { (800 / 8) * 3 + 1, 424, 800 / 8 - 3, 54 },
    { (800 / 8) * 4 + 1, 29 + kInsertsWindowH + 5, 800 / 8 - 3, 391 - kInsertsWindowH - 3 },
    { (800 / 8) * 5 + 1, 29 + kInsertsWindowH + 5, 800 / 8 - 3, 391 - kInsertsWindowH - 3 },
    { (800 / 8) * 6 + 1, 29 + kInsertsWindowH + 5, 800 / 8 - 3, 391 - kInsertsWindowH - 3 },
    { (800 / 8) * 7 + 1, 29 + kInsertsWindowH + 5, 800 / 8 - 3, 391 - kInsertsWindowH - 3 },
};

constexpr float kMeterFloorDb = -48.0f;
constexpr float kMaxReductionDb = 24.0f;
constexpr uint32_t kMeterIntervalMs = 40;
float inMeter[kPickerPositions], outMeter[kPickerPositions]; // 0..100 of each channel's meter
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
// Effects on ice (insertfx::isHidden) are left out. SC Send comes straight after Off (only the order
// here: slots store the type).
insertfx::Type pickerOrder[insertfx::kTypeCount];
int pickerCount = 0;

void buildPickerOrder()
{
    int n = 0;
    pickerOrder[n++] = insertfx::kOff;
    pickerOrder[n++] = insertfx::kScSend;
    for (int f = 0; f < insertfx::kFamilyCount; f++)
    {
        for (int t = 0; t < insertfx::kTypeCount; t++)
        {
            const auto type = static_cast<insertfx::Type>(t);
            if (t != insertfx::kOff && t != insertfx::kScSend && t != insertfx::kCassette && !insertfx::isHidden(type) &&
                insertfx::describe(type).family == f)
                pickerOrder[n++] = type;
        }
    }
    pickerOrder[n++] = insertfx::kCassette;
    pickerCount = n;
}

// The Mini's big +/- keys turn the encoder by 10; on the effect they jump to the ends of the list.
constexpr int16_t kJumpStep = 10;

int pickerIndexOf(uint8_t type)
{
    for (int i = 0; i < pickerCount; i++)
    {
        if (pickerOrder[i] == type)
            return i;
    }
    return 0;
}

const char* channelName(uint8_t ch, char* buf, size_t size)
{
    if (isPunch(ch))
        snprintf(buf, size, "PFX%d", ch - kPunchChannel + 1);
    else if (ch < kSampleTracks)
        snprintf(buf, size, "Track %d", ch + 1);
    else if (ch == kLineInChannel)
        snprintf(buf, size, "Line In");
    else if (ch >= kGroupChannel && ch < kGroupChannel + kInsertGroups)
        snprintf(buf, size, "Group %d", ch - kGroupChannel + 1);
    else if (ch < kMasterChannel)
        snprintf(buf, size, "Synth %d", ch - kSampleTracks + 1);
    else
        snprintf(buf, size, "Master");
    return buf;
}

int shownCount(uint8_t type)
{
    const auto t = static_cast<insertfx::Type>(type);
    return insertfx::shownParams(t, insertfx::describe(t).count);
}

int pageCount(uint8_t type)
{
    const int count = shownCount(type);
    return count == 0 ? 1 : (count + kParamsPerPage - 1) / kParamsPerPage;
}

// CE-CC 1.1.58: a track's or synth part's channel ends with a page of its own: OUTPUT, to the mix or
// a group (the same on each of its slots; an empty slot shows only it).
bool isRoutable(uint8_t ch)
{
    return ch < kMasterChannel;
}

// The effect's pages, then on the punch-in row the slot's own settings (an insert's LFO and macro),
// then a track's OUTPUT.
int pagesFor(uint8_t ch, uint8_t type)
{
    const int pages = pageCount(type);
    if (type == insertfx::kOff)
        return pages;
    return pages + (isPunch(ch) ? kPunchPages : kInsertLfoPages) + (isRoutable(ch) ? 1 : 0);
}

// Which setting a parameter place shows: an effect parameter (0..), or -1 - a PunchParam, or
// kNoParam for an empty place.
constexpr int kNoParam = 1000;
constexpr int kRouteParam = -500; // OUTPUT (not a PunchParam)
int paramAt(uint8_t ch, uint8_t type, int page, int i)
{
    if (isRoutable(ch) && page == pagesFor(ch, type) - 1 && (type == insertfx::kOff || page > 0))
        return i == 0 ? kRouteParam : kNoParam;
    const int effectPages = pageCount(type);
    if (page < effectPages)
    {
        const int param = page * kParamsPerPage + i;
        return param < shownCount(type) ? insertfx::shownParam(static_cast<insertfx::Type>(type), param) : kNoParam;
    }
    if (type == insertfx::kOff)
        return kNoParam;
    const int k = (page - effectPages) * kParamsPerPage + i;
    if (!isPunch(ch))
    {
        if (k < kInsertLfoCount)
            return -1 - kInsertLfoParams[k];
        const int m = k - kParamsPerPage; // the macro pages after the LFO's
        return m >= 0 && m < kMacroParams ? kMacroParamBase - m : kNoParam;
    }
    return k < kPunchParams ? -1 - k : kNoParam;
}

// A slot's modulation settings as a punch-in slot's, so both rows share the code below: the punch-in
// slot itself, or an insert slot's LFO (as an LFO-only slot, its target as the envelope's).
strPunchSlot modOf(uint8_t ch, uint8_t s)
{
    if (isPunch(ch))
        return mtPunch.slot[punchIndex(ch, s)];
    const strInsertSlot& ins = mtInsertSlots[ch][s];
    strPunchSlot p{};
    p.type = ins.type;
    memcpy(p.params, ins.params, sizeof(p.params));
    p.envTarget = ins.lfoTo == kInsertParams + 1   ? kUiTargetMacroA
                  : ins.lfoTo == kInsertParams + 2 ? kUiTargetMacroB
                  : ins.lfoTo > 0                  ? static_cast<uint8_t>(ins.lfoTo - 1)
                                                   : static_cast<uint8_t>(punch::kTargetNone);
    p.modMode = punch::kModLfo;
    p.lfoShape = ins.lfoShape;
    p.lfoRate = ins.lfoRate;
    p.lfoAmount = ins.lfoAmount;
    return p;
}

void storeMod(uint8_t ch, uint8_t s, const strPunchSlot& p)
{
    if (isPunch(ch))
    {
        engine.setPunchSlot(punchIndex(ch, s), p);
        return;
    }
    strInsertSlot ins = mtInsertSlots[ch][s];
    ins.lfoTo = p.envTarget == kUiTargetMacroA   ? static_cast<uint8_t>(kInsertParams + 1)
                : p.envTarget == kUiTargetMacroB ? static_cast<uint8_t>(kInsertParams + 2)
                : p.envTarget < insertfx::kParams ? static_cast<uint8_t>(p.envTarget + 1)
                                                  : 0;
    ins.lfoShape = p.lfoShape;
    ins.lfoRate = p.lfoRate;
    ins.lfoAmount = p.lfoAmount;
    engine.setInsertSlot(ch, s, ins);
}

// The picker skips Asplode and Tape stop outside the punch-in row.
bool allowedOn(uint8_t ch, insertfx::Type type)
{
    return isPunch(ch) || !insertfx::isPunchOnly(type);
}

// Puts slot on the channel; unless quiet, a popup says why when it is refused (why, if given, gets the
// insertfx::SetSlotResult). typeChanged: a punch-in slot's macro and envelope targets go back to the
// new effect's defaults.
void showRefusal(uint8_t why);
bool storeSlot(uint8_t ch, uint8_t s, const strInsertSlot& slot, bool typeChanged, bool quiet = false,
               uint8_t* whyOut = nullptr)
{
    uint8_t why = insertfx::kSetSlotOk;
    bool ok;
    if (isPunch(ch))
    {
        strPunchSlot p = mtPunch.slot[punchIndex(ch, s)];
        p.type = slot.type;
        memcpy(p.params, slot.params, sizeof(p.params));
        if (typeChanged)
        {
            const punch::Settings d = punch::defaultSettings(static_cast<insertfx::Type>(slot.type));
            p.macroTarget = d.macroTarget;
            p.envTarget = d.envTarget;
            p.bypass = 0; // a new effect starts heard
        }
        ok = engine.setPunchSlot(punchIndex(ch, s), p, &why);
    }
    else
    {
        strInsertSlot stored = slot;
        if (typeChanged) // the LFO's and the macros' targets were the old effect's parameters
        {
            setInsertLfoDefaults(stored);
            resetMacros(stored);
            stored.bypass = 0; // a new effect starts heard
        }
        ok = engine.setInsertSlot(ch, s, stored);
        why = ok ? insertfx::kSetSlotOk : insertfx::kSetSlotNoReverb;
    }
    if (whyOut)
        *whyOut = why;
    if (!ok && !quiet)
        showRefusal(why);
    return ok;
}

// CE-CC 1.1.59: a slot bypassed (its settings kept)?
bool bypassedAt(uint8_t ch, uint8_t s)
{
    return isPunch(ch) ? mtPunch.slot[punchIndex(ch, s)].bypass != 0 : mtInsertSlots[ch][s].bypass != 0;
}

// CE-CC 1.1.59: each slot remembers the effects it last held with settings of their own (for this
// project, until another loads), so going back to one in the picker brings them back. The most recent
// first; an Off type is an empty entry.
constexpr int kRememberDepth = 4;
__NOINIT(EXTERNAL_RAM) strInsertSlot rememberedInserts[kInsertChannels][kInsertSlots][kRememberDepth];
__NOINIT(EXTERNAL_RAM) strPunchSlot rememberedPunch[kPunchSlots][kRememberDepth];
uint32_t rememberedGeneration = 0xffffffffu;

void forgetIfNewProject()
{
    if (rememberedGeneration == insertsFile::generation())
        return;
    rememberedGeneration = insertsFile::generation();
    for (auto& ch : rememberedInserts)
        for (auto& s : ch)
            for (auto& e : s)
                e = emptyInsertSlot();
    for (auto& s : rememberedPunch)
        for (auto& e : s)
            e = strPunchSlot{};
}

bool paramsAreDefault(uint8_t type, const int16_t* params)
{
    insertfx::Slot d;
    insertfx::setDefaults(d, static_cast<insertfx::Type>(type));
    return memcmp(d.params, params, sizeof(d.params)) == 0;
}

template<typename T>
void rememberEntry(T (&list)[kRememberDepth], const T& entry)
{
    int at = kRememberDepth - 1; // the oldest goes, unless this type is in already
    for (int k = 0; k < kRememberDepth; k++)
    {
        if (list[k].type == entry.type)
        {
            at = k;
            break;
        }
    }
    for (int k = at; k > 0; k--)
        list[k] = list[k - 1];
    list[0] = entry;
}

// The slot as it is, before the picker takes it to another effect: kept unless it is all defaults.
void rememberSlot(uint8_t ch, uint8_t s)
{
    forgetIfNewProject();
    if (isPunch(ch))
    {
        const strPunchSlot& p = mtPunch.slot[punchIndex(ch, s)];
        if (p.type == insertfx::kOff || p.type >= insertfx::kTypeCount)
            return;
        const punch::Settings d = punch::defaultSettings(static_cast<insertfx::Type>(p.type));
        const bool plain = paramsAreDefault(p.type, p.params) && p.macroTarget == d.macroTarget &&
                           p.envTarget == d.envTarget && p.envAmount == d.envAmount && p.envAttack == d.envAttack &&
                           p.envDecay == d.envDecay && p.wet == d.wet && p.release == d.release &&
                           p.modMode == d.modMode && p.lfoShape == d.lfoShape && p.lfoRate == d.lfoRate &&
                           p.lfoAmount == d.lfoAmount && p.envSustain == d.envSustain;
        if (!plain)
            rememberEntry(rememberedPunch[punchIndex(ch, s)], p);
        return;
    }
    const strInsertSlot& ins = mtInsertSlots[ch][s];
    if (ins.type == insertfx::kOff || ins.type >= insertfx::kTypeCount)
        return;
    strInsertSlot plainSlot = emptyInsertSlot();
    setInsertLfoDefaults(plainSlot);
    const bool plain = paramsAreDefault(ins.type, ins.params) && ins.lfoTo == 0 && ins.macroTo == 0 &&
                       ins.macroAmt == plainSlot.macroAmt && ins.macroTo2 == 0 && ins.macroBTo == 0 &&
                       ins.macroBTo2 == 0;
    if (!plain)
    {
        strInsertSlot kept = ins;
        kept.bypass = 0;
        rememberEntry(rememberedInserts[ch][s], kept);
    }
}

// Puts back what the slot remembers for type, if anything: found tells; the result is storeSlot's.
bool recallSlot(uint8_t ch, uint8_t s, uint8_t type, bool& found, uint8_t* why)
{
    forgetIfNewProject();
    found = false;
    if (isPunch(ch))
    {
        for (const strPunchSlot& e : rememberedPunch[punchIndex(ch, s)])
        {
            if (e.type == type && type != insertfx::kOff)
            {
                found = true;
                strPunchSlot p = e;
                p.bypass = 0;
                return engine.setPunchSlot(punchIndex(ch, s), p, why);
            }
        }
        return false;
    }
    for (const strInsertSlot& e : rememberedInserts[ch][s])
    {
        if (e.type == type && type != insertfx::kOff)
        {
            found = true;
            const bool ok = engine.setInsertSlot(ch, s, e);
            if (why)
                *why = ok ? insertfx::kSetSlotOk : insertfx::kSetSlotNoReverb;
            return ok;
        }
    }
    return false;
}

// CE-CC 1.1.59: the clipboard of Copy / Shift+Copy, both ways of holding a slot.
struct Clipboard
{
    bool full;
    bool fromPunch;
    strInsertSlot ins;
    strPunchSlot punch;
};
__NOINIT(EXTERNAL_RAM) Clipboard clipboard;
bool clipboardReady = false; // the NOINIT one is valid only once written

void showRefusal(uint8_t why)
{
    char text[40];
    if (why == insertfx::kSetSlotPunchTaken)
    {
        mtPopups.show(0, "Already in use", "1 Asplode, 1 Grey, 1 Stop");
    }
    else if (why == insertfx::kSetSlotPunchOnly)
    {
        mtPopups.show(0, "Punch-in only", "Use row PFX1 or PFX2");
    }
    else if (why == insertfx::kSetSlotNoLoopr)
    {
        snprintf(text, sizeof(text), "%d Looprs at most", insertfx::kLooprPool);
        mtPopups.show(0, "No more Looprs", text);
    }
    else if (why == insertfx::kSetSlotTooMany)
    {
        snprintf(text, sizeof(text), "%d Smears at most", insertfx::kSmearMax);
        mtPopups.show(0, "No more Smears", text);
    }
    else
    {
        snprintf(text, sizeof(text), "%d reverbs at most", insertfx::kReverbPool);
        mtPopups.show(0, "No free reverb", text);
    }
}

int previewSlot = -1; // the punch-in slot the centre button holds

// The Gater's STEP LEN (was ON/OFF): the selected STEP of the pattern playing, OFF or its length
// (CE-CC 1.1.80: 1/4, 1/2, 1, 2 steps). Setting it on a preset copies the preset into the CUSTOM
// pattern first and switches to that.
int gateStepValue(const strInsertSlot& slot)
{
    const int step = slot.params[insertfx::kGateStep] - 1;
    if (step < 0 || step >= 16 || (insertfx::gateMask(slot.params) >> step & 1u) == 0)
        return 0;
    return insertfx::kGateLenValue[insertfx::gateStepLength(slot.params, step)];
}

void setGateStep(strInsertSlot& slot, int value)
{
    const int step = slot.params[insertfx::kGateStep] - 1;
    if (step < 0 || step >= 16)
        return;
    value = value < 0 ? 0 : value > 4 ? 4 : value;
    uint16_t mask = insertfx::gateMask(slot.params);
    mask = value > 0 ? static_cast<uint16_t>(mask | 1u << step) : static_cast<uint16_t>(mask & ~(1u << step));
    slot.params[insertfx::kGatePattern] = insertfx::kGateCustom;
    // the low bytes: the pattern; the high bytes: steps 9-16's lengths (kept)
    const auto withLow = [](int16_t v, unsigned low) {
        return static_cast<int16_t>((static_cast<uint16_t>(v) & 0xFF00u) | (low & 0xFFu));
    };
    slot.params[insertfx::kGateBitsLo] = withLow(slot.params[insertfx::kGateBitsLo], mask);
    slot.params[insertfx::kGateBitsHi] = withLow(slot.params[insertfx::kGateBitsHi], mask >> 8);
    if (value > 0)
        insertfx::setGateStepLength(slot.params, step, insertfx::kGateLenCode[value]);
    slot.params[insertfx::kGateStepOn] = static_cast<int16_t>(value);
}

void formatValue(const insertfx::ParamDesc& p, int16_t v, char* buf, size_t size)
{
    v = v < p.min ? p.min : v > p.max ? p.max : v;
    switch (p.format)
    {
        case insertfx::kFormatPercent: snprintf(buf, size, "%d%%", (v * 100 + 63) / 127); break;
        case insertfx::kFormatEnum: snprintf(buf, size, "%s", p.names ? p.names[v - p.min] : ""); break;
        case insertfx::kFormatHz:
        {
            const float hz = insertfx::hzOf(v);
            if (hz >= 1000.0f)
                snprintf(buf, size, "%d.%dk", static_cast<int>(hz / 1000.0f), static_cast<int>(hz / 100.0f) % 10);
            else
                snprintf(buf, size, "%d Hz", static_cast<int>(hz + 0.5f));
            break;
        }
        case insertfx::kFormatLfoHz: formatHz(lfo::hz(v), buf, size); break;
        default:
            if (v <= -60 && p.label != nullptr && strcmp(p.label, "DRY") == 0) // SC Send's: none at all
                snprintf(buf, size, "OFF");
            else
                snprintf(buf, size, "%d%s%s", v, p.unit ? " " : "", p.unit ? p.unit : "");
            break;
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
    // the parameters' bars in the bottom half: the animation or an EQ's curve is above them
    for (uint8_t i = kPlaceFirstParam; i < kPlaces; i++)
    {
        display.setControlPosition(barControl[i], (800 / 8) * i + 2, 29 + kInsertsWindowH + 3);
        display.setControlSize(barControl[i], 800 / 8 - 3, 394 - kInsertsWindowH - 3);
    }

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
        overviewColors[cInsertsOverview::kColorGroup1] = 0x5CC8FF;     // G1
        overviewColors[cInsertsOverview::kColorGroup1 + 1] = 0xFF78C8; // G2
        // start the meters from silence, not from whatever peaked while the page was closed
        for (int ch = 0; ch < kPickerPositions; ch++)
        {
            float in, out;
            insertfx::takeLevels(static_cast<insertfx::ChannelId>(ch), in, out);
            inMeter[ch] = outMeter[ch] = 0.0f;
        }
        memset(overview.inLevel, 0, sizeof(overview.inLevel));
        memset(overview.outLevel, 0, sizeof(overview.outLevel));
        // CE-CC 1.1.101: the CPU view, measured only while it shows
        overview.cpuView = mtConfig.common.insertsCpuView != 0;
        overview.cpuCells = 0;
        memset(overview.cpuRow, 0, sizeof(overview.cpuRow));
        memset(overview.cpuCell, 0, sizeof(overview.cpuCell));
        overview.cpuTotal = 0;
        insertsCpuMeasure();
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
    const strInsertSlot slot = slotAt(insertsChannel, insertsSlot);
    const insertfx::Desc& d = insertfx::describe(static_cast<insertfx::Type>(slot.type));
    const int pages = pagesFor(insertsChannel, slot.type);
    if (insertsPage >= pages)
        insertsPage = pages - 1;
    const bool punchRow = isPunch(insertsChannel);
    const strPunchSlot punchSlot = modOf(insertsChannel, insertsSlot);

    snprintf(labelText[kPlaceChannel], sizeof(labelText[0]), "Channel");
    channelName(insertsChannel, valueText[kPlaceChannel], sizeof(valueText[0]));
    snprintf(labelText[kPlaceSlot], sizeof(labelText[0]), "Slot");
    snprintf(valueText[kPlaceSlot], sizeof(valueText[0]), "%d", insertsSlot + 1);
    const bool bypassed = slot.type != insertfx::kOff && bypassedAt(insertsChannel, insertsSlot);
    snprintf(labelText[kPlaceEffect], sizeof(labelText[0]), "%s", bypassed ? "Bypassed" : "Effect");
    snprintf(valueText[kPlaceEffect], sizeof(valueText[0]), "%s", d.name);
    snprintf(labelText[kPlacePage], sizeof(labelText[0]), "Page");
    snprintf(valueText[kPlacePage], sizeof(valueText[0]), "%d/%d", insertsPage + 1, pages);

    for (int i = 0; i < kParamsPerPage; i++)
    {
        const int param = paramAt(insertsChannel, slot.type, insertsPage, i);
        char* lt = labelText[kPlaceFirstParam + i];
        char* vt = valueText[kPlaceFirstParam + i];
        if (isMacroParam(param))
        {
            const int k = kMacroParamBase - param;
            snprintf(lt, sizeof(labelText[0]), "%s", kMacroLabels[k]);
            strInsertSlot ins = mtInsertSlots[insertsChannel][insertsSlot];
            const int target = macroParamOf(ins, k / 4, (k % 4) / 2);
            if (k % 2 == 0)
                snprintf(vt, sizeof(valueText[0]), "%s", target >= 0 ? d.p[target].label : "NONE");
            else if (target >= 0)
                snprintf(vt, sizeof(valueText[0]), "%d%%", macroAmtOf(ins, k / 4, (k % 4) / 2));
            else
                snprintf(vt, sizeof(valueText[0]), "-");
        }
        else if (param == kRouteParam)
        {
            static const char* const kOutputs[] = { "MAIN", "GRP1", "GRP2" };
            snprintf(lt, sizeof(labelText[0]), "OUTPUT");
            const uint8_t g = mtInsertGroupOf[insertsChannel];
            snprintf(vt, sizeof(valueText[0]), "%s", kOutputs[g <= kInsertGroups ? g : 0]);
        }
        else if (param < 0)
        {
            snprintf(lt, sizeof(labelText[0]), "%s",
                     !punchRow && -1 - param == kPunchEnvTarget ? "LFO TO" : kPunchLabels[-1 - param]);
            formatPunchValue(punchSlot, -1 - param, vt, sizeof(valueText[0]));
        }
        else if (param != kNoParam)
        {
            snprintf(lt, sizeof(labelText[0]), "%s", d.p[param].label);
            int16_t v = slot.params[param];
            if (slot.type == insertfx::kGate && param == insertfx::kGateStepOn) // the step's, in the pattern
                v = static_cast<int16_t>(gateStepValue(slot));
            // CE-CC 1.1.75: following a MIDI channel, CUTOFF / FREQ is semitones from the note
            insertfx::Slot fxSlot;
            fxSlot.type = static_cast<insertfx::Type>(slot.type);
            for (int k = 0; k < insertfx::kParams; k++)
                fxSlot.params[k] = k < kInsertParams ? slot.params[k] : 0;
            int zero = 64;
            if (param == insertfx::noteRelativeParam(fxSlot, &zero))
            {
                const int st = v - zero;
                if (st == 0)
                    snprintf(vt, sizeof(valueText[0]), "NOTE");
                else
                    snprintf(vt, sizeof(valueText[0]), "%+d st", st);
            }
            else
                formatValue(d.p[param], v, vt, sizeof(valueText[0]));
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
    // an EQ's curve is drawn over its own pages only, not over the punch-in settings
    const bool eq = insertfx::isEq(static_cast<insertfx::Type>(slot.type)) && insertsPage < pageCount(slot.type);
    const bool dynamics = insertfx::isDynamics(static_cast<insertfx::Type>(slot.type));
    for (uint8_t i = 0; i < kPlaces; i++)
    {
        // the overview covers Channel to Page: its meters are the levels, its strip the gain reduction
        bool show = false;
        int param = kNoParam;
        if (i >= kPlaceFirstParam)
        {
            param = paramAt(insertsChannel, slot.type, insertsPage, i - kPlaceFirstParam);
            // CE-CC 1.1.59: a macro's amounts as bars from the middle, its targets none
            const bool macroAmt = isMacroParam(param) && (kMacroParamBase - param) % 2 == 1;
            show = !eq && param != kNoParam && param != kRouteParam && (!isMacroParam(param) || macroAmt) &&
                   (param >= 0 || macroAmt || punchBar(punchSlot, -1 - param) != kNoBar);
        }
        // a range from minus to plus fills from the middle
        const bool bipolar = i >= kPlaceFirstParam && show &&
                             (isMacroParam(param) ? true
                              : param < 0         ? punchBipolar(-1 - param)
                                                  : d.p[param].min < 0 && d.p[param].max > 0);
        display.setControlStyle(barControl[i],
                                (i == kPlaceEffect ? controlStyleReverse_0_100
                                 : bipolar         ? controlStyleValueLeftRight_100_100
                                                   : controlStyleValue_0_100) |
                                  controlStyleBackground | shadow | gradient);
        barData[i].value = i <= kPlaceSlot   ? display.getTheme().green
                           : i == kPlaceEffect ? display.getTheme().cyan
                                               : display.getTheme().white;
        if (i >= kPlaceFirstParam && show && isMacroParam(param))
        {
            const int k = kMacroParamBase - param;
            strInsertSlot ins = mtInsertSlots[insertsChannel][insertsSlot];
            display.setControlValue(barControl[i], macroAmtOf(ins, k / 4, (k % 4) / 2));
        }
        else if (i >= kPlaceFirstParam && show && param < 0)
        {
            display.setControlValue(barControl[i], punchBar(punchSlot, -1 - param));
        }
        else if (i >= kPlaceFirstParam && show)
        {
            const insertfx::ParamDesc& p = d.p[param];
            const int v = std::clamp<int>(slot.params[param], p.min, p.max);
            if (bipolar) // 0 in the middle, each side to its own end
                display.setControlValue(barControl[i], v < 0 ? v * 100 / -p.min : v * 100 / p.max);
            else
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

    // CE-CC: the LFO's scope in LFO WAVE's place, when the page shows it
    if (insertsScopeControl >= 0)
    {
        int scopePlace = -1;
        for (int i = 0; i < kParamsPerPage; i++)
        {
            if (paramAt(insertsChannel, slot.type, insertsPage, i) == -1 - kPunchLfoShape)
                scopePlace = kPlaceFirstParam + i;
        }
        if (scopePlace >= 0)
        {
            // in the bar's place (the bar is 800 / 8 - 3 wide, 394 - kInsertsWindowH - 3 high)
            display.setControlPosition(insertsScopeControl, (800 / 8) * scopePlace + 2,
                                       29 + kInsertsWindowH + 3 + (394 - kInsertsWindowH - 3 - animPlayer::kScopeH * 2) / 2);
            animPlayer::setScope(insertsScopeControl, insertsChannel, insertsSlot);
            display.setControlShow(insertsScopeControl);
        }
        else
        {
            animPlayer::setScope(-1, 0, 0);
            display.setControlHide(insertsScopeControl);
        }
        display.refreshControl(insertsScopeControl);
    }

    // CE-CC: the selected effect's animation in the same place (an EQ has its curve there)
    if (insertsAnimControl >= 0)
    {
        if (eq)
        {
            animPlayer::setWindow(-1, 0, 0);
            display.setControlHide(insertsAnimControl);
        }
        else
        {
            animPlayer::setWindow(insertsAnimControl, insertsChannel, insertsSlot);
            display.setControlShow(insertsAnimControl);
        }
        display.refreshControl(insertsAnimControl);
    }

    if (insertsOverviewControl >= 0)
    {
        for (int row = 0; row < kPickerPositions; row++)
        {
            const int pos = kPickerPositions - 1 - row; // see overviewRowOfPickerPos
            const uint8_t ch = channelAtPickerPos(pos);
            overview.rowName[row] = kRowNames[pos];
            overview.group[row] = ch < kGroupSources && mtInsertGroupOf[ch] <= kInsertGroups ? mtInsertGroupOf[ch] : 0;
            for (int s = 0; s < strInsertsOverview::kCols; s++)
            {
                const uint8_t type = slotAt(ch, static_cast<uint8_t>(s)).type;
                const insertfx::Desc& od = insertfx::describe(static_cast<insertfx::Type>(type));
                const bool on = type != insertfx::kOff && type < insertfx::kTypeCount;
                overview.cell[row][s] = od.abbr;
                const bool bypassed = on && bypassedAt(ch, static_cast<uint8_t>(s));
                overview.family[row][s] = on && !bypassed ? static_cast<uint8_t>(od.family) : 0;
                overview.bypassed[row][s] = bypassed ? 1 : 0;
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

    bool changed = false;
    if (overview.cpuView || overview.cpuCells)
        changed = insertsRefreshCpu(now);

    // Every channel's levels: the audio side measures them all the time, so this only reads them.
    for (int row = 0; row < kPickerPositions; row++)
    {
        const uint8_t ch = channelAtPickerPos(kPickerPositions - 1 - row); // see overviewRowOfPickerPos
        float in = 0.0f, out = 0.0f;
        insertfx::takeLevels(static_cast<insertfx::ChannelId>(ch), in, out);
        // peak hold with a quick release, like a VU's ballistics
        inMeter[ch] = std::max(static_cast<float>(toBar(in)), inMeter[ch] * 0.85f);
        outMeter[ch] = std::max(static_cast<float>(toBar(out)), outMeter[ch] * 0.85f);
        const uint8_t inLevel = static_cast<uint8_t>(inMeter[ch]);
        const uint8_t outLevel = static_cast<uint8_t>(outMeter[ch]);
        if (!overview.cpuView && (inLevel != overview.inLevel[row] || outLevel != overview.outLevel[row]))
        {
            overview.inLevel[row] = inLevel;
            overview.outLevel[row] = outLevel;
            changed = true;
        }
    }

    animPlayer::setWindowLevel(outMeter[insertsChannel] / 100.0f);

    const strInsertSlot slot = slotAt(insertsChannel, insertsSlot);
    if (!overview.cpuView && insertfx::isDynamics(static_cast<insertfx::Type>(slot.type)))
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

// CE-CC 1.1.101: the CPU view's numbers, twice a second: each row's share of the audio time (its
// objects, its inserts included; Master also gets everything that works for no one channel: the
// mixer, reverb, delay and output), each slot's, and the total
// measuring on while the rows or the slots show it; the first numbers come quickly
void cMasterParams::insertsCpuMeasure()
{
    const bool on = overview.cpuView || overview.cpuCells;
    if (on && !cpumeter::enabled)
    {
        cpumeter::Totals discard;
        cpumeter::take(discard);
        lastCpuMs = platform->getTimer()->millis() - 300;
    }
    cpumeter::enabled = on;
}

// Shift held: the slots show their CPU share and button 8 switches the rows' meters between
// levels and CPU (kept in the config)
void cMasterParams::insertsShift(bool held)
{
    if (displayType != displayMode::inserts || insertsOverviewControl < 0)
        return;
    overview.cpuCells = held;
    insertsCpuMeasure();
    insertsShiftLabels(held);
    display.refreshControl(insertsOverviewControl);
    display.synchronizeRefresh();
}

void cMasterParams::insertsShiftLabels(bool held)
{
    if (!held)
    {
        showInsertsValues();
        return;
    }
    const uint8_t b = kPlaces - 1;
    display.setControlText(label[b], overview.cpuView ? "Meters" : "CPU");
    display.setControlText2(label[b], overview.cpuView ? "show levels" : "show load");
    display.refreshControl(label[b]);
}

void cMasterParams::insertsToggleCpuView()
{
    overview.cpuView = !overview.cpuView;
    mtConfig.common.insertsCpuView = overview.cpuView;
    saveConfigAsap();
    insertsCpuMeasure();
    memset(overview.inLevel, 0, sizeof(overview.inLevel));
    memset(overview.outLevel, 0, sizeof(overview.outLevel));
    overview.meter = -1;
    insertsShiftLabels(ModuleBase::buttons->isButtonPressed(interfaceButtonShift));
    display.refreshControl(insertsOverviewControl);
    display.synchronizeRefresh();
}

bool cMasterParams::insertsRefreshCpu(uint32_t now)
{
    if (now - lastCpuMs < 500)
        return false;
    lastCpuMs = now;
    cpumeter::Totals t;
    cpumeter::take(t);
    if (t.blocks == 0)
        return false;
    // one block's time in cycles, times the blocks: the whole
    const uint64_t whole = static_cast<uint64_t>(t.blocks) * cpumeter::cyclesPerUs() * AUDIO_BLOCK_SAMPLES * 1000000ull / 44100ull;
    const auto tenths = [whole](uint64_t cycles)
    { return static_cast<uint16_t>(std::min<uint64_t>(9999, whole > 0 ? cycles * 1000 / whole : 0)); };
    for (int row = 0; row < kPickerPositions; row++)
    {
        const uint8_t ch = channelAtPickerPos(kPickerPositions - 1 - row); // see overviewRowOfPickerPos
        uint64_t slots = 0;
        for (int s = 0; s < strInsertsOverview::kCols; s++)
        {
            overview.cpuCell[row][s] = tenths(t.slot[ch][s]);
            slots += t.slot[ch][s];
        }
        uint64_t own = t.channel[ch];
        if (ch == kMasterChannel)
            own += t.channel[cpumeter::kRest];
        overview.cpuRow[row] = tenths(std::max(own, slots));
    }
    overview.cpuTotal = tenths(t.all);
    return true;
}

void cMasterParams::hideInsertsControls()
{
    cpumeter::enabled = false; // CE-CC 1.1.101: the CPU view measures only while it shows
    insertsPreview(false); // the centre button's release may never come here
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
    animPlayer::setWindow(-1, 0, 0);
    if (insertsAnimControl >= 0)
    {
        display.setControlHide(insertsAnimControl);
        display.refreshControl(insertsAnimControl);
    }
    animPlayer::setScope(-1, 0, 0);
    if (insertsScopeControl >= 0)
    {
        display.setControlHide(insertsScopeControl);
        display.refreshControl(insertsScopeControl);
    }
}

void cMasterParams::insertsSelect(uint8_t place)
{
    if (place >= kPlaces)
        return;
    // CE-CC 1.1.59: the Effect button again, on the Effect: bypass on/off (settings kept)
    if (place == kPlaceEffect && selectedPlaceInserts == kPlaceEffect)
    {
        insertsToggleBypass();
        return;
    }
    // Only the frame moves; a full redraw here costs one screen swap per control
    selectedPlaceInserts = place;
    display.setControlValue(frameControl, selectedPlaceInserts);
    display.refreshControl(frameControl);
    display.synchronizeRefresh();
}

// The Page button: the next page of the effect's parameters, back to the first after the last.
void cMasterParams::insertsNextPage()
{
    const int pages = pagesFor(insertsChannel, slotAt(insertsChannel, insertsSlot).type);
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
    if (pos < 0 || pos >= kPickerPositions || s < 0 || s >= kInsertSlots)
        return;
    insertsChannel = channelAtPickerPos(pos);
    insertsSlot = static_cast<uint8_t>(s);
    insertsPage = 0;
    showInsertsValues();
    display.synchronizeRefresh();
}

void cMasterParams::insertsChange(int16_t value)
{
    strInsertSlot slot = slotAt(insertsChannel, insertsSlot);
    const insertfx::Desc& d = insertfx::describe(static_cast<insertfx::Type>(slot.type));
    const int dir = value > 0 ? 1 : -1;

    switch (selectedPlaceInserts)
    {
        case kPlaceChannel:
        {
            // Master, Track 1-8, Synth 1-3, Line In, PFX1, PFX2; the big +/- keys jump to the ends.
            int pos = pickerPosOfChannel(insertsChannel) + dir;
            if (value >= kJumpStep)
                pos = kPickerPositions - 1;
            else if (value <= -kJumpStep)
                pos = 0;
            if (pos >= 0 && pos < kPickerPositions)
                insertsChannel = channelAtPickerPos(pos);
            insertsPage = 0;
            break;
        }
        case kPlaceSlot:
        {
            const int s = insertsSlot + dir;
            if (s >= 0 && s < kInsertSlots)
                insertsSlot = static_cast<uint8_t>(s);
            insertsPage = 0;
            break;
        }
        case kPlaceEffect:
        {
            // Steps to the next effect this slot can take: one that is refused (a reverb with the
            // pool empty, a punch-only effect already in another punch-in slot) is skipped. The big
            // keys jump to the ends (Off, Cassette) and from there take the nearest that fits.
            const int current = pickerIndexOf(slot.type);
            int idx = current;
            int step = dir;
            if (value >= kJumpStep)
            {
                idx = pickerCount;
                step = -1;
            }
            else if (value <= -kJumpStep)
            {
                idx = -1;
                step = 1;
            }
            uint8_t firstRefusal = insertfx::kSetSlotOk;
            bool stored = false;
            rememberSlot(insertsChannel, insertsSlot); // CE-CC 1.1.59: to come back to
            for (idx += step; idx >= 0 && idx < pickerCount && idx != current; idx += step)
            {
                if (!allowedOn(insertsChannel, pickerOrder[idx]))
                    continue;
                {
                    bool found = false;
                    uint8_t whyRecall = insertfx::kSetSlotOk;
                    const bool ok = recallSlot(insertsChannel, insertsSlot, pickerOrder[idx], found, &whyRecall);
                    if (found && ok)
                    {
                        stored = true;
                        break;
                    }
                    if (found)
                    {
                        if (firstRefusal == insertfx::kSetSlotOk)
                            firstRefusal = whyRecall;
                        continue;
                    }
                }
                insertfx::Slot defaults;
                insertfx::setDefaults(defaults, pickerOrder[idx]);
                strInsertSlot candidate = slot;
                candidate.type = defaults.type;
                memcpy(candidate.params, defaults.params, sizeof(candidate.params));
                uint8_t why = insertfx::kSetSlotOk;
                if (storeSlot(insertsChannel, insertsSlot, candidate, true, true, &why))
                {
                    stored = true;
                    break;
                }
                if (firstRefusal == insertfx::kSetSlotOk)
                    firstRefusal = why;
            }
            if (!stored)
            {
                if (firstRefusal != insertfx::kSetSlotOk)
                    showRefusal(firstRefusal); // nothing further fits: say why the next one didn't
                break;
            }
            insertsPage = 0;
            newFileManager.setProjectStructChanged();
            break;
        }
        case kPlacePage:
        {
            const int p = insertsPage + dir;
            if (p >= 0 && p < pagesFor(insertsChannel, slot.type))
                insertsPage = static_cast<uint8_t>(p);
            break;
        }
        default:
        {
            const int param = paramAt(insertsChannel, slot.type, insertsPage, selectedPlaceInserts - kPlaceFirstParam);
            if (param == kNoParam)
                return;
            if (isMacroParam(param))
            {
                const int k = kMacroParamBase - param, m = k / 4, dd = (k % 4) / 2;
                strInsertSlot ins = mtInsertSlots[insertsChannel][insertsSlot];
                if (k % 2 == 0) // the target: the shown parameters, then none
                {
                    const int shown = insertfx::shownParams(static_cast<insertfx::Type>(ins.type),
                                                            insertfx::describe(static_cast<insertfx::Type>(ins.type)).count);
                    const auto type = static_cast<insertfx::Type>(ins.type);
                    int at = macroParamOf(ins, m, dd);
                    at = at < 0 ? shown : insertfx::shownIndex(type, at);
                    at = at < 0 ? shown : at;
                    at = at + dir < 0 ? 0 : at + dir > shown ? shown : at + dir;
                    setMacroParam(ins, m, dd, at >= shown ? -1 : insertfx::shownParam(type, at));
                }
                else if (macroParamOf(ins, m, dd) >= 0)
                {
                    int8_t& amt = macroAmtOf(ins, m, dd);
                    const int v = amt + value;
                    amt = static_cast<int8_t>(v < -100 ? -100 : v > 100 ? 100 : v);
                }
                engine.setInsertSlot(insertsChannel, insertsSlot, ins);
                newFileManager.setProjectStructChanged();
                break;
            }
            if (param == kRouteParam)
            {
                const int g = mtInsertGroupOf[insertsChannel] + dir;
                mtInsertGroupOf[insertsChannel] = static_cast<uint8_t>(g < 0 ? 0 : g > kInsertGroups ? kInsertGroups : g);
                engine.refreshGroups();
                newFileManager.setProjectStructChanged();
                break;
            }
            if (param < 0)
            {
                strPunchSlot p = modOf(insertsChannel, insertsSlot);
                const bool withWet = isPunch(insertsChannel);
                auto stepped = [value, dir](int v, int lo, int hi, bool wide) {
                    v += wide ? value : dir;
                    return v < lo ? lo : v > hi ? hi : v;
                };
                auto nextTarget = [&p, dir, withWet](uint8_t target, bool withEnvelope) {
                    uint8_t list[insertfx::kParams + 10];
                    // an insert slot's LFO (no wet, no envelope) can also move its macros
                    const int n = punchTargets(p.type, withEnvelope, withWet, list, !withWet && !withEnvelope);
                    int at = n - 1; // an unknown target counts as None
                    for (int k = 0; k < n; k++)
                    {
                        if (list[k] == target)
                            at = k;
                    }
                    at = at + dir < 0 ? 0 : at + dir >= n ? n - 1 : at + dir;
                    return list[at];
                };
                switch (-1 - param)
                {
                    case kPunchWet: p.wet = static_cast<uint8_t>(stepped(p.wet, 0, punch::kWetMax, true)); break;
                    case kPunchMacro: p.macroTarget = nextTarget(p.macroTarget, true); break;
                    case kPunchEnvTarget: p.envTarget = nextTarget(p.envTarget, false); break;
                    case kPunchEnvAmount:
                        p.envAmount = static_cast<int8_t>(stepped(p.envAmount, -punch::kAmountMax, punch::kAmountMax, true));
                        break;
                    case kPunchAttack: p.envAttack = static_cast<uint8_t>(stepped(p.envAttack, 0, punch::kTimeMax, true)); break;
                    case kPunchDecay: p.envDecay = static_cast<uint8_t>(stepped(p.envDecay, 0, punch::kTimeMax, true)); break;
                    case kPunchSustain: p.envSustain = static_cast<uint8_t>(stepped(p.envSustain, 0, punch::kSustainMax, true)); break;
                    case kPunchRelease: p.release = static_cast<uint8_t>(stepped(p.release, 0, punch::kTimeMax, true)); break;
                    case kPunchMod: p.modMode = static_cast<uint8_t>(stepped(p.modMode, 0, punch::kModCount - 1, false)); break;
                    case kPunchLfoAmount:
                        p.lfoAmount = static_cast<int8_t>(stepped(p.lfoAmount, -punch::kAmountMax, punch::kAmountMax, true));
                        break;
                    case kPunchLfoRate: p.lfoRate = static_cast<uint8_t>(stepped(p.lfoRate, 0, punch::kLfoRateMax, true)); break;
                    default:
                        p.lfoShape = static_cast<uint8_t>(stepped(p.lfoShape, 0, punch::kLfoShapeCount - 1, false));
                        break;
                }
                storeMod(insertsChannel, insertsSlot, p);
                newFileManager.setProjectStructChanged();
                break;
            }
            if (slot.type == insertfx::kGate && param == insertfx::kGateStepOn)
            {
                setGateStep(slot, gateStepValue(slot) + dir);
                storeSlot(insertsChannel, insertsSlot, slot, false);
                newFileManager.setProjectStructChanged();
                break;
            }
            const insertfx::ParamDesc& p = d.p[param];
            // Wide ranges (0..127) follow the encoder's speed; short ones and lists move by one.
            const int step = p.max - p.min > 40 ? value : dir;
            int v = slot.params[param] + step;
            v = v < p.min ? p.min : v > p.max ? p.max : v;
            slot.params[param] = static_cast<int16_t>(v);
            storeSlot(insertsChannel, insertsSlot, slot, false);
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
    strInsertSlot slot = slotAt(insertsChannel, insertsSlot);
    if (selectedPlaceInserts == kPlaceEffect)
    {
        slot = emptyInsertSlot();
        storeSlot(insertsChannel, insertsSlot, slot, true);
    }
    else if (selectedPlaceInserts >= kPlaceFirstParam)
    {
        const int param = paramAt(insertsChannel, slot.type, insertsPage, selectedPlaceInserts - kPlaceFirstParam);
        if (param == kNoParam)
            return;
        if (isMacroParam(param))
        {
            const int k = kMacroParamBase - param, m = k / 4, dd = (k % 4) / 2;
            strInsertSlot ins = mtInsertSlots[insertsChannel][insertsSlot];
            if (k % 2 == 0)
                setMacroParam(ins, m, dd, m == 0 && dd == 0 ? insertfx::defaultMacro(static_cast<insertfx::Type>(ins.type)) : -1);
            else
                macroAmtOf(ins, m, dd) = 100;
            engine.setInsertSlot(insertsChannel, insertsSlot, ins);
        }
        else if (param == kRouteParam)
        {
            mtInsertGroupOf[insertsChannel] = 0;
            engine.refreshGroups();
            newFileManager.setProjectStructChanged();
        }
        else if (param < 0)
        {
            strPunchSlot p = modOf(insertsChannel, insertsSlot);
            const punch::Settings d = punch::defaultSettings(static_cast<insertfx::Type>(p.type));
            switch (-1 - param)
            {
                case kPunchWet: p.wet = d.wet; break;
                case kPunchMacro: p.macroTarget = d.macroTarget; break;
                case kPunchEnvTarget: p.envTarget = d.envTarget; break;
                case kPunchEnvAmount: p.envAmount = d.envAmount; break;
                case kPunchAttack: p.envAttack = d.envAttack; break;
                case kPunchDecay: p.envDecay = d.envDecay; break;
                case kPunchSustain: p.envSustain = d.envSustain; break;
                case kPunchRelease: p.release = d.release; break;
                case kPunchMod: p.modMode = d.modMode; break;
                case kPunchLfoAmount: p.lfoAmount = d.lfoAmount; break;
                case kPunchLfoRate: p.lfoRate = d.lfoRate; break;
                default: p.lfoShape = d.lfoShape; break;
            }
            storeMod(insertsChannel, insertsSlot, p);
        }
        else
        {
            const insertfx::Desc& d = insertfx::describe(static_cast<insertfx::Type>(slot.type));
            slot.params[param] = d.p[param].def;
            storeSlot(insertsChannel, insertsSlot, slot, false);
        }
    }
    else
    {
        return;
    }
    newFileManager.setProjectStructChanged();
    showInsertsValues();
    display.synchronizeRefresh();
}

// CE-CC 1.1.59: the Effect button on the Effect: the slot skipped or back, its settings kept.
void cMasterParams::insertsToggleBypass()
{
    if (isPunch(insertsChannel))
    {
        strPunchSlot p = mtPunch.slot[punchIndex(insertsChannel, insertsSlot)];
        if (p.type == insertfx::kOff)
            return;
        p.bypass = p.bypass ? 0 : 1;
        engine.setPunchSlot(punchIndex(insertsChannel, insertsSlot), p);
    }
    else
    {
        strInsertSlot ins = mtInsertSlots[insertsChannel][insertsSlot];
        if (ins.type == insertfx::kOff)
            return;
        ins.bypass = ins.bypass ? 0 : 1;
        engine.setInsertSlot(insertsChannel, insertsSlot, ins);
    }
    newFileManager.setProjectStructChanged();
    showInsertsValues();
    display.synchronizeRefresh();
}

// CE-CC 1.1.59: Shift+arrows: the selected slot swaps places with its neighbour, left/right in the
// row or (1.1.61) up/down to the same slot of the next row (all its settings go with it), and stays
// selected. Insert rows swap among themselves, the punch-in rows between them.
void cMasterParams::insertsSwap(int8_t channelStep, int8_t slotStep)
{
    const int other = insertsSlot + slotStep;
    const int pos = pickerPosOfChannel(insertsChannel) + channelStep;
    if (other < 0 || other >= kInsertSlots || pos < 0 || pos >= kPickerPositions)
        return;
    const uint8_t chA = insertsChannel, chB = channelAtPickerPos(pos);
    if (isPunch(chA) != isPunch(chB))
        return;
    const uint8_t a = insertsSlot, b = static_cast<uint8_t>(other);
    if (isPunch(chA))
    {
        const strPunchSlot pa = mtPunch.slot[punchIndex(chA, a)];
        const strPunchSlot pb = mtPunch.slot[punchIndex(chB, b)];
        strPunchSlot off = pa;
        off.type = insertfx::kOff;
        // both empty first, so a reverb or a one-of-a-kind effect is never in twice
        engine.setPunchSlot(punchIndex(chA, a), off);
        engine.setPunchSlot(punchIndex(chB, b), off);
        engine.setPunchSlot(punchIndex(chA, a), pb);
        engine.setPunchSlot(punchIndex(chB, b), pa);
    }
    else
    {
        const strInsertSlot sa = mtInsertSlots[chA][a];
        const strInsertSlot sb = mtInsertSlots[chB][b];
        engine.setInsertSlot(chA, a, emptyInsertSlot());
        engine.setInsertSlot(chB, b, emptyInsertSlot());
        engine.setInsertSlot(chA, a, sb);
        engine.setInsertSlot(chB, b, sa);
        for (int m = 0; m < insertfx::kMacros; m++) // a held macro belonged to the other effect
        {
            insertfx::setMacro(static_cast<insertfx::ChannelId>(chA), a, m, -1);
            insertfx::setMacro(static_cast<insertfx::ChannelId>(chB), b, m, -1);
        }
    }
    insertsChannel = chB;
    insertsSlot = b;
    newFileManager.setProjectStructChanged();
    showInsertsValues();
    display.synchronizeRefresh();
}

// CE-CC 1.1.59: Copy takes the selected slot (effect, settings, LFO, macros); Shift+Copy puts it in
// the selected slot. Between an insert and a punch-in row only the effect and its parameters go.
void cMasterParams::insertsCopy(bool paste)
{
    const bool punchRow = isPunch(insertsChannel);
    if (!paste)
    {
        clipboard.full = true;
        clipboard.fromPunch = punchRow;
        clipboard.ins = punchRow ? emptyInsertSlot() : mtInsertSlots[insertsChannel][insertsSlot];
        clipboard.punch = punchRow ? mtPunch.slot[punchIndex(insertsChannel, insertsSlot)] : strPunchSlot{};
        if (punchRow)
        {
            clipboard.ins.type = clipboard.punch.type;
            memcpy(clipboard.ins.params, clipboard.punch.params, sizeof(clipboard.ins.params));
            setInsertLfoDefaults(clipboard.ins);
        }
        clipboardReady = true;
        const insertfx::Desc& d = insertfx::describe(static_cast<insertfx::Type>(clipboard.ins.type));
        mtPopups.show(0, "Copied", d.name);
        return;
    }
    if (!clipboardReady || !clipboard.full)
        return;
    bool ok;
    if (punchRow && clipboard.fromPunch)
    {
        uint8_t why = insertfx::kSetSlotOk;
        ok = engine.setPunchSlot(punchIndex(insertsChannel, insertsSlot), clipboard.punch, &why);
        if (!ok)
            showRefusal(why);
    }
    else if (!punchRow && !clipboard.fromPunch)
    {
        ok = storeSlot(insertsChannel, insertsSlot, clipboard.ins, false);
    }
    else
    {
        ok = storeSlot(insertsChannel, insertsSlot, clipboard.ins, true);
    }
    if (ok)
    {
        insertsPage = 0;
        newFileManager.setProjectStructChanged();
        const insertfx::Desc& d = insertfx::describe(static_cast<insertfx::Type>(clipboard.ins.type));
        mtPopups.show(0, "Pasted", d.name);
    }
    showInsertsValues();
    display.synchronizeRefresh();
}

// The centre button on a punch-in row: holds the selected slot in, as set (the macro left alone).
void cMasterParams::insertsPreview(bool on)
{
    if (on && previewSlot < 0 && isPunch(insertsChannel))
    {
        previewSlot = punchIndex(insertsChannel, insertsSlot);
        punch::trigger(previewSlot, punch::kSourcePreview, 1);
    }
    else if (!on && previewSlot >= 0)
    {
        punch::trigger(previewSlot, punch::kSourcePreview, 0);
        previewSlot = -1;
    }
}

namespace
{
void functInsertsButton(uint8_t button)
{
    const uint8_t place = button - interfaceButton0;
    // CE-CC 1.1.101: Shift + the last button: the rows' meters show levels or CPU
    if (place == kPlaces - 1 && ModuleBase::buttons->isButtonPressed(interfaceButtonShift))
    {
        masterParams.insertsToggleCpuView();
        return;
    }
    if (place == kPlacePage)
    {
        masterParams.insertsNextPage(); // flips the page; the frame stays where it is
        return;
    }
    masterParams.insertsSelect(place);
}

// CE-CC 1.1.101: Shift held shows the CPU numbers in the slots and the CPU / Meters switch
void functInsertsShift(uint8_t state)
{
    if (state == buttonPress || state == buttonRelease)
        masterParams.insertsShift(state == buttonPress);
}

// CE-CC 1.1.59: Copy, and with Shift held, Paste
void functInsertsCopyButton()
{
    if (masterParams.displayType != cMasterParams::displayMode::inserts)
        return;
    masterParams.insertsCopy(ModuleBase::buttons->isButtonPressed(interfaceButtonShift));
}

void setInsertsButtons()
{
    masterParams.ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    masterParams.ip->clearButton(interfaceButtonShift);
    for (uint8_t b = interfaceButton0; b <= interfaceButton7; b++)
    {
        masterParams.ip->setButtonObj(b, buttonPress, functInsertsButton);
    }
    masterParams.ip->setButtonObj(interfaceButtonCopy, buttonPress, functInsertsCopyButton);
    masterParams.ip->setButtonObj(interfaceButtonShift, functInsertsShift);
}
} // namespace

