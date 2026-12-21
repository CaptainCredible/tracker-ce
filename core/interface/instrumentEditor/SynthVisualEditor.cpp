// CE-CC 1.1.99: the visual synth patch editor (Edit Patch).
//
// Each section of the synth's flat layout (Patch::Metadata::layoutFlat) is a page; the 8 buttons
// pick the page, and a page with more than four settings has more screens (the button's dots;
// press it again for the next). The four settings of the screen go down the left with their
// values, default ticks and macro reach; the right shows a drawing picked from the page: an
// envelope, a filter's response, an LFO, the synth's waveform (voice_render_graph) or bars.
// Shift turns the buttons into Save, Save As, Init, Randomize, Page Rnd, Macros, Lock and Back.
// Delete sets the default, Shift+Delete undoes, Insert compares with the saved patch (or loads
// a WAV on a sample slot). Lock keeps a setting out of Randomize and Page Rnd. Macros turns the
// pages into the patch's macros (CE-CC 1.1.114): their name, value, bipolar and targets. Config > General > Synth editor > Classic brings back the old screen.

#include "instrumentEditor/instrumentEditor.h"

#if GUI_HANDLE_SYNTH

#include "PolySynth/Patch.h"
#include "SdPaths.h"
#include "TrackerImpl.h"

#include "core/interfacePopups.h"
#include "fileBrowser/GlobalFileBrowser.h"
#include "fileManager.h"

#include "interruptsControl.h"
#include "util_math.h"
#include "util_string.h"

#include "mtAudioEngine.h"
#include "synth_PolySynth.h"
#include <cr_section_macros.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

using VisualMeta = polysynth::Patch::Metadata;
using VisualElement = VisualMeta::EditorLayout::EditorElement;

static cInstrumentEditor* VE = &instrumentEditor;

// CE-CC 1.1.101: the live modulation, worked out here from the patch (its envelopes, LFOs and
// modulation routes, found by their names) and the notes the part plays. One envelope run per
// envelope, for the last note: a picture of what the synth does, not a copy of its voices.
struct SynthVisualMod
{
    static constexpr int kEnvs = 4;
    static constexpr int kLfos = 4;
    static constexpr int kRoutes = 16;
    static constexpr int kLfoSrc = 16; // a route's source: an envelope's index, or this + an LFO's

    struct Env
    {
        int section;
        char name[24]; // the section's, lower case
        int16_t partId[6]; // the setting of each part (strSynthVisual::EnvPart), -1 none
        float attack, hold, decay, release; // seconds
        float sustain;                      // 0..1
        uint8_t drum; // CE-CC 1.1.102: a drum page's drum (drumOfName), 0: any note starts it
        // now
        int8_t stage; // -1 idle, 0 attack, 1 hold, 2 decay, 3 sustain, 4 release
        float t;      // seconds into the stage
        float level;
        float from; // the level the release started at
        // CE-CC 1.1.109: the engine tells this one (applyLive): the editor's own run stands still
        bool live;
        bool linear; // CE-CC 1.1.110: the engine says its envelope is straight lines (PSYN_ENV_LINEAR)
        int8_t liveStage; // the engine's last stage, as stage
        float liveLevel;
    };
    struct Lfo
    {
        int section;
        char name[24];
        int16_t rateId, depthId;
        float hz;
        uint8_t shape;
        bool retrigger;
        int cycles; // the drawing's
        // now
        float phase;
        uint32_t cycle;
        float value;
    };
    struct Route
    {
        int8_t src;
        int16_t dest; // a parameter
        float amount; // -1..1 of the setting's bar
    };

    Env env[kEnvs];
    int envs = 0;
    Lfo lfo[kLfos];
    int lfos = 0;
    Route route[kRoutes];
    int routes = 0;

    // what the screen shows: the rows' settings, the page's envelope, LFO and filter cutoff
    int16_t rowParam[strSynthVisual::kRows] = { -1, -1, -1, -1 };
    int pageEnv = -1, pageLfo = -1, pageCutoff = -1;

    // CE-CC 1.1.108: what the engine itself says it does (plugins with PSYN_FLAG_HAS_LIVE_STATE):
    // it takes over from the working out above where it tells
    static constexpr int kLive = 24;
    polysynth::LiveValue live[kLive];
    int liveCount = -1; // -1: the engine does not tell
    struct LiveParam
    {
        int16_t param;
        float now01; // along the setting's bar
    };
    LiveParam liveParam[kLive];
    int liveParams = 0;

    // the notes
    uint32_t noteOns = 0;
    bool held = false;
    bool activityKnown = false;
    uint8_t lastNote = 60; // for the scope's period
    uint32_t lastMs = 0;
    float glow = 0.0f;     // CE-CC 1.1.113: the last note's velocity (0..1) while it sounds
    uint32_t drawMs = 0;   // CE-CC 1.1.111: the plugin's custom drawing, last asked for
    uint32_t drawHash = 0; // and what it drew
    bool animated = false; // the last frame moved something

    // the timing readout
    uint32_t simUs = 0, uiUs = 0;
    uint32_t frames = 0, fpsFrom = 0;
    uint16_t fps = 0;
};

// the editor's own state, kept while it is open
struct SynthVisualState
{
    SynthVisualMod mod;

    // the saved patch's values (changed marks, Compare)
    std::vector<float> baseline;
    std::vector<uint8_t> baselineHas;
    // the edited values while Compare plays the saved ones
    std::vector<float> stash;
    std::vector<uint8_t> stashHas;
    bool compare = false;
    int part = -1; // the synth part all this belongs to
    int wavePage = -1; // the page whose waveform v.wave holds

    struct UndoStep
    {
        int16_t param;
        uint8_t has;
        float value;
    };
    static constexpr int kUndoSize = 48;
    UndoStep undo[kUndoSize];
    int undoCount = 0;
    int undoNext = 0;
    int lastParam = -1;     // turns of one setting in a row are one undo step
    uint32_t lastMs = 0;

    // CE-CC 1.1.113: settings Randomize and Page Rnd leave alone, by id (kept while the editor is open)
    static constexpr int kLockBits = 512;
    uint32_t locked[kLockBits / 32] = {};
    bool isLocked(int id) const { return id >= 0 && id < kLockBits && (locked[id >> 5] >> (id & 31)) & 1u; }
    void setLocked(int id, bool on)
    {
        if (id < 0 || id >= kLockBits)
            return;
        if (on)
            locked[id >> 5] |= 1u << (id & 31);
        else
            locked[id >> 5] &= ~(1u << (id & 31));
    }
    bool anyLocked() const
    {
        for (uint32_t w : locked)
            if (w != 0)
                return true;
        return false;
    }
};

namespace
{
constexpr int kRows = strSynthVisual::kRows;
constexpr int kGroup = 7;            // pages per button group when there are more than 8 (8th: More)
constexpr uint32_t kUndoMergeMs = 1500;
constexpr int kMaxItems = 64;

char s_pageLabels[8][12];

struct Item
{
    bool slot;
    int id;
};

int partIdx()
{
    return mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
}

// CE-CC 1.1.115: the instrument can change under the editor (the Instrument popup sets it as
// it scrolls, before the editor is left): while it is not a synth nothing here may touch a patch
bool onSynth()
{
    return isSynthInstrument(mtProject.values.lastUsedInstrument);
}

polysynth::Patch& patchRef()
{
    return VE->getSynth()->getPatch(partIdx());
}

uint32_t nowMs()
{
    return TrackerImpl::getInstance()->getPlatform()->getTimer()->millis();
}

int sectionCount(const VisualMeta& meta)
{
    return static_cast<int>(meta.layoutFlat.sections.size());
}

int sectionItems(const VisualMeta& meta, int section, Item* out, int max)
{
    if (section < 0 || section >= sectionCount(meta))
        return 0;
    int n = 0;
    for (const auto& el : meta.layoutFlat.sections[section].elements)
    {
        if (n >= max)
            break;
        if (el.type == VisualElement::Type::kParam && el.id >= 0 && el.id < static_cast<int>(meta.params.size()))
            out[n++] = { false, el.id };
        else if (el.type == VisualElement::Type::kSampleSlot && el.id >= 0 &&
                 el.id < static_cast<int>(meta.sampleSlots.size()))
            out[n++] = { true, el.id };
    }
    return n;
}

// the number a setting's name ends in ("Src 2" -> 2), -1 if none
int slotOf(const char* name)
{
    int end = static_cast<int>(strlen(name));
    while (end > 0 && name[end - 1] == ' ')
        end--;
    int i = end;
    while (i > 0 && name[i - 1] >= '0' && name[i - 1] <= '9')
        i--;
    if (i == end || end - i > 3)
        return -1;
    return atoi(&name[i]);
}

// a page's settings split into screens of up to four. Settings numbered like a mod matrix
// (Src 1, Dest 1, Amt 1, Src 2, ...) get a screen per number, when every number has two or more.
struct PageItems
{
    Item items[kMaxItems];
    int count;
    int screens;
    uint8_t start[kMaxItems];
    uint8_t len[kMaxItems];

    int index(int screen, int row) const { return screen < screens ? start[screen] + row : count; }
};

void buildPage(const VisualMeta& meta, int section, PageItems& pg)
{
    pg.count = sectionItems(meta, section, pg.items, kMaxItems);
    int slot[kMaxItems];
    int distinct = 0, lastSeen = -2;
    for (int i = 0; i < pg.count; i++)
    {
        slot[i] = pg.items[i].slot ? -1 : slotOf(meta.params[pg.items[i].id].displayName.c_str());
        if (slot[i] >= 0 && slot[i] != lastSeen)
            distinct++;
        if (slot[i] >= 0)
            lastSeen = slot[i];
    }
    // every numbered run needs two or more settings, else it is no mod matrix
    bool bySlot = distinct >= 2;
    for (int i = 0; i < pg.count && bySlot;)
    {
        int j = i;
        while (j < pg.count && slot[j] == slot[i])
            j++;
        if (slot[i] >= 0 && j - i < 2)
            bySlot = false;
        i = j;
    }

    pg.screens = 0;
    for (int i = 0; i < pg.count;)
    {
        int j = i + 1;
        while (j < pg.count && j - i < kRows && (!bySlot || slot[j] == slot[i]))
            j++;
        pg.start[pg.screens] = static_cast<uint8_t>(i);
        pg.len[pg.screens] = static_cast<uint8_t>(j - i);
        pg.screens++;
        i = j;
    }
    if (pg.screens == 0)
    {
        pg.start[0] = 0;
        pg.len[0] = 0;
        pg.screens = 1;
    }
}

int screensOf(const VisualMeta& meta, int section)
{
    PageItems pg;
    buildPage(meta, section, pg);
    return pg.screens;
}

// a drum page's own note, from its name: "Kick (C4)" -> 60, "Tom (C0-B3,C5+)" -> the one
// nearest C4. -1 when the name has none.
int pageNote(const char* name)
{
    const char* open = strchr(name, '(');
    if (open == nullptr)
        return -1;
    static const int8_t kSemis[7] = { 9, 11, 0, 2, 4, 5, 7 }; // A..G
    int best = -1;
    for (const char* c = open + 1; *c != 0 && *c != ')'; c++)
    {
        if (*c < 'A' || *c > 'G')
            continue;
        const char* d = c + 1;
        int semi = kSemis[*c - 'A'];
        if (*d == '#')
        {
            semi++;
            d++;
        }
        if (*d < '0' || *d > '9')
            continue;
        const int note = (*d - '0' + 1) * 12 + semi;
        if (note >= 0 && note < 128 && (best < 0 || abs(note - 60) < abs(best - 60)))
            best = note;
    }
    return best;
}

// a value along the parameter's edit curve, 0..1 (as PatchImpl::getParamValueEditMapped)
float editMapped(const VisualMeta::Param& p, float value)
{
    const float lo = static_cast<float>(p.minValue);
    const float hi = static_cast<float>(p.maxValue);
    if (hi <= lo)
        return 0.0f;
    const bool bipolar = lo < 0.0f;
    float t = bipolar ? ((value - lo) / (hi - lo)) * 2.0f - 1.0f : (value - lo) / (hi - lo);
    t = t < (bipolar ? -1.0f : 0.0f) ? (bipolar ? -1.0f : 0.0f) : (t > 1.0f ? 1.0f : t);
    const bool neg = t < 0.0f;
    float a = neg ? -t : t;
    switch (p.editCurve)
    {
        case VisualMeta::Param::Curve::kExponential: a = log10f(a * 9.0f + 1.0f); break;
        case VisualMeta::Param::Curve::kExponentialSteep: a = log10f(a * (1000.0f - 1.0f) + 1.0f) / 3.0f; break;
        case VisualMeta::Param::Curve::kPower: a = powf(a, 1.0f / 2.5f); break;
        default: break;
    }
    t = neg ? -a : a;
    return bipolar ? (t + 1.0f) * 0.5f : t;
}

float paramValue(const polysynth::Patch& patch, const VisualMeta::Param& p, int id)
{
    return patch.getParamValue(id).value_or(p.defaultValue.value_or(static_cast<float>(p.minValue)));
}

void formatValue(const polysynth::Patch& patch, const VisualMeta::Param& p, float value, char* out, int len)
{
    if (p.valueFormatter)
    {
        polystrncpy(out, p.valueFormatter(patch, value).c_str(), len);
        return;
    }
    const float range = static_cast<float>(p.maxValue) - static_cast<float>(p.minValue);
    snprintf(out, len, range < 10.0f && !p.isEnum ? "%.2f" : "%.0f", static_cast<double>(value));
}

void lower(const char* in, char* out, int len)
{
    int i = 0;
    for (; in[i] != 0 && i < len - 1; i++)
        out[i] = (in[i] >= 'A' && in[i] <= 'Z') ? static_cast<char>(in[i] - 'A' + 'a') : in[i];
    out[i] = 0;
}

bool has(const char* text, const char* word)
{
    return strstr(text, word) != nullptr;
}

uint8_t lfoShapeOfText(const char* t)
{
    return has(t, "tri") ? 1
           : (has(t, "saw") || has(t, "ramp") || has(t, "up")) ? (has(t, "down") ? 5 : 2)
           : (has(t, "sq") || has(t, "pul")) ? 3
           : (has(t, "rnd") || has(t, "rand") || has(t, "s&h") || has(t, "s+h") || has(t, "noise")) ? 4
                                                                                                    : 0;
}

bool startsWith(const char* text, const char* word)
{
    return strncmp(text, word, strlen(word)) == 0;
}

// CE-CC 1.1.111: the plugin's own drawing of a page (psyn editor_page); false: the editor picks
bool pluginPage(int section, polysynth::EditorPage& ep)
{
    ep = {};
    for (auto& b : ep.bind)
        b = -1;
    return VE->getSynth()->getEditorPage(partIdx(), section, ep) && ep.widget != 0;
}

// CE-CC 1.1.118: the key a page's screen goes to the plugin with: section + 256 * screen when
// the plugin draws that screen on its own (MORPH's Env: the filter envelope, then the amp one),
// else the section
int pageKey(int section, int screen)
{
    polysynth::EditorPage ep;
    if (screen > 0 && pluginPage(section + 256 * screen, ep))
        return section + 256 * screen;
    return section;
}

// CE-CC 1.1.118: a page holding only one setting that reshapes the pages (an enum that
// invalidates the layout, as MORPH's Edit A/B) is a switch: its button flips the setting
int switchParam(const VisualMeta& meta, int section)
{
    Item items[kMaxItems];
    const int n = sectionItems(meta, section, items, kMaxItems);
    if (n != 1 || items[0].slot)
        return -1;
    const auto& p = meta.params[items[0].id];
    return p.isEnum && p.invalidatesOtherMetadata ? items[0].id : -1;
}

int firstSwitch(const VisualMeta& meta)
{
    for (int sec = 0; sec < sectionCount(meta); sec++)
    {
        const int id = switchParam(meta, sec);
        if (id >= 0)
            return id;
    }
    return -1;
}

// an LFO's shape from its shape setting's text: 0 sine, 1 triangle, 2 saw up, 3 square, 4 random, 5 saw down
uint8_t lfoShapeOfText(const char* t);

uint8_t envPartOf(const char* name)
{
    if (has(name, "attack") || startsWith(name, "att"))
        return strSynthVisual::kEnvAttack;
    if (has(name, "hold"))
        return strSynthVisual::kEnvHold;
    if (has(name, "decay") || startsWith(name, "dec"))
        return strSynthVisual::kEnvDecay;
    if (has(name, "sustain") || startsWith(name, "sus"))
        return strSynthVisual::kEnvSustain;
    if (has(name, "release") || startsWith(name, "rel"))
        return strSynthVisual::kEnvRelease;
    return strSynthVisual::kEnvNone;
}

// CE-CC 1.1.102: the note (tracker numbering, C5 = 60) that plays a drum page's drum. PERC's
// section names give notes that are not the ones it plays, so the drum's name decides; other
// pages named with a note play that note.
int drumNote(const char* sectionName)
{
    const int named = pageNote(sectionName);
    if (named < 0)
        return -1;
    char n[48];
    lower(sectionName, n, sizeof(n));
    if (has(n, "kick") || has(n, "bass drum"))
        return 60; // C5
    if (has(n, "snare"))
        return 62; // D5
    if (has(n, "open"))
        return 66; // F#5
    if (has(n, "hat") || has(n, "hh"))
        return 64; // E5, closed
    if (has(n, "cymbal") || has(n, "crash") || has(n, "ride"))
        return 68; // G#5
    if (has(n, "perc"))
        return 70; // A#5
    if (has(n, "tom"))
        return 72; // C6
    return named;
}

// CE-CC 1.1.102: a drum page's drum, from its name (1 kick, 2 snare, 3 hats, 4 cymbal, 5 perc,
// 6 tom), 0 for other pages; and the drum a note plays on PERC (C5 kick, D5 snare, E5-G5 hats,
// G#5 cymbal, A#5 perc, toms below C5 and from C6)
uint8_t drumOfName(const char* sectionName)
{
    if (pageNote(sectionName) < 0)
        return 0;
    char n[48];
    lower(sectionName, n, sizeof(n));
    return has(n, "kick") ? 1 : has(n, "snare") ? 2 : (has(n, "hat") || has(n, "hh")) ? 3
         : (has(n, "cymbal") || has(n, "crash") || has(n, "ride")) ? 4 : has(n, "perc") ? 5 : has(n, "tom") ? 6 : 0;
}

uint8_t drumOfNote(uint8_t note)
{
    return note < 60 ? 6 : note < 62 ? 1 : note < 64 ? 2 : note < 68 ? 3 : note < 70 ? 4 : note < 72 ? 5 : 6;
}

// the macros' reach on a setting, in its units
bool macroReach(const VisualMeta& meta, int id, float value, float& lo, float& hi)
{
    bool found = false;
    const auto& p = meta.params[id];
    const float range = static_cast<float>(p.maxValue) - static_cast<float>(p.minValue);
    lo = hi = value;
    const int count = std::min<int>(static_cast<int>(meta.macros.size()), static_cast<int>(polysynth::kUserMacroCount));
    for (int m = 0; m < count; m++)
    {
        for (const auto& mod : meta.macros[m].modifiers)
        {
            if (!mod.paramId.has_value() || *mod.paramId != id)
                continue;
            const float delta = p.macroOperation == VisualMeta::Param::MacroOperation::kMult ? value * mod.amount
                                                                                              : range * mod.amount;
            float a = value + delta;
            float b = meta.macros[m].bipolar ? value - delta : value;
            if (a > b)
                std::swap(a, b);
            lo = std::min(lo, a);
            hi = std::max(hi, b);
            found = true;
        }
    }
    lo = std::max(lo, static_cast<float>(p.minValue));
    hi = std::min(hi, static_cast<float>(p.maxValue));
    return found;
}

void pushUndo(SynthVisualState& st, int param, const polysynth::Patch& patch, bool merge)
{
    const uint32_t now = nowMs();
    if (merge && st.lastParam == param && now - st.lastMs < kUndoMergeMs)
    {
        st.lastMs = now;
        return;
    }
    const auto v = patch.getParamValue(param);
    st.undo[st.undoNext] = { static_cast<int16_t>(param), static_cast<uint8_t>(v.has_value()), v.value_or(0.0f) };
    st.undoNext = (st.undoNext + 1) % SynthVisualState::kUndoSize;
    if (st.undoCount < SynthVisualState::kUndoSize)
        st.undoCount++;
    st.lastParam = merge ? param : -1;
    st.lastMs = now;
}

void setParam(polysynth::Patch& patch, int id, polysynth::Patch::optional_paramvalue_t value)
{
    DISABLE_AUDIO_INTERRUPTS();
    patch.setParamValue(id, value, polysynth::Patch::ParamChangeSource::kKnob);
    ENABLE_AUDIO_INTERRUPTS();
}

// Compare on: the saved values play, the edited ones wait in stash; off: they come back
void applyCompare(SynthVisualState& st, polysynth::Patch& patch, bool on)
{
    if (on == st.compare)
        return;
    using OptVal = polysynth::Patch::optional_paramvalue_t;
    DISABLE_AUDIO_INTERRUPTS();
    patch.startBatchUpdate();
    if (on)
    {
        const size_t n = std::min(patch.getMetadata().params.size(), st.baseline.size());
        st.stash.assign(n, 0.0f);
        st.stashHas.assign(n, 0);
        for (size_t i = 0; i < n; i++)
        {
            const auto v = patch.getParamValue(static_cast<int>(i));
            st.stashHas[i] = v.has_value();
            st.stash[i] = v.value_or(0.0f);
        }
        // a setting can change the layout, so the count is checked on each one
        for (size_t i = 0; i < n && i < patch.getMetadata().params.size(); i++)
            patch.setParamValue(static_cast<int>(i), st.baselineHas[i] ? OptVal(st.baseline[i]) : OptVal(),
                                polysynth::Patch::ParamChangeSource::kKnob);
    }
    else
    {
        for (size_t i = 0; i < st.stash.size() && i < patch.getMetadata().params.size(); i++)
            patch.setParamValue(static_cast<int>(i), st.stashHas[i] ? OptVal(st.stash[i]) : OptVal(),
                                polysynth::Patch::ParamChangeSource::kKnob);
    }
    patch.finishBatchUpdate();
    ENABLE_AUDIO_INTERRUPTS();
    st.compare = on;
}

// the button that shows a page, and the first page of the button group shown
int groupStart(int sections, int page)
{
    return sections > 8 ? (page / kGroup) * kGroup : 0;
}

//----------------------------------------------------------------------------------------------
// CE-CC 1.1.101: the live modulation model

constexpr int kModText = cInstrumentEditor::kMaxSynthListStringLen;

uint32_t nowUs()
{
    return TrackerImpl::getInstance()->getPlatform()->getTimer()->micros();
}

// the number in a value's text and what follows it: "120 ms" -> 120, "ms"; false without one
bool numberOf(const char* text, float& value, const char*& unit)
{
    const char* c = text;
    while (*c != 0 && !((*c >= '0' && *c <= '9') || ((*c == '-' || *c == '.') && c[1] >= '0' && c[1] <= '9')))
        c++;
    if (*c == 0)
        return false;
    char* end = nullptr;
    value = strtof(c, &end);
    if (end == c)
        return false;
    while (*end == ' ')
        end++;
    unit = end;
    return true;
}

// seconds from a time's text ("120 ms", "1.5 s"), else from its place on the edit curve (1 ms..10 s)
float secondsOf(const char* lowerText, float mapped01)
{
    float v;
    const char* unit;
    if (numberOf(lowerText, v, unit))
    {
        if (startsWith(unit, "ms"))
            return std::max(0.0f, v / 1000.0f);
        if (unit[0] == 's' && (unit[1] == 0 || unit[1] == ' ' || unit[1] == 'e'))
            return std::max(0.0f, v);
    }
    return 0.001f * powf(10.0f, std::clamp(mapped01, 0.0f, 1.0f) * 4.0f);
}

// cycles a second from a rate's text ("2.5 hz", "1/4" of a bar at the tempo), else 0.05..20 Hz
float hertzOf(const char* lowerText, float mapped01)
{
    float v;
    const char* unit;
    if (numberOf(lowerText, v, unit))
    {
        if (startsWith(unit, "khz"))
            return v * 1000.0f;
        if (startsWith(unit, "hz"))
            return std::max(0.0f, v);
        if ((unit[0] == '/' || unit[0] == ':') && v > 0.0f)
        {
            const float d = strtof(unit + 1, nullptr);
            const float bpm = mtProject.values.globalTempo > 1.0f ? mtProject.values.globalTempo : 120.0f;
            if (d > 0.0f)
                return bpm / 60.0f / (4.0f * v / d); // v/d of a 4/4 bar
        }
        if (startsWith(unit, "s") && v > 0.0f)
            return 1.0f / v;
        if (startsWith(unit, "ms") && v > 0.0f)
            return 1000.0f / v;
    }
    return 0.05f * powf(400.0f, std::clamp(mapped01, 0.0f, 1.0f));
}

// a setting's value as -1..1 (bipolar) or 0..1 of its reach
float amountOf(const VisualMeta::Param& p, float value)
{
    const float lo = static_cast<float>(p.minValue), hi = static_cast<float>(p.maxValue);
    const float reach = lo < 0.0f ? std::max(-lo, hi) : hi;
    return reach > 0.0f ? std::clamp(value / reach, -1.0f, 1.0f) : 0.0f;
}

// a setting's value as text, lower case
void lowerText(const polysynth::Patch& patch, const VisualMeta& meta, int id, char* out, int len)
{
    char raw[kModText];
    formatValue(patch, meta.params[id], paramValue(patch, meta.params[id], id), raw, sizeof(raw));
    lower(raw, out, len);
}

// a Sync switch that is on (not Off / Free / No)
bool syncOn(const polysynth::Patch& patch, const VisualMeta& meta, int id)
{
    if (id < 0)
        return false;
    char t[kModText];
    lowerText(patch, meta, id, t, sizeof(t));
    return !(has(t, "off") || has(t, "free") || strcmp(t, "no") == 0 || strcmp(t, "0") == 0 || t[0] == 0);
}

// the number in a text ("osc1 pitch" -> 1), -1 if none
int numberIn(const char* text)
{
    for (const char* c = text; *c != 0; c++)
        if (*c >= '0' && *c <= '9')
            return atoi(c);
    return -1;
}

int findEnvByWord(const SynthVisualMod& m, const char* word)
{
    for (int i = 0; i < m.envs; i++)
        if (has(m.env[i].name, word))
            return i;
    return -1;
}

// the nth (from 0) envelope that is not the amp's
int nthModEnv(const SynthVisualMod& m, int n)
{
    for (int i = 0; i < m.envs; i++)
        if (!has(m.env[i].name, "amp") && n-- == 0)
            return i;
    return -1;
}

// a route's source from its name ("lfo 2", "env filter", "envelope 1"); -1 when it is not one
int resolveSource(const SynthVisualMod& m, const char* t)
{
    if (has(t, "lfo"))
    {
        if (m.lfos == 0)
            return -1;
        const int n = numberIn(t);
        return SynthVisualMod::kLfoSrc + (n >= 1 && n <= m.lfos ? n - 1 : 0);
    }
    if (!(has(t, "env") || has(t, "eg") || has(t, "adsr")) || m.envs == 0)
        return -1;
    int e = -1;
    if (has(t, "amp") || has(t, "vca"))
        e = findEnvByWord(m, "amp");
    else if (has(t, "filt") || has(t, "vcf") || has(t, "flt"))
    {
        e = findEnvByWord(m, "filt");
        if (e < 0)
            e = nthModEnv(m, 0);
    }
    else if (has(t, "aux") || has(t, "mod"))
    {
        e = findEnvByWord(m, "aux");
        if (e < 0)
            e = findEnvByWord(m, "mod");
        if (e < 0)
            e = nthModEnv(m, 1);
    }
    else
    {
        const int n = numberIn(t);
        for (int i = 0; i < m.envs && n >= 0 && e < 0; i++)
            if (numberIn(m.env[i].name) == n)
                e = i;
        if (e < 0)
            e = nthModEnv(m, n >= 1 ? n - 1 : 0);
    }
    if (e < 0)
        e = nthModEnv(m, 0);
    return e >= 0 ? e : 0;
}

// a route's destination from its name ("osc1 pitch" -> Tune 1, "env amp s" -> the amp envelope's
// sustain); -1 when none fits
int resolveDest(const SynthVisualMod& m, const VisualMeta& meta, const char* t)
{
    if (strcmp(t, "off") == 0 || strcmp(t, "none") == 0 || strcmp(t, "-") == 0 || t[0] == 0)
        return -1;
    if (startsWith(t, "env") || startsWith(t, "eg"))
    {
        const int e = resolveSource(m, t);
        if (e < 0 || e >= m.envs)
            return -1;
        int end = static_cast<int>(strlen(t));
        while (end > 0 && t[end - 1] == ' ')
            end--;
        if (end >= 2 && t[end - 2] == ' ')
        {
            const char c = t[end - 1];
            const int part = c == 'a'   ? strSynthVisual::kEnvAttack
                             : c == 'h' ? strSynthVisual::kEnvHold
                             : c == 'd' ? strSynthVisual::kEnvDecay
                             : c == 's' ? strSynthVisual::kEnvSustain
                             : c == 'r' ? strSynthVisual::kEnvRelease
                                        : -1;
            if (part > 0)
                return m.env[e].partId[part];
        }
        return -1;
    }

    // the words, each with what a setting may call it
    static const char* const kPitch[] = { "pitch", "tune", "coarse", "semi", nullptr };
    static const char* const kCutoff[] = { "cutoff", "cut", nullptr };
    static const char* const kRes[] = { "reso", "res", "emph", "peak", nullptr };
    static const char* const kShape[] = { "shape", "timbre", "wave", nullptr };
    static const char* const kMix[] = { "mix", "balance", nullptr };
    static const char* const kLevel[] = { "level", "volume", "vol", "gain", nullptr };
    static const char* const kPw[] = { "pw", "width", "pulse", nullptr };
    struct Word
    {
        const char* in;
        const char* const* names;
    };
    static const Word kWords[] = { { "pitch", kPitch }, { "tune", kPitch },  { "cutoff", kCutoff }, { "cut", kCutoff },
                                   { "filter", kCutoff }, { "res", kRes },   { "shape", kShape },   { "timbre", kShape },
                                   { "mix", kMix },     { "level", kLevel }, { "vol", kLevel },     { "pw", kPw },
                                   { "width", kPw } };

    // the text's own words, for those not listed
    char words[4][16] = {};
    int wordCount = 0;
    for (const char* c = t; *c != 0 && wordCount < 4;)
    {
        while (*c != 0 && !(*c >= 'a' && *c <= 'z'))
            c++;
        int n = 0;
        while (*c >= 'a' && *c <= 'z')
        {
            if (n < 15)
                words[wordCount][n++] = *c;
            c++;
        }
        if (n > 0)
            words[wordCount++][n] = 0;
    }
    const int number = numberIn(t);

    int best = -1, bestScore = 2;
    const int params = static_cast<int>(meta.params.size());
    for (int id = 0; id < params; id++)
    {
        char name[kModText];
        lower(meta.params[id].displayName.c_str(), name, sizeof(name));
        int score = 0;
        for (int w = 0; w < wordCount; w++)
        {
            if (strcmp(words[w], "osc") == 0)
                continue;
            const char* const* names = nullptr;
            for (const auto& k : kWords)
                if (strcmp(words[w], k.in) == 0)
                    names = k.names;
            bool hit = false;
            if (names != nullptr)
            {
                for (int i = 0; names[i] != nullptr && !hit; i++)
                    hit = has(name, names[i]);
            }
            else if (strlen(words[w]) >= 3)
            {
                hit = has(name, words[w]);
            }
            if (hit)
                score += 3;
        }
        if (score == 0)
            continue;
        const int own = numberIn(name);
        if (number >= 0 && own >= 0)
        {
            if (own != number)
                continue;
            score += 2;
        }
        else if (number < 0 && own < 0)
        {
            score += 1;
        }
        if (score > bestScore)
        {
            bestScore = score;
            best = id;
        }
    }
    return best;
}

void addRoute(SynthVisualMod& m, int src, int dest, float amount)
{
    if (src < 0 || dest < 0 || m.routes >= SynthVisualMod::kRoutes || fabsf(amount) < 0.001f)
        return;
    for (int r = 0; r < m.routes; r++)
        if (m.route[r].src == src && m.route[r].dest == dest)
            return;
    m.route[m.routes++] = { static_cast<int8_t>(src), static_cast<int16_t>(dest), amount };
}

bool isCutoffName(const char* name, const char* secName)
{
    return has(name, "cutoff") || startsWith(name, "cut") || (has(secName, "filt") && has(name, "freq"));
}

// the model from the patch; the envelopes' and LFOs' runs carry over (by section)
void buildMod(SynthVisualMod& m, const polysynth::Patch& patch)
{
    const auto& meta = patch.getMetadata();
    SynthVisualMod::Env oldEnv[SynthVisualMod::kEnvs];
    SynthVisualMod::Lfo oldLfo[SynthVisualMod::kLfos];
    const int oldEnvs = m.envs, oldLfos = m.lfos;
    memcpy(oldEnv, m.env, sizeof(oldEnv));
    memcpy(oldLfo, m.lfo, sizeof(oldLfo));
    m.envs = m.lfos = m.routes = 0;

    const int sections = sectionCount(meta);
    Item items[kMaxItems];
    char name[kModText], secName[kModText], text[kModText];

    // the envelopes and LFOs first: routes name them (CE-CC 1.1.118: and a plugin's own
    // envelope or LFO on a later screen of a page, keyed section + 256 * screen)
    for (int sec = 0; sec < sections; sec++)
    for (int scr = 0, scrs = screensOf(meta, sec); scr < scrs; scr++)
    {
        const int key = scr == 0 ? sec : sec + 256 * scr;
        {
            polysynth::EditorPage probe;
            if (scr > 0 && !pluginPage(key, probe))
                continue;
        }
        lower(meta.layoutFlat.sections[sec].name.c_str(), secName, sizeof(secName));
        const int count = sectionItems(meta, sec, items, kMaxItems);
        int16_t partId[6] = { -1, -1, -1, -1, -1, -1 };
        int parts = 0;
        int rate = -1, depth = -1, shape = -1, retrig = -1, ratio = -1, sync = -1;
        bool rateNamedLfo = false;
        for (int i = 0; i < count; i++)
        {
            if (items[i].slot)
                continue;
            const int id = items[i].id;
            lower(meta.params[id].displayName.c_str(), name, sizeof(name));
            const uint8_t part = envPartOf(name);
            if (part != strSynthVisual::kEnvNone && partId[part] < 0)
            {
                partId[part] = static_cast<int16_t>(id);
                if (part != strSynthVisual::kEnvHold)
                    parts++;
            }
            if (rate < 0 && (has(name, "rate") || has(name, "speed") || has(name, "freq")) &&
                !isCutoffName(name, secName))
            {
                rate = id;
                rateNamedLfo = has(name, "lfo");
            }
            else if (depth < 0 && (has(name, "depth") || has(name, "amount") || has(name, "amt")))
                depth = id;
            else if (shape < 0 && meta.params[id].isEnum && (has(name, "shape") || has(name, "wave")))
                shape = id;
            else if (retrig < 0 && meta.params[id].isEnum && has(name, "trig"))
                retrig = id;
            if (ratio < 0 && has(name, "ratio"))
                ratio = id;
            if (sync < 0 && meta.params[id].isEnum && has(name, "sync"))
                sync = id;
        }
        if (ratio >= 0 && (rate < 0 || syncOn(patch, meta, sync)))
            rate = ratio;

        // CE-CC 1.1.111: a plugin's page says which settings its envelope or LFO is
        const int params = static_cast<int>(meta.params.size());
        const auto bound = [&](int id) { return id >= 0 && id < params ? id : -1; };
        polysynth::EditorPage ep;
        const bool page = pluginPage(key, ep);
        bool pageEnv = false, pageLfo = false;
        if (page && ep.widget == 1)
        {
            parts = 0;
            for (int role = 0; role < 5; role++)
            {
                partId[1 + role] = static_cast<int16_t>(bound(ep.bind[role]));
                if (partId[1 + role] >= 0 && role != 1)
                    parts++;
            }
            pageEnv = true;
        }
        else if (page && ep.widget == 3 && bound(ep.bind[0]) >= 0)
        {
            rate = ep.bind[0];
            depth = bound(ep.bind[1]);
            shape = bound(ep.bind[2]);
            pageLfo = true;
        }

        if ((pageEnv || ((!page || ep.widget != 3) && (parts >= 2 || (has(secName, "env") && parts >= 1)))) &&
            m.envs < SynthVisualMod::kEnvs)
        {
            auto& e = m.env[m.envs++];
            e = {};
            e.section = key;
            polystrncpy(e.name, secName, sizeof(e.name));
            e.drum = drumOfName(meta.layoutFlat.sections[sec].name.c_str());
            memcpy(e.partId, partId, sizeof(partId));
            const auto timeOf = [&](int part)
            {
                const int id = partId[part];
                if (id < 0)
                    return 0.0f;
                lowerText(patch, meta, id, text, sizeof(text));
                return secondsOf(text, editMapped(meta.params[id], paramValue(patch, meta.params[id], id)));
            };
            e.attack = timeOf(strSynthVisual::kEnvAttack);
            e.hold = timeOf(strSynthVisual::kEnvHold);
            e.decay = timeOf(strSynthVisual::kEnvDecay);
            e.release = timeOf(strSynthVisual::kEnvRelease);
            const int sid = partId[strSynthVisual::kEnvSustain];
            if (sid >= 0)
            {
                const auto& p = meta.params[sid];
                const float range = static_cast<float>(p.maxValue) - static_cast<float>(p.minValue);
                e.sustain = range > 0.0f ? std::clamp((paramValue(patch, p, sid) - static_cast<float>(p.minValue)) / range, 0.0f, 1.0f) : 1.0f;
            }
            else
            {
                e.sustain = partId[strSynthVisual::kEnvDecay] >= 0 ? -1.0f : 1.0f; // -1: no sustain, it ends
            }
            e.stage = -1;
            e.linear = pageEnv && (ep.flags & 1) != 0;
            for (int o = 0; o < oldEnvs; o++)
            {
                if (oldEnv[o].section == key)
                {
                    e.stage = oldEnv[o].stage;
                    e.t = oldEnv[o].t;
                    e.level = oldEnv[o].level;
                    e.from = oldEnv[o].from;
                    e.live = oldEnv[o].live;
                    e.linear = oldEnv[o].linear;
                    e.liveStage = oldEnv[o].liveStage;
                    e.liveLevel = oldEnv[o].liveLevel;
                }
            }
        }
        if ((pageLfo || ((!page || ep.widget == 3) && (has(secName, "lfo") || has(secName, "vib") || rateNamedLfo))) &&
            rate >= 0 && m.lfos < SynthVisualMod::kLfos)
        {
            auto& l = m.lfo[m.lfos++];
            l = {};
            l.section = key;
            polystrncpy(l.name, secName, sizeof(l.name));
            l.rateId = static_cast<int16_t>(rate);
            l.depthId = static_cast<int16_t>(depth);
            const float rate01 = editMapped(meta.params[rate], paramValue(patch, meta.params[rate], rate));
            lowerText(patch, meta, rate, text, sizeof(text));
            l.hz = hertzOf(text, rate01);
            l.cycles = strSynthVisual::lfoCycles(rate01);
            text[0] = 0;
            if (shape >= 0)
                lowerText(patch, meta, shape, text, sizeof(text));
            l.shape = shape < 0 && pageLfo ? static_cast<uint8_t>(std::min<int>(ep.option, 5)) : lfoShapeOfText(text);
            text[0] = 0;
            if (retrig >= 0)
                lowerText(patch, meta, retrig, text, sizeof(text));
            l.retrigger = retrig >= 0 && !has(text, "free") && !has(text, "off");
            for (int o = 0; o < oldLfos; o++)
            {
                if (oldLfo[o].section == key)
                {
                    l.phase = oldLfo[o].phase;
                    l.cycle = oldLfo[o].cycle;
                    l.value = oldLfo[o].value;
                }
            }
        }
    }

    // the routes
    for (int sec = 0; sec < sections; sec++)
    {
        lower(meta.layoutFlat.sections[sec].name.c_str(), secName, sizeof(secName));
        const int count = sectionItems(meta, sec, items, kMaxItems);

        // a matrix: Src N, Dest N and Amt N
        struct Slot
        {
            int src = -1, dest = -1, amt = -1;
        };
        Slot slots[8];
        int cutoff = -1, lfoDest = -1, depth = -1;
        for (int i = 0; i < count; i++)
        {
            if (items[i].slot)
                continue;
            const int id = items[i].id;
            const auto& p = meta.params[id];
            lower(p.displayName.c_str(), name, sizeof(name));
            const int n = slotOf(name);
            if (n >= 1 && n <= 8)
            {
                if (startsWith(name, "src") || startsWith(name, "source"))
                    slots[n - 1].src = id;
                else if (startsWith(name, "dest") || startsWith(name, "dst") || startsWith(name, "target"))
                    slots[n - 1].dest = id;
                else if (startsWith(name, "amt") || startsWith(name, "amount") || startsWith(name, "depth"))
                    slots[n - 1].amt = id;
            }
            if (cutoff < 0 && isCutoffName(name, secName))
                cutoff = id;
            if (lfoDest < 0 && p.isEnum && (has(name, "dest") || has(name, "target")) && n < 0)
                lfoDest = id;
            if (depth < 0 && (has(name, "depth") || has(name, "amount") || has(name, "amt")) && n < 0 && !has(name, "env"))
                depth = id;
        }
        for (const Slot& sl : slots)
        {
            if (sl.src < 0 || sl.dest < 0)
                continue;
            lowerText(patch, meta, sl.src, text, sizeof(text));
            const int src = resolveSource(m, text);
            lowerText(patch, meta, sl.dest, text, sizeof(text));
            const int dest = resolveDest(m, meta, text);
            const float amount = sl.amt >= 0 ? amountOf(meta.params[sl.amt], paramValue(patch, meta.params[sl.amt], sl.amt)) : 1.0f;
            addRoute(m, src, dest, amount);
        }

        // a filter's own envelope and LFO amounts
        if (cutoff >= 0)
        {
            for (int i = 0; i < count; i++)
            {
                if (items[i].slot)
                    continue;
                const int id = items[i].id;
                const auto& p = meta.params[id];
                lower(p.displayName.c_str(), name, sizeof(name));
                const bool amountName = has(name, "amount") || has(name, "amt") || has(name, "depth") || has(name, "mod");
                const float amount = amountOf(p, paramValue(patch, p, id));
                if (has(name, "env") && (amountName || strcmp(name, "env") == 0))
                {
                    int e = findEnvByWord(m, "filt");
                    if (e < 0)
                        e = findEnvByWord(m, "mod");
                    if (e < 0)
                        e = nthModEnv(m, 0);
                    if (e < 0 && m.envs > 0)
                        e = 0;
                    addRoute(m, e, cutoff, amount);
                }
                else if (has(name, "lfo") && m.lfos > 0)
                {
                    addRoute(m, SynthVisualMod::kLfoSrc, cutoff, amount);
                }
            }
        }

        // CE-CC 1.1.102: an amount named after its source and its target ("LFO Pitch", "Pitch Env",
        // "Filter LFO"): the source's words taken out, the rest names the target
        for (int i = 0; i < count; i++)
        {
            if (items[i].slot)
                continue;
            const int id = items[i].id;
            const auto& p = meta.params[id];
            if (p.isEnum)
                continue;
            lower(p.displayName.c_str(), name, sizeof(name));
            const bool lfoName = has(name, "lfo");
            const bool envName = (has(name, "env") || has(name, "eg")) && envPartOf(name) == strSynthVisual::kEnvNone;
            if (!(lfoName || envName) ||
                (slotOf(name) >= 0 && (startsWith(name, "amt") || startsWith(name, "src") || startsWith(name, "dest"))))
                continue;
            if (has(name, "rate") || has(name, "speed") || has(name, "freq") || has(name, "shape") || has(name, "wave") ||
                has(name, "trig") || has(name, "sync") || has(name, "ratio") || has(name, "delay") || has(name, "fade"))
                continue;
            // the words left
            char rest[kModText] = {};
            int n = 0;
            for (const char* c = name; *c != 0;)
            {
                while (*c != 0 && !(*c >= 'a' && *c <= 'z'))
                    c++;
                char word[16];
                int w = 0;
                while (*c >= 'a' && *c <= 'z')
                {
                    if (w < 15)
                        word[w++] = *c;
                    c++;
                }
                word[w] = 0;
                if (w == 0 || strcmp(word, "lfo") == 0 || strcmp(word, "env") == 0 || strcmp(word, "envelope") == 0 ||
                    strcmp(word, "eg") == 0 || strcmp(word, "amount") == 0 || strcmp(word, "amt") == 0 ||
                    strcmp(word, "depth") == 0 || strcmp(word, "mod") == 0 || strcmp(word, "to") == 0)
                    continue;
                if (n + w + 2 < static_cast<int>(sizeof(rest)))
                {
                    if (n > 0)
                        rest[n++] = ' ';
                    memcpy(&rest[n], word, w);
                    n += w;
                    rest[n] = 0;
                }
            }
            if (n == 0)
                continue;
            const int dest = resolveDest(m, meta, rest);
            if (dest < 0 || dest == id)
                continue;
            int src = -1;
            if (lfoName && m.lfos > 0)
            {
                const int num = numberIn(name);
                src = SynthVisualMod::kLfoSrc + (num >= 1 && num <= m.lfos ? num - 1 : 0);
                for (int l = 0; l < m.lfos && num < 1; l++)
                    if (m.lfo[l].section == sec)
                        src = SynthVisualMod::kLfoSrc + l;
            }
            else if (envName && m.envs > 0)
            {
                for (int e = 0; e < m.envs && src < 0; e++)
                    if (m.env[e].section == sec)
                        src = e;
                if (src < 0)
                    src = findEnvByWord(m, "mod");
                if (src < 0)
                    src = has(rest, "filter") || has(rest, "cut") ? findEnvByWord(m, "filt") : -1;
                if (src < 0)
                    src = nthModEnv(m, 0);
                if (src < 0)
                    src = 0;
            }
            addRoute(m, src, dest, amountOf(p, paramValue(patch, p, id)));
        }

        // an LFO's own destination
        for (int l = 0; l < m.lfos; l++)
        {
            if (m.lfo[l].section != sec || lfoDest < 0)
                continue;
            lowerText(patch, meta, lfoDest, text, sizeof(text));
            const int dest = resolveDest(m, meta, text);
            const float amount = depth >= 0 ? amountOf(meta.params[depth], paramValue(patch, meta.params[depth], depth)) : 1.0f;
            addRoute(m, SynthVisualMod::kLfoSrc + l, dest, amount);
        }
    }
}

// a source's value now: an envelope 0..1, an LFO -1..1
float sourceNow(const SynthVisualMod& m, int src)
{
    if (src >= SynthVisualMod::kLfoSrc)
        return src - SynthVisualMod::kLfoSrc < m.lfos ? m.lfo[src - SynthVisualMod::kLfoSrc].value : 0.0f;
    return src < m.envs ? m.env[src].level : 0.0f;
}

// the routes to a setting: their reach and where they have it now, in bar units (0..1)
bool modOf(const SynthVisualMod& m, int param, float base01, float& lo, float& hi, float& now)
{
    bool found = false;
    lo = hi = now = base01;
    for (int r = 0; r < m.routes; r++)
    {
        const auto& rt = m.route[r];
        if (rt.dest != param)
            continue;
        found = true;
        const bool lfo = rt.src >= SynthVisualMod::kLfoSrc;
        const float a = lfo ? -fabsf(rt.amount) : std::min(0.0f, rt.amount);
        const float b = lfo ? fabsf(rt.amount) : std::max(0.0f, rt.amount);
        lo += a;
        hi += b;
        now += rt.amount * sourceNow(m, rt.src);
    }
    lo = std::clamp(lo, 0.0f, 1.0f);
    hi = std::clamp(hi, 0.0f, 1.0f);
    now = std::clamp(now, 0.0f, 1.0f);
    return found;
}

// runs the envelopes and LFOs on by dt seconds
void runMod(SynthVisualMod& m, float dt, bool noteOn, bool held, uint8_t lastNote)
{
    for (int i = 0; i < m.envs; i++)
    {
        auto& e = m.env[i];
        if (e.live)
            continue; // the engine's own report sets it (applyLive)
        // a drum's envelope starts only on its own notes
        if (noteOn && (e.drum == 0 || drumOfNote(lastNote) == e.drum))
        {
            e.stage = 0;
            e.t = 0.0f;
            e.level = 0.0f;
        }
        if (e.stage < 0)
            continue;
        const bool sustains = e.sustain >= 0.0f;
        if (!held && e.stage <= 3 && sustains)
        {
            e.stage = 4;
            e.t = 0.0f;
            e.from = e.level;
        }
        e.t += dt;
        switch (e.stage)
        {
            case 0:
                if (e.t >= e.attack)
                {
                    e.level = 1.0f;
                    e.stage = e.partId[strSynthVisual::kEnvHold] >= 0 ? 1 : 2;
                    e.t = 0.0f;
                }
                else
                {
                    e.level = strSynthVisual::envRise(e.t / e.attack, e.linear);
                }
                break;
            case 1:
                e.level = 1.0f;
                if (e.t >= e.hold)
                {
                    e.stage = 2;
                    e.t = 0.0f;
                }
                break;
            case 2:
            {
                const float target = sustains ? e.sustain : 0.0f;
                if (e.partId[strSynthVisual::kEnvDecay] < 0 || e.t >= e.decay)
                {
                    e.level = target;
                    e.stage = sustains ? 3 : -1;
                    e.t = 0.0f;
                }
                else
                {
                    e.level = target + (1.0f - target) * strSynthVisual::envFall(e.t / e.decay, e.linear);
                }
                break;
            }
            case 3: e.level = e.sustain; break;
            default:
                if (e.t >= e.release)
                {
                    e.level = 0.0f;
                    e.stage = -1;
                }
                else
                {
                    e.level = e.from * strSynthVisual::envFall(e.t / e.release, e.linear);
                }
                break;
        }
    }
    for (int i = 0; i < m.lfos; i++)
    {
        auto& l = m.lfo[i];
        if (noteOn && l.retrigger)
        {
            l.phase = 0.0f;
            l.cycle = 0;
        }
        l.phase += dt * l.hz;
        if (l.phase >= 1.0f)
        {
            const uint32_t whole = static_cast<uint32_t>(l.phase);
            l.cycle += whole;
            l.phase -= static_cast<float>(whole);
        }
        l.value = strSynthVisual::lfoShapeValue(l.shape, l.phase, l.cycle);
    }
}

// the stage's share of its drawing (the sustain sits in the middle of the held part)
float envStageFrac(const SynthVisualMod::Env& e)
{
    const float len = e.stage == 0 ? e.attack : e.stage == 1 ? e.hold : e.stage == 2 ? e.decay : e.stage == 4 ? e.release : 0.0f;
    if (e.stage == 3)
        return 0.5f;
    return len > 0.0f ? std::clamp(e.t / len, 0.0f, 1.0f) : 1.0f;
}

bool routeActive(const SynthVisualMod& m, int param)
{
    for (int r = 0; r < m.routes; r++)
    {
        const auto& rt = m.route[r];
        if (rt.dest == param && (rt.src >= SynthVisualMod::kLfoSrc || (rt.src < m.envs && m.env[rt.src].stage >= 0)))
            return true;
    }
    return false;
}

// CE-CC 1.1.108: the engine's own report over the worked out envelopes, LFOs and settings
void applyLive(SynthVisualMod& m, const polysynth::Patch& patch)
{
    m.liveParams = 0;
    bool told[SynthVisualMod::kEnvs] = {};
    struct Untold // an envelope the engine stopped telling goes back to the editor's own run
    {
        SynthVisualMod& m;
        bool* told;
        ~Untold()
        {
            for (int k = 0; k < m.envs; k++)
                m.env[k].live = told[k];
        }
    } untold{ m, told };
    if (m.liveCount <= 0)
        return;
    const auto& meta = patch.getMetadata();
    const int params = static_cast<int>(meta.params.size());
    for (int i = 0; i < m.liveCount; i++)
    {
        const auto& lv = m.live[i];
        if (lv.paramId < 0 || lv.paramId >= params)
            continue;
        if (lv.kind == 0)
        {
            m.liveParam[m.liveParams++] = { lv.paramId, editMapped(meta.params[lv.paramId], lv.value) };
        }
        else if (lv.kind == 1)
        {
            for (int k = 0; k < m.envs; k++)
            {
                auto& e = m.env[k];
                bool mine = false;
                for (int part = 0; part < 6; part++)
                    mine = mine || e.partId[part] == lv.paramId;
                if (!mine)
                    continue;
                // PSYN_ENV_*: 0 idle, 1 attack, 2 hold, 3 decay, 4 sustain, 5 release; + 0x80 straight lines
                const int psynStage = lv.stage & 0x7F;
                const int8_t stage = static_cast<int8_t>(psynStage <= 5 ? psynStage - 1 : -1);
                e.linear = (lv.stage & 0x80) != 0;
                const float level = std::clamp(lv.value, 0.0f, 1.0f);
                // the release starts from where the engine's level was, by the engine's stages only
                if (stage == 4 && (!e.live || e.liveStage != 4))
                    e.from = std::max(e.live ? e.liveLevel : level, level);
                told[k] = true;
                e.live = true;
                e.liveStage = stage;
                e.liveLevel = level;
                e.stage = stage;
                e.level = level;
                float frac = lv.phase;
                if (frac < 0.0f) // from the level
                {
                    const float sus = e.sustain >= 0.0f ? e.sustain : 0.0f;
                    // the part's share left, then back through the drawn curve (envFall: exp(-5 u))
                    const float left = stage == 0   ? 1.0f - level
                                       : stage == 2 ? (sus < 0.999f ? (level - sus) / (1.0f - sus) : 0.0f)
                                       : stage == 4 ? (e.from > 0.0001f ? level / e.from : 0.0f)
                                                    : 0.5f;
                    if (stage == 1 || stage == 3)
                        frac = 0.5f;
                    else if (e.linear)
                        frac = 1.0f - left;
                    else if (stage == 0)
                        frac = -logf(std::max(1e-4f, 1.0f - level / 1.02f)) / 3.9318256f;
                    else
                        frac = -logf(std::max(1e-4f, left * (1.0f - 0.006737947f) + 0.006737947f)) / 5.0f;
                }
                frac = std::clamp(frac, 0.0f, 1.0f);
                const float len = stage == 0 ? e.attack : stage == 1 ? e.hold : stage == 2 ? e.decay : stage == 4 ? e.release : 0.0f;
                e.t = frac * len;
                break;
            }
        }
        else if (lv.kind == 2)
        {
            for (int k = 0; k < m.lfos; k++)
            {
                auto& l = m.lfo[k];
                if (l.rateId != lv.paramId && l.depthId != lv.paramId)
                    continue;
                const float ph = lv.phase - floorf(lv.phase);
                if (ph < l.phase - 0.5f)
                    l.cycle++;
                l.phase = ph;
                l.value = std::clamp(lv.value, -1.0f, 1.0f);
                break;
            }
        }
    }
}

// a setting's value now as the engine tells it, along its bar
bool liveOf(const SynthVisualMod& m, int param, float& now01)
{
    for (int i = 0; i < m.liveParams; i++)
    {
        if (m.liveParam[i].param == param)
        {
            now01 = m.liveParam[i].now01;
            return true;
        }
    }
    return false;
}

// the model's now into the screen's data; true when something on it moves
bool fillLive(strSynthVisual& v, const SynthVisualMod& m)
{
    bool moving = false;
    for (int r = 0; r < kRows; r++)
    {
        auto& row = v.rows[r];
        row.modulated = false;
        const int param = m.rowParam[r];
        if (param < 0 || !row.used || row.textOnly)
            continue;
        float lo, hi, now;
        const bool routed = modOf(m, param, row.value01, lo, hi, now);
        float live01;
        if (liveOf(m, param, live01))
        {
            // the engine's own value; the reach is the routes' when they are known, else from the
            // setting to where it is now
            const bool moved = fabsf(live01 - row.value01) > 0.002f;
            if (routed || moved)
            {
                row.modulated = true;
                row.modLo01 = routed ? std::min(lo, live01) : std::min(row.value01, live01);
                row.modHi01 = routed ? std::max(hi, live01) : std::max(row.value01, live01);
                row.mod01 = live01;
                moving = moving || moved;
            }
        }
        else if (routed)
        {
            row.modulated = true;
            row.modLo01 = lo;
            row.modHi01 = hi;
            row.mod01 = now;
            moving = moving || routeActive(m, param);
        }
    }

    v.envStage = -1;
    v.envLinear = m.pageEnv >= 0 && m.pageEnv < m.envs && m.env[m.pageEnv].linear;
    if (v.widget == strSynthVisual::kWidgetEnvelope && m.pageEnv >= 0 && m.pageEnv < m.envs)
    {
        const auto& e = m.env[m.pageEnv];
        if (e.stage >= 0)
        {
            v.envStage = e.stage;
            v.envStageFrac = envStageFrac(e);
            v.envLevel = e.level;
            moving = true; // the tick draws once more when it has ended, to take the dot away
        }
    }

    v.lfoPos01 = -1.0f;
    if (v.widget == strSynthVisual::kWidgetLfo && m.pageLfo >= 0 && m.pageLfo < m.lfos)
    {
        const auto& l = m.lfo[m.pageLfo];
        const int cycles = std::max(1, l.cycles);
        v.lfoPos01 = (static_cast<float>(l.cycle % static_cast<uint32_t>(cycles)) + l.phase) / cycles;
        v.lfoCycleBase = l.cycle - l.cycle % static_cast<uint32_t>(cycles); // a random LFO draws its own values
        v.lfoValue = l.value;
        moving = true;
    }

    v.filterMod01 = -1.0f;
    float liveCut01;
    if (v.widget == strSynthVisual::kWidgetFilter && m.pageCutoff >= 0 && liveOf(m, m.pageCutoff, liveCut01))
    {
        if (fabsf(liveCut01 - v.filterCutoff01) > 0.002f)
        {
            v.filterMod01 = liveCut01;
            moving = true;
        }
    }
    else if (v.widget == strSynthVisual::kWidgetFilter && m.pageCutoff >= 0)
    {
        float lo, hi, now;
        if (modOf(m, m.pageCutoff, v.filterCutoff01, lo, hi, now))
        {
            v.filterMod01 = now;
            moving = moving || routeActive(m, m.pageCutoff);
        }
    }
    return moving;
}

// Shift + the page buttons
void functVisualSave();
void functVisualSaveAs();
} // namespace

static void functVisualButtons(uint8_t button);
static void functVisualEncoder(int16_t value);
static void functVisualUp();
static void functVisualDown();
static void functVisualLeft();
static void functVisualRight();
static void functVisualDelete();
static void functVisualInsert();
static void functVisualCopy(uint8_t state);
static void functVisualMiniMiddle(uint8_t state);
static void functVisualShift(uint8_t state);
static void functVisualPads(uint8_t pad, uint8_t state, int16_t velo);
static void functVisualInitConfirm();
static void functVisualInitCancel();

//==============================================================================================

bool cInstrumentEditor::useVisualPatchEditor() const
{
    return mtConfig.common.synthEditorClassic == 0;
}

void cInstrumentEditor::synthVisualTakeBaseline()
{
    if (visualState == nullptr)
        return;
    auto& patch = patchRef();
    const auto& meta = patch.getMetadata();
    const size_t n = meta.params.size();
    visualState->baseline.assign(n, 0.0f);
    visualState->baselineHas.assign(n, 0);
    for (size_t i = 0; i < n; i++)
    {
        const auto v = patch.getParamValue(static_cast<int>(i));
        visualState->baselineHas[i] = v.has_value();
        visualState->baseline[i] = v.value_or(0.0f);
    }
    visualState->compare = false;
    visualState->part = partIdx();
}

// the page dots off the labels, for the screens that do not use them
void cInstrumentEditor::resetSynthVisualLabels()
{
    for (uint8_t i = 0; i < 8; i++)
    {
        display.setRemoveControlStyle(label[i], controlStyleSpecialFx2);
        display.setControlData(label[i], nullptr);
    }
}

void cInstrumentEditor::cleanSynthVisualResources()
{
    if (synthVisualControl >= 0)
    {
        display.setControlData(synthVisualControl, nullptr);
        display.setControlHide(synthVisualControl);
    }
    if (visualState != nullptr && visualState->compare && visualState->part >= 0)
    {
        // leave with the edited patch playing
        applyCompare(*visualState, getSynth()->getPatch(visualState->part), false);
    }
    resetSynthVisualLabels();
    if (visualCenterNote >= 0)
        sequencer.handleNoteOff(Sequencer::GRID_OUTSIDE_PATTERN, visualCenterNote, 0, visualCenterNote + 100);
    visualCenterNote = -1;
    synthscope::part = -1;
    delete visualData;
    visualData = nullptr;
    delete visualState;
    visualState = nullptr;
    visualShiftLabels = false;
    visualMacrosOpen = false;
}

void cInstrumentEditor::showSynthVisualScreen()
{
    if (visualData == nullptr)
        visualData = new strSynthVisual{};
    if (visualState != nullptr && visualState->part != partIdx())
    {
        // another synth instrument: its own saved patch, undo and compare
        if (visualState->compare && visualState->part >= 0)
            applyCompare(*visualState, getSynth()->getPatch(visualState->part), false);
        delete visualState;
        visualState = nullptr;
        visualPage = visualScreen = visualRow = 0;
    }
    if (visualState == nullptr)
    {
        visualState = new SynthVisualState{};
        synthVisualTakeBaseline();
    }
    // CE-CC 1.1.114: back from a keyboard, browser or popup: the Shift labels go with the key
    visualShiftLabels = buttons->isButtonPressed(interfaceButtonShift);

    showTitleBar();

    // the classic editor's controls stay hidden
    display.setControlHide(frameControl);
    display.setControlHide(imgGridControl);
    display.setControlHide(paramsListControl);
    display.setControlHide(modelListControl);
    display.setControlHide(noteLabel);
    display.setControlHide(blankSpaceCover[0]);
    display.setControlHide(blankSpaceCover[1]);
    display.setControlHide(doubleLabelAutomation);
    display.setControlHide(instrumentSynthCCListControl);
    display.setControlHide(instrumentListControl);
    display.setControlHide(filterModeListControl);
    display.setControlHide(list1Control);
    display.setControlHide(list2Control);
    display.setControlHide(list3Control);
    display.setControlHide(list4Control);
    for (uint8_t i = 0; i < 6; i++)
        display.setControlHide(ccNameListControl[i]);
    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlHide(barControl[i]);
        display.setRemoveControlStyle(label[i],
                                      controlStyleShowBitmap | controlStyleBackground | controlStyleLimitTextWidth);
        display.setControlPosition(label[i], (800 / 8) * i + (800 / 16), -1);
        display.setControlSize(label[i], 800 / 8 - 6, -1);
        display.setControlStyle2(label[i], controlStyleCenterX | controlStyleCenterY | controlStyleFont3);
        display.setControlShow(label[i]);
    }

    display.setControlValue(bgLabel, 255);
    display.setControlShow(bgLabel);
    display.refreshControl(bgLabel);

    const Theme& t = display.getTheme();
    visualColors[0] = t.activeListColors[0];
    visualColors[1] = t.activeListColors[2];
    visualColors[2] = t.activeBarColors[0];
    visualColors[3] = t.activeBarColors[3];
    visualColors[4] = t.frameColors[0];
    visualColors[5] = t.yellow;
    visualColors[6] = t.activeListColors[3];
    visualColors[7] = t.waveformColors[0];
    visualColors[8] = t.activeBarColors[4] != t.activeListColors[3] ? t.activeBarColors[4] : t.activeBarColors[3];
    visualColors[9] = t.cyan;
    visualColors[10] = t.green; // CE-CC 1.1.101: modulation

    if (synthVisualControl >= 0)
    {
        display.setControlColors(synthVisualControl, visualColors);
        display.setControlData(synthVisualControl, visualData);
        display.setControlShow(synthVisualControl);
    }

    refreshSynthVisualLabels();
    refreshSynthVisual();
    display.synchronizeRefresh();
    moduleRefresh = 1; // update() runs the tick (see update())
}

void cInstrumentEditor::setSynthVisualScreenFunct()
{
    ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    ip->clearAllPots();

    for (uint8_t i = interfaceButton0; i <= interfaceButton7; i++)
        ip->setButtonObj(i, buttonPress, functVisualButtons);

    ip->setPotObj(interfacePot0, functVisualEncoder);

    ip->setButtonObj(interfaceButtonLeft, buttonPress, functVisualLeft);
    ip->setButtonObj(interfaceButtonRight, buttonPress, functVisualRight);
    ip->setButtonObj(interfaceButtonUp, buttonPress, functVisualUp);
    ip->setButtonObj(interfaceButtonDown, buttonPress, functVisualDown);

    ip->setButtonObj(interfaceButtonDelete, buttonPress, functVisualDelete);
    ip->setButtonObj(interfaceButtonInsert, buttonPress, functVisualInsert);
    ip->setButtonObj(interfaceButtonCopy, functVisualCopy);

    ip->setButtonObj(interfaceButtonMiniMiddle, functVisualMiniMiddle);
    ip->setButtonObj(interfaceButtonShift, functVisualShift);

    ip->setPadsGlobal(functVisualPads);
}

void cInstrumentEditor::refreshSynthVisualLabels()
{
    if (!onSynth())
        return;
    const Theme& t = display.getTheme();

    if (visualShiftLabels)
    {
        // CE-CC 1.1.114: Lock for the selected setting; in macro mode the 6th goes back to the settings
        const int sel = visualState != nullptr && !visualMacroMode ? visualState->mod.rowParam[visualRow < kRows ? visualRow : 0] : -1;
        const bool canLock = sel >= 0;
        const bool isLocked = canLock && visualState->isLocked(sel);
        const char* const kShift[8] = { "Save",     "Save As", "Init", "Randomize", "Page Rnd", visualMacroMode ? "Params" : "Macros",
                                        isLocked ? "Unlock" : "Lock", "Back" };
        const char* const kShift2[8] = { "", "", "Patch", "Patch", "", "", "setting", "" };
        const bool canRandomize = getSynth()->supportsRandomizePatch(partIdx());
        const bool anyLocked = canLock; // the 7th is live when a setting is selected
        for (uint8_t i = 0; i < 8; i++)
        {
            display.setRemoveControlStyle(label[i], controlStyleSpecialFx2);
            display.setControlValue(label[i], 1);
            display.setControlText(label[i], kShift[i]);
            display.setControlText2(label[i], kShift2[i]);
            display.setControlColors(label[i], (i == 3 && !canRandomize) || (i == 6 && !anyLocked) || (i == 4 && visualMacroMode)
                                                 ? t.inactiveButtonLabelsColors
                                                                                  : t.activeButtonLabelsColors);
            display.refreshControl(label[i]);
        }
        return;
    }

    const auto& meta = patchRef().getMetadata();
    if (visualMacroMode) // CE-CC 1.1.114: the buttons are the macros
    {
        for (uint8_t i = 0; i < 8; i++)
        {
            display.setControlValue(label[i], 1);
            display.setControlText2(label[i], "");
            display.setRemoveControlStyle(label[i], controlStyleSpecialFx2);
            const bool exists = i < meta.macros.size();
            polystrncpy(s_pageLabels[i], exists ? meta.macros[i].displayName.c_str() : "", sizeof(s_pageLabels[i]));
            if (exists && s_pageLabels[i][0] == 0)
                snprintf(s_pageLabels[i], sizeof(s_pageLabels[i]), "Macro %d", i + 1);
            display.setControlText(label[i], s_pageLabels[i]);
            display.setControlColors(label[i], i == visualMacro ? t.activeButtonLabelsColors : t.inactiveButtonLabelsColors);
            display.refreshControl(label[i]);
        }
        return;
    }
    const int sections = sectionCount(meta);
    const int first = groupStart(sections, visualPage);
    const bool more = sections > 8;

    for (uint8_t i = 0; i < 8; i++)
    {
        const int section = first + i;
        display.setControlValue(label[i], 1);
        display.setControlText2(label[i], "");
        display.setRemoveControlStyle(label[i], controlStyleSpecialFx2);

        if (more && i == 7)
        {
            display.setControlText(label[i], "More");
            display.setControlColors(label[i], t.activeButtonLabelsColors);
        }
        else if ((more && i >= kGroup) || section >= sections)
        {
            display.setControlText(label[i], "");
            display.setControlColors(label[i], t.inactiveButtonLabelsColors);
        }
        else if (const int sw = switchParam(meta, section); sw >= 0)
        {
            // CE-CC 1.1.118: a switch: its name and what it is set to
            __NOINIT(EXTERNAL_RAM) static char s_switchValue[8][24];
            const auto& p = meta.params[sw];
            polystrncpy(s_pageLabels[i], p.displayName.c_str(), sizeof(s_pageLabels[i]));
            formatValue(patchRef(), p, paramValue(patchRef(), p, sw), s_switchValue[i], sizeof(s_switchValue[i]));
            display.setControlText(label[i], s_pageLabels[i]);
            display.setControlText2(label[i], s_switchValue[i]);
            display.setControlColors(label[i], t.activeButtonLabelsColors);
        }
        else
        {
            const auto& sec = meta.layoutFlat.sections[section];
            polystrncpy(s_pageLabels[i], (sec.shortName.empty() ? sec.name : sec.shortName).c_str(),
                        sizeof(s_pageLabels[i]));
            display.setControlText(label[i], s_pageLabels[i]);
            display.setControlColors(label[i], section == visualPage ? t.activeButtonLabelsColors
                                                                     : t.inactiveButtonLabelsColors);
            const int screens = screensOf(meta, section);
            if (screens > 1)
            {
                visualLabelData[i].dotIndicator.count = static_cast<uint8_t>(std::min(screens, 8));
                visualLabelData[i].dotIndicator.current = section == visualPage ? visualScreen : 255;
                display.setControlData(label[i], &visualLabelData[i]);
                display.setAddControlStyle(label[i], controlStyleSpecialFx2);
            }
        }
        display.refreshControl(label[i]);
    }
}

void cInstrumentEditor::refreshSynthVisual()
{
    if (visualData == nullptr || visualState == nullptr || !onSynth())
        return;
    if (visualMacroMode)
    {
        refreshSynthVisualMacros();
        return;
    }
    visualData->listMode = false;

    const uint32_t startUs = nowUs();
    auto& patch = patchRef();
    const auto& meta = patch.getMetadata();
    strSynthVisual& v = *visualData;
    auto& mod = visualState->mod;
    buildMod(mod, patch);

    const int sections = sectionCount(meta);
    if (visualPage >= sections)
        visualPage = 0;
    if (switchParam(meta, visualPage) >= 0 && sections > 1) // a switch is no page
        visualPage = static_cast<uint8_t>((visualPage + 1) % sections);

    PageItems pg;
    buildPage(meta, visualPage, pg);
    const Item* items = pg.items;
    const int count = pg.count;
    if (visualScreen >= pg.screens)
        visualScreen = 0;
    const int firstItem = pg.start[visualScreen];
    const int rowsUsed = pg.len[visualScreen];
    if (rowsUsed > 0 && visualRow >= rowsUsed)
        visualRow = static_cast<uint8_t>(rowsUsed - 1);

    v.selectedRow = visualRow;
    v.compare = visualState->compare;
    if (sections > 0)
        polystrncpy(v.pageName, meta.layoutFlat.sections[visualPage].name.c_str(), sizeof(v.pageName));
    else
        polystrncpy(v.pageName, "No settings", sizeof(v.pageName));

    // the rows
    for (int r = 0; r < kRows; r++)
    {
        auto& row = v.rows[r];
        row = {};
        v.envPartOfRow[r] = strSynthVisual::kEnvNone;
        mod.rowParam[r] = -1;
        if (r >= rowsUsed)
            continue;
        const Item& it = items[firstItem + r];
        row.used = true;
        if (!it.slot)
        {
            mod.rowParam[r] = static_cast<int16_t>(it.id);
            row.locked = visualState->isLocked(it.id);
        }
        if (it.slot)
        {
            row.textOnly = true;
            polystrncpy(row.name, getSynth()->getSampleSlotName(partIdx(), it.id).c_str(), sizeof(row.name));
            polystrncpy(row.value, getSynth()->getSampleName(partIdx(), it.id).c_str(), sizeof(row.value));
            continue;
        }
        const auto& p = meta.params[it.id];
        const float value = paramValue(patch, p, it.id);
        polystrncpy(row.name, p.displayName.c_str(), sizeof(row.name));
        formatValue(patch, p, value, row.value, sizeof(row.value));
        row.bipolar = p.minValue < 0;
        row.value01 = editMapped(p, value);
        row.hasDefault = p.defaultValue.has_value();
        row.default01 = row.hasDefault ? editMapped(p, *p.defaultValue) : 0.0f;
        row.final01 = editMapped(p, patch.getParamFinalValue(it.id).value_or(value));
        float lo = value, hi = value;
        row.hasMacro = macroReach(meta, it.id, value, lo, hi);
        row.macroLo01 = editMapped(p, lo);
        row.macroHi01 = editMapped(p, hi);
        const auto& st = *visualState;
        if (it.id < static_cast<int>(st.baseline.size()))
        {
            const auto cur = patch.getParamValue(it.id);
            row.changed = cur.has_value() != (st.baselineHas[it.id] != 0) ||
                          (cur.has_value() && fabsf(*cur - st.baseline[it.id]) > 1e-6f);
        }
        char name[kMaxSynthListStringLen];
        lower(p.displayName.c_str(), name, sizeof(name));
        v.envPartOfRow[r] = envPartOf(name);
    }

    // the drawing: picked from the page's name and its settings
    char secName[kMaxSynthListStringLen] = {};
    if (sections > 0)
        lower(meta.layoutFlat.sections[visualPage].name.c_str(), secName, sizeof(secName));

    // CE-CC 1.1.102: the screen's own settings pick first (ACD's Mod page has its LFO on screen 2),
    // then the whole page's
    const auto mapped = [&](int id) { return id < 0 ? 0.0f : editMapped(meta.params[id], paramValue(patch, meta.params[id], id)); };
    const auto text = [&](int id, char* out, int len)
    {
        out[0] = 0;
        if (id >= 0)
        {
            char raw[kMaxSynthListStringLen];
            formatValue(patch, meta.params[id], paramValue(patch, meta.params[id], id), raw, sizeof(raw));
            lower(raw, out, len);
        }
    };

    int cutoff = -1;
    v.widget = strSynthVisual::kWidgetBars;
    polystrncpy(v.widgetName, "Settings", sizeof(v.widgetName));

    // CE-CC 1.1.111: the plugin's own page, when it gives one
    polysynth::EditorPage ep;
    if (sections > 0 && pluginPage(pageKey(visualPage, visualScreen), ep))
    {
        const int params = static_cast<int>(meta.params.size());
        const auto bound = [&](int id) { return id >= 0 && id < params ? id : -1; };
        switch (ep.widget)
        {
            case 1:
                v.widget = strSynthVisual::kWidgetEnvelope;
                polystrncpy(v.widgetName, "Envelope", sizeof(v.widgetName));
                for (int part = 0; part < 6; part++)
                    v.env[part] = -1.0f;
                for (int r = 0; r < kRows; r++)
                    v.envPartOfRow[r] = strSynthVisual::kEnvNone;
                for (int role = 0; role < 5; role++)
                {
                    const int id = bound(ep.bind[role]);
                    if (id < 0)
                        continue;
                    v.env[1 + role] = mapped(id);
                    for (int r = 0; r < kRows; r++)
                        if (mod.rowParam[r] == id)
                            v.envPartOfRow[r] = static_cast<uint8_t>(1 + role);
                }
                break;
            case 2:
            {
                cutoff = bound(ep.bind[0]);
                if (cutoff < 0)
                    break;
                v.widget = strSynthVisual::kWidgetFilter;
                polystrncpy(v.widgetName, "Filter", sizeof(v.widgetName));
                v.filterCutoff01 = mapped(cutoff);
                v.filterRes01 = mapped(bound(ep.bind[1]));
                const int ftype = bound(ep.bind[2]);
                char t[kMaxSynthListStringLen];
                text(ftype, t, sizeof(t));
                v.filterType = ftype < 0 ? static_cast<uint8_t>(std::min<int>(ep.option, 3))
                               : (has(t, "hp") || has(t, "high")) ? 1
                               : (has(t, "bp") || has(t, "band")) ? 2
                               : has(t, "notch")                  ? 3
                                                                  : 0;
                break;
            }
            case 3:
            {
                const int rate = bound(ep.bind[0]);
                if (rate < 0)
                    break;
                v.widget = strSynthVisual::kWidgetLfo;
                polystrncpy(v.widgetName, "LFO", sizeof(v.widgetName));
                v.lfoRate01 = mapped(rate);
                const int depth = bound(ep.bind[1]);
                v.lfoDepth01 = depth >= 0 ? mapped(depth) : 1.0f;
                const int shape = bound(ep.bind[2]);
                char t[kMaxSynthListStringLen];
                text(shape, t, sizeof(t));
                v.lfoShape = shape < 0 ? static_cast<uint8_t>(std::min<int>(ep.option, 5)) : lfoShapeOfText(t);
                break;
            }
            case 4:
                v.widget = strSynthVisual::kWidgetWave;
                polystrncpy(v.widgetName, "Waveform", sizeof(v.widgetName));
                if (visualState->wavePage != visualPage)
                    memset(v.wave, 0, sizeof(v.wave));
                synthVisualTakeWave();
                break;
            case 5:
                v.widget = strSynthVisual::kWidgetCustom;
                polystrncpy(v.widgetName, "Drawing", sizeof(v.widgetName));
                visualState->mod.drawHash = 0;
                synthVisualTakeDrawing();
                break;
            default: break;
        }
        if (v.widget != strSynthVisual::kWidgetBars && ep.title[0] != 0)
        {
            char title[sizeof(ep.title) + 1] = {};
            memcpy(title, ep.title, sizeof(ep.title));
            polystrncpy(v.widgetName, title, sizeof(v.widgetName));
        }
    }

    for (int pass = 0; pass < 2 && v.widget == strSynthVisual::kWidgetBars; pass++)
    {
        const int from = pass == 0 ? firstItem : 0;
        const int to = pass == 0 ? firstItem + rowsUsed : count;
        for (float& e : v.env)
            e = -1.0f;
        int envParts = 0;
        int res = -1, ftype = -1, rate = -1, depth = -1, shape = -1, ratio = -1, sync = -1;
        bool lfoNamed = false;
        cutoff = -1;
        for (int i = from; i < to; i++)
        {
            if (items[i].slot)
                continue;
            const int id = items[i].id;
            const auto& p = meta.params[id];
            char name[kMaxSynthListStringLen];
            lower(p.displayName.c_str(), name, sizeof(name));
            const uint8_t part = envPartOf(name);
            if (part != strSynthVisual::kEnvNone && v.env[part] < 0.0f)
            {
                v.env[part] = editMapped(p, paramValue(patch, p, id));
                if (part != strSynthVisual::kEnvHold)
                    envParts++;
            }
            if (has(name, "lfo"))
                lfoNamed = true;
            if (ratio < 0 && has(name, "ratio"))
                ratio = id;
            if (sync < 0 && p.isEnum && has(name, "sync"))
                sync = id;
            if (cutoff < 0 && isCutoffName(name, secName) && !has(name, "lfo"))
                cutoff = id;
            else if (res < 0 && (has(name, "reso") || startsWith(name, "res") || strcmp(name, "q") == 0 || has(name, "peak") ||
                                 has(name, "emph")))
                res = id;
            else if (ftype < 0 && p.isEnum && (has(name, "type") || has(name, "mode")))
                ftype = id;
            if (rate < 0 && (has(name, "rate") || has(name, "speed") ||
                             ((has(secName, "lfo") || has(name, "lfo")) && has(name, "freq"))))
                rate = id;
            else if (depth < 0 && (has(name, "depth") || has(name, "amount") || has(name, "amt")))
                depth = id;
            else if (shape < 0 && p.isEnum && (has(name, "shape") || has(name, "wave")))
                shape = id;
        }

        // CE-CC 1.1.104: a synced LFO's rate is its ratio (VAP, PHZ: Sync, then Ratio)
        if (ratio >= 0 && (rate < 0 || syncOn(patch, meta, sync)))
            rate = ratio;

        if (envParts >= 2 || (has(secName, "env") && envParts >= 1))
        {
            v.widget = strSynthVisual::kWidgetEnvelope;
            polystrncpy(v.widgetName, "Envelope", sizeof(v.widgetName));
        }
        else if (cutoff >= 0)
        {
            v.widget = strSynthVisual::kWidgetFilter;
            polystrncpy(v.widgetName, "Filter", sizeof(v.widgetName));
            v.filterCutoff01 = mapped(cutoff);
            v.filterRes01 = mapped(res);
            char t[kMaxSynthListStringLen];
            text(ftype, t, sizeof(t));
            v.filterType = (has(t, "hp") || has(t, "high")) ? 1 : (has(t, "bp") || has(t, "band")) ? 2 : has(t, "notch") ? 3 : 0;
        }
        else if ((has(secName, "lfo") || has(secName, "vib") || has(secName, "mod") || lfoNamed) && rate >= 0)
        {
            v.widget = strSynthVisual::kWidgetLfo;
            polystrncpy(v.widgetName, "LFO", sizeof(v.widgetName));
            v.lfoRate01 = mapped(rate);
            v.lfoDepth01 = depth >= 0 ? mapped(depth) : 1.0f;
            char t[kMaxSynthListStringLen];
            text(shape, t, sizeof(t));
            v.lfoShape = lfoShapeOfText(t);
        }
        else if (pass == 1)
        {
            // CE-CC 1.1.102: any other page shows the sound (bars only repeated the settings)
            v.widget = strSynthVisual::kWidgetWave;
            polystrncpy(v.widgetName, "Waveform", sizeof(v.widgetName));
            if (visualState->wavePage != visualPage)
                memset(v.wave, 0, sizeof(v.wave)); // a flat line until a note plays
            synthVisualTakeWave();
        }
    }

    // the live modulation of the page
    mod.pageEnv = mod.pageLfo = -1;
    const int pkey = pageKey(visualPage, visualScreen);
    for (int i = 0; i < mod.envs; i++)
        if (mod.env[i].section == pkey)
            mod.pageEnv = i;
    for (int i = 0; i < mod.lfos; i++)
        if (mod.lfo[i].section == pkey)
            mod.pageLfo = i;
    mod.pageCutoff = v.widget == strSynthVisual::kWidgetFilter ? cutoff : -1;
    applyLive(mod, patch); // the model was built again: the engine's last report over it
    fillLive(v, mod);

    // the help line
    v.help[0] = 0;
    if (visualState->compare)
    {
        polystrncpy(v.help, "Playing the saved patch. Insert or any edit goes back to yours.", sizeof(v.help));
    }
    else if (rowsUsed > 0)
    {
        const Item& it = items[firstItem + visualRow];
        if (it.slot)
        {
            snprintf(v.help, sizeof(v.help), "%s: the encoder picks a sample, Insert loads a WAV",
                     getSynth()->getSampleSlotName(partIdx(), it.id).c_str());
        }
        else
        {
            const auto& p = meta.params[it.id];
            const char* plugHelp = getSynth()->getParamHelp(partIdx(), it.id); // CE-CC 1.1.108
            char lo[kMaxSynthListStringLen], hi[kMaxSynthListStringLen], def[kMaxSynthListStringLen];
            formatValue(patch, p, static_cast<float>(p.minValue), lo, sizeof(lo));
            formatValue(patch, p, static_cast<float>(p.maxValue), hi, sizeof(hi));
            if (visualState->isLocked(it.id))
            {
                snprintf(v.help, sizeof(v.help), "%s is locked: Randomize and Page Rnd leave it (Shift: Unlock).",
                         p.displayName.c_str());
            }
            else if (plugHelp != nullptr && plugHelp[0] != 0)
            {
                snprintf(v.help, sizeof(v.help), "%s: %s", p.displayName.c_str(), plugHelp);
            }
            else if (p.defaultValue.has_value())
            {
                formatValue(patch, p, *p.defaultValue, def, sizeof(def));
                snprintf(v.help, sizeof(v.help), "%s: %s to %s, default %s", p.displayName.c_str(), lo, hi, def);
            }
            else
            {
                snprintf(v.help, sizeof(v.help), "%s: %s to %s", p.displayName.c_str(), lo, hi);
            }
        }
    }

    v.showDebug = mtConfig.common.synthEditorDebug != 0;
    mod.uiUs = nowUs() - startUs;

    if (synthVisualControl >= 0)
        display.refreshControl(synthVisualControl);
}

// the synth's waveform into the drawing; false when it is silent (the last one stays)
// CE-CC 1.1.104: the part's own sound as it plays, two periods of the last note from a rising
// zero crossing, so modulation shows in the shape; false when it is quiet
static bool takeScope(int note, int8_t* wave)
{
    __NOINIT(EXTERNAL_RAM) static int16_t buf[synthscope::kSize];
    if (!synthscope::take(buf, synthscope::kSize))
        return false;
    const float hz = 440.0f * powf(2.0f, (note - 69) / 12.0f);
    // two periods, and room before them to find the start; a low note gets less than two
    const int period = std::clamp(static_cast<int>(44100.0f / hz), 16, synthscope::kSize);
    const int window = std::clamp(period * 2, 64, synthscope::kSize * 3 / 4);
    const int search = std::min(period, synthscope::kSize - window - 2);
    int start = synthscope::kSize - window;
    for (int i = start; i > start - search && i > 1; i--)
    {
        if (buf[i - 1] <= 0 && buf[i] > 0)
        {
            start = i;
            break;
        }
    }
    int peak = 0;
    for (int i = start; i < start + window; i++)
        peak = std::max(peak, abs(static_cast<int>(buf[i])));
    if (peak < 33) // about -60 dB
        return false;
    for (int k = 0; k < strSynthVisual::kGraphPoints; k++)
    {
        const int at = start + k * (window - 1) / (strSynthVisual::kGraphPoints - 1);
        wave[k] = static_cast<int8_t>(std::clamp(buf[at] * 100 / peak, -100, 100));
    }
    return true;
}

// CE-CC 1.1.111: the plugin draws a custom page into this (plain data, out of the fast RAM);
// true when the drawing changed
__NOINIT(EXTERNAL_RAM) static strSynthVisual::DrawCmd visualDrawBuf[strSynthVisual::kDrawMax];

bool cInstrumentEditor::synthVisualTakeDrawing()
{
    if (visualData == nullptr || visualState == nullptr)
        return false;
    static_assert(sizeof(strSynthVisual::DrawCmd) == sizeof(polysynth::DrawCmd), "DrawCmd must match");
    strSynthVisual& v = *visualData;
    auto& m = visualState->mod;
    const int selected = visualRow < kRows ? m.rowParam[visualRow] : -1;
    const int n = getSynth()->drawEditor(partIdx(), pageKey(visualPage, visualScreen), selected, strSynthVisual::kDrawW, strSynthVisual::kDrawH,
                                         reinterpret_cast<polysynth::DrawCmd*>(visualDrawBuf), strSynthVisual::kDrawMax);
    v.draw = visualDrawBuf;
    v.drawCount = static_cast<uint16_t>(std::clamp(n, 0, static_cast<int>(strSynthVisual::kDrawMax)));
    // FNV-1a over what it drew: redraw the screen only when it changed
    uint32_t h = 2166136261u;
    const auto* bytes = reinterpret_cast<const uint8_t*>(v.draw);
    for (size_t i = 0; i < v.drawCount * sizeof(strSynthVisual::DrawCmd); i++)
        h = (h ^ bytes[i]) * 16777619u;
    h ^= v.drawCount;
    const bool changed = h != m.drawHash;
    m.drawHash = h;
    return changed;
}

bool cInstrumentEditor::synthVisualTakeWave()
{
    if (visualData == nullptr || visualState == nullptr)
        return false;
    if (synthscope::part == partIdx() && takeScope(visualState->mod.lastNote, visualData->wave))
    {
        visualState->wavePage = visualPage;
        return true;
    }
    float points[strSynthVisual::kGraphPoints];
    DISABLE_AUDIO_INTERRUPTS();
    const bool ok = getSynth()->renderGraph(partIdx(), points, strSynthVisual::kGraphPoints);
    ENABLE_AUDIO_INTERRUPTS();
    float peak = 0.0f;
    if (ok)
        for (float p : points)
            peak = std::max(peak, fabsf(p));
    if (peak <= 0.001f)
        return false;
    const float scale = peak > 1.0f ? 1.0f / peak : 1.0f;
    for (int i = 0; i < strSynthVisual::kGraphPoints; i++)
        visualData->wave[i] = static_cast<int8_t>(std::lround(std::clamp(points[i] * scale, -1.0f, 1.0f) * 100.0f));
    visualState->wavePage = visualPage;
    return true;
}

// from update(): the modulation moves 25 times a second (CE-CC 1.1.101), the waveform page
// redraws as it plays about 16 times a second
void cInstrumentEditor::synthVisualTick()
{
    if (visualData == nullptr || visualState == nullptr || synthVisualControl < 0 || !onSynth())
        return;
    const uint32_t now = nowMs();
    auto& m = visualState->mod;
    strSynthVisual& v = *visualData;
    bool refresh = false;

    if (now - m.lastMs >= 40)
    {
        const uint32_t startUs = nowUs();
        const float dt = m.lastMs == 0 ? 0.0f : std::min(0.2f, (now - m.lastMs) / 1000.0f);
        m.lastMs = now;
        uint32_t noteOns = 0;
        bool held = false;
        bool noteOn = false;
        uint8_t lastNote = 0;
        uint8_t lastVelocity = 100;
        if (getSynth()->getNoteActivity(partIdx(), noteOns, held, lastNote, lastVelocity))
        {
            noteOn = m.activityKnown && noteOns != m.noteOns;
            m.noteOns = noteOns;
            m.activityKnown = true;
        }
        m.held = held;
        if (noteOn)
            m.lastNote = lastNote;
        // CE-CC 1.1.113: the drawing brightens with the note's velocity, held while it is, then fades
        const float glowWas = m.glow;
        if (noteOn)
            m.glow = std::clamp(lastVelocity / 127.0f, 0.0f, 1.0f);
        else if (!held)
            m.glow = m.glow < 0.01f ? 0.0f : m.glow * expf(-dt / 0.35f);
        v.glow = m.glow;
        const bool glowMoved = fabsf(m.glow - glowWas) > 0.003f;
        runMod(m, dt, noteOn, held, lastNote);
        m.liveCount = getSynth()->getLiveValues(partIdx(), m.live, SynthVisualMod::kLive);
        applyLive(m, patchRef());
        const bool moving = fillLive(v, m) || glowMoved;
        refresh = moving || m.animated;
        m.animated = moving;
        m.simUs = nowUs() - startUs;
    }

    // the scope captures only while a waveform shows
    synthscope::part = static_cast<int8_t>(v.widget == strSynthVisual::kWidgetWave ? partIdx() : -1);
    if (v.widget == strSynthVisual::kWidgetWave && now - visualTickMs >= 40)
    {
        visualTickMs = now;
        if (synthVisualTakeWave())
            refresh = true;
    }

    if (v.widget == strSynthVisual::kWidgetCustom && now - m.drawMs >= 40)
    {
        m.drawMs = now;
        if (visualMacroMode ? synthVisualMacroDrawing() : synthVisualTakeDrawing())
            refresh = true;
    }

    v.showDebug = mtConfig.common.synthEditorDebug != 0;
    if (now - m.fpsFrom >= 1000)
    {
        m.fps = static_cast<uint16_t>(m.frames * 1000 / std::max<uint32_t>(1, now - m.fpsFrom));
        m.frames = 0;
        m.fpsFrom = now;
        refresh = refresh || v.showDebug; // the readout changes at least once a second
    }
    if (v.showDebug)
    {
        snprintf(v.debug, sizeof(v.debug), "sim %lu us  ui %lu us  draw %u us  %u B  %u fps",
                 static_cast<unsigned long>(m.simUs), static_cast<unsigned long>(m.uiUs), v.drawUs, v.listBytes, m.fps);
    }

    if (refresh)
    {
        display.refreshControl(synthVisualControl);
        m.frames++;
    }
}

//==============================================================================================
// editing

void cInstrumentEditor::synthVisualChangeValue(int16_t value)
{
    if (visualState == nullptr || value == 0)
        return;
    if (visualMacroMode)
    {
        synthVisualMacroChange(value);
        return;
    }
    if (visualState->compare)
        synthVisualCompare();

    auto& patch = patchRef();
    const auto& meta = patch.getMetadata();
    PageItems pg;
    buildPage(meta, visualPage, pg);
    const int idx = pg.index(visualScreen, visualRow);
    if (idx >= pg.count)
        return;
    const Item& it = pg.items[idx];
    const int part = partIdx();

    if (it.slot)
    {
        auto samples = getSynth()->listSamples(part);
        if (samples.empty())
            return;
        const int cur = std::max(0, getSynth()->getSampleIndex(part, it.id));
        const int next = std::clamp(cur + (value > 0 ? 1 : -1), 0, static_cast<int>(samples.size()) - 1);
        if (next != cur)
            getSynth()->loadSampleByIndex(part, it.id, next);
    }
    else
    {
        const auto& p = meta.params[it.id];
        pushUndo(*visualState, it.id, patch, true);
        if (p.isEnum)
        {
            const float cur = std::round(paramValue(patch, p, it.id));
            const float next = std::clamp(cur + (value > 0 ? 1.0f : -1.0f), static_cast<float>(p.minValue),
                                          static_cast<float>(p.maxValue));
            setParam(patch, it.id, next);
        }
        else
        {
            // the classic editor's steps along the edit curve (Tracker Mini)
            const float range = std::abs(static_cast<float>(p.maxValue) - static_cast<float>(p.minValue));
            const float precision = range >= 10000 ? range * 0.03f
                                    : range >= 5000 ? range * 0.1f
                                    : range >= 1000 ? range * 0.2f
                                    : range >= 500  ? range * 0.5f
                                    : range >= 100  ? range * 10.0f
                                    : range >= 10   ? range * 20.0f
                                                    : range * 200.0f;
            float pos = patch.getParamValueEditMapped(it.id).value_or(0) * precision;
            pos = std::clamp<float>(pos + value * 2, 0, precision);
            DISABLE_AUDIO_INTERRUPTS();
            patch.setParamValueEditMapped(it.id, pos / precision, polysynth::Patch::ParamChangeSource::kKnob);
            ENABLE_AUDIO_INTERRUPTS();
        }
    }

    getSynth()->setPatchDirty(part);
    refreshSynthVisualLabels(); // a setting can change the layout (invalidatesOtherMetadata)
    refreshSynthVisual();
    display.synchronizeRefresh();
}

void cInstrumentEditor::synthVisualSelectRow(int dir)
{
    if (visualMacroMode)
    {
        synthVisualMacroSelect(dir);
        return;
    }
    const auto& meta = patchRef().getMetadata();
    PageItems pg;
    buildPage(meta, visualPage, pg);
    if (pg.count == 0)
        return;
    const int idx = std::clamp(pg.index(visualScreen, visualRow) + dir, 0, pg.count - 1);
    uint8_t screen = 0;
    while (screen + 1 < pg.screens && idx >= pg.start[screen + 1])
        screen++;
    const bool screenChanged = screen != visualScreen;
    visualScreen = screen;
    visualRow = static_cast<uint8_t>(idx - pg.start[screen]);
    if (visualState)
        visualState->lastParam = -1;
    if (screenChanged)
        refreshSynthVisualLabels();
    refreshSynthVisual();
    display.synchronizeRefresh();
}

void cInstrumentEditor::synthVisualChangePage(int dir)
{
    if (visualMacroMode) // CE-CC 1.1.115: between the lines and the list they pick from
    {
        synthVisualMacroFocus(dir);
        return;
    }
    const int sections = sectionCount(patchRef().getMetadata());
    if (sections == 0)
        return;
    visualPage = static_cast<uint8_t>((visualPage + dir + sections) % sections);
    if (switchParam(patchRef().getMetadata(), visualPage) >= 0 && sections > 1) // CE-CC 1.1.118
        visualPage = static_cast<uint8_t>((visualPage + dir + sections) % sections);
    visualScreen = 0;
    visualRow = 0;
    refreshSynthVisualLabels();
    refreshSynthVisual();
    display.synchronizeRefresh();
}

void cInstrumentEditor::synthVisualPageButton(uint8_t button)
{
    if (visualMacroMode)
    {
        if (button < patchRef().getMetadata().macros.size())
        {
            visualMacro = button;
            visualMacroRow = 0;
            visualMacroFocus = 0;
            refreshSynthVisualLabels();
            refreshSynthVisual();
            display.synchronizeRefresh();
        }
        return;
    }
    const auto& meta = patchRef().getMetadata();
    const int sections = sectionCount(meta);
    const int first = groupStart(sections, visualPage);
    int section;
    if (sections > 8 && button == 7)
    {
        // More: the next group of pages
        section = first + kGroup < sections ? first + kGroup : 0;
    }
    else
    {
        if (sections > 8 && button >= kGroup)
            return;
        section = first + button;
        if (section >= sections)
            return;
    }

    if (const int sw = switchParam(meta, section); sw >= 0)
    {
        // CE-CC 1.1.118: a switch flips (the layout is built again: meta is not used after)
        const auto& p = meta.params[sw];
        const int lo = static_cast<int>(p.minValue), hi = static_cast<int>(p.maxValue);
        int next = static_cast<int>(std::lround(paramValue(patchRef(), p, sw))) + 1;
        if (next > hi)
            next = lo;
        setParam(patchRef(), sw, static_cast<float>(next));
        getSynth()->setPatchDirty(partIdx());
        visualRow = 0;
        if (visualState)
            visualState->lastParam = -1;
        refreshSynthVisualLabels();
        refreshSynthVisual();
        display.synchronizeRefresh();
        return;
    }

    if (section == visualPage)
    {
        // again: its next screen
        visualScreen = static_cast<uint8_t>((visualScreen + 1) % screensOf(meta, section));
    }
    else
    {
        visualPage = static_cast<uint8_t>(section);
        visualScreen = 0;
    }
    visualRow = 0;
    refreshSynthVisualLabels();
    refreshSynthVisual();
    display.synchronizeRefresh();
}

void cInstrumentEditor::synthVisualDefault()
{
    if (visualState == nullptr)
        return;
    if (visualMacroMode)
    {
        synthVisualMacroDelete();
        return;
    }
    if (visualState->compare)
        synthVisualCompare();
    auto& patch = patchRef();
    const auto& meta = patch.getMetadata();
    PageItems pg;
    buildPage(meta, visualPage, pg);
    const int idx = pg.index(visualScreen, visualRow);
    if (idx >= pg.count)
        return;
    const Item& it = pg.items[idx];
    const int part = partIdx();

    if (it.slot)
    {
        const auto& defPath = meta.sampleSlots[it.id].defaultSamplePath;
        if (!defPath.empty())
            getSynth()->loadSampleByPath(part, it.id, SdPaths::synthSamplesDir(newFileManager.getFileSystem()) + "/" + defPath);
        else
            getSynth()->loadSampleByIndex(part, it.id, 0);
    }
    else
    {
        const auto& p = meta.params[it.id];
        if (!p.defaultValue.has_value())
            return;
        pushUndo(*visualState, it.id, patch, false);
        setParam(patch, it.id, p.defaultValue);
    }
    getSynth()->setPatchDirty(part);
    refreshSynthVisualLabels();
    refreshSynthVisual();
    display.synchronizeRefresh();
}

void cInstrumentEditor::synthVisualUndo()
{
    if (visualMacroMode)
        return;
    if (visualState == nullptr)
        return;
    if (visualState->compare)
        synthVisualCompare();
    auto& st = *visualState;
    if (st.undoCount == 0)
    {
        mtPopups.show(0, "Nothing to undo");
        return;
    }
    st.undoNext = (st.undoNext + SynthVisualState::kUndoSize - 1) % SynthVisualState::kUndoSize;
    st.undoCount--;
    st.lastParam = -1;
    const auto step = st.undo[st.undoNext];
    auto& patch = patchRef();
    if (step.param >= 0 && step.param < static_cast<int>(patch.getMetadata().params.size()))
    {
        setParam(patch, step.param,
                 step.has ? polysynth::Patch::optional_paramvalue_t(step.value) : polysynth::Patch::optional_paramvalue_t());
        getSynth()->setPatchDirty(partIdx());
    }
    mtPopups.show(0, "Undo");
    refreshSynthVisualLabels();
    refreshSynthVisual();
    display.synchronizeRefresh();
}

void cInstrumentEditor::synthVisualCompare()
{
    if (visualState == nullptr)
        return;
    applyCompare(*visualState, patchRef(), !visualState->compare);
    refreshSynthVisualLabels();
    refreshSynthVisual();
    display.synchronizeRefresh();
}

void cInstrumentEditor::synthVisualPageRandom()
{
    if (visualState == nullptr)
        return;
    if (visualState->compare)
        synthVisualCompare();
    auto& patch = patchRef();
    const auto& meta = patch.getMetadata();
    Item items[kMaxItems];
    const int count = sectionItems(meta, visualPage, items, kMaxItems);
    int changed = 0;
    for (int i = 0; i < count; i++)
    {
        if (items[i].slot)
            continue;
        const int id = items[i].id;
        const auto& p = meta.params[id];
        char name[kMaxSynthListStringLen];
        lower(p.displayName.c_str(), name, sizeof(name));
        // keep the patch playable: not its level, tuning or what changes the layout; not a locked one
        if (visualState->isLocked(id) || p.invalidatesOtherMetadata || has(name, "vol") || has(name, "level") || has(name, "gain") ||
            has(name, "tune") || has(name, "fine") || has(name, "poly"))
            continue;
        pushUndo(*visualState, id, patch, false);
        if (p.isEnum)
        {
            const int lo = static_cast<int>(p.minValue);
            const int hi = static_cast<int>(p.maxValue);
            setParam(patch, id, static_cast<float>(utilMathRandom::random(lo, hi + 1)));
        }
        else
        {
            const float r = static_cast<float>(utilMathRandom::random(0, 10001)) / 10000.0f;
            DISABLE_AUDIO_INTERRUPTS();
            patch.setParamValueEditMapped(id, r, polysynth::Patch::ParamChangeSource::kKnob);
            ENABLE_AUDIO_INTERRUPTS();
        }
        changed++;
    }
    if (changed > 0)
    {
        getSynth()->setPatchDirty(partIdx());
        mtPopups.show(0, "Page randomized");
    }
    refreshSynthVisualLabels();
    refreshSynthVisual();
    display.synchronizeRefresh();
}

// CE-CC 1.1.113: Copy locks the selected setting against Randomize and Page Rnd, or unlocks it
void cInstrumentEditor::synthVisualToggleLock()
{
    if (visualState == nullptr || visualData == nullptr)
        return;
    const int id = visualState->mod.rowParam[visualRow < kRows ? visualRow : 0];
    if (id < 0)
        return;
    const bool on = !visualState->isLocked(id);
    visualState->setLocked(id, on);
    mtPopups.show(0, on ? "Locked: Randomize leaves it" : "Unlocked");
    if (visualShiftLabels)
        refreshSynthVisualLabels();
    refreshSynthVisual();
    display.synchronizeRefresh();
}

// CE-CC 1.1.113: Randomize, then the locked settings back as they were
void cInstrumentEditor::synthVisualRandomizeKeepingLocks()
{
    struct Kept
    {
        int16_t id;
        polysynth::Patch::optional_paramvalue_t value;
    };
    std::vector<Kept> kept;
    if (visualState != nullptr && visualState->anyLocked())
    {
        auto& patch = patchRef();
        const int params = std::min<int>(static_cast<int>(patch.getMetadata().params.size()), SynthVisualState::kLockBits);
        for (int id = 0; id < params; id++)
            if (visualState->isLocked(id))
                kept.push_back({ static_cast<int16_t>(id), patch.getParamValue(id) });
    }
    randomizeCurrentPatch();
    if (!kept.empty())
    {
        auto& patch = patchRef(); // Randomize may have given the part a new patch
        for (const auto& k : kept)
            setParam(patch, k.id, k.value);
        getSynth()->setPatchDirty(partIdx());
    }
}

// CE-CC 1.1.114: Shift + Macros turns the pages into the macros, and back
void cInstrumentEditor::synthVisualOpenMacros()
{
    if (visualState != nullptr && visualState->compare)
        synthVisualCompare();
    visualMacroMode = !visualMacroMode;
    visualMacroRow = 0;
    visualMacroFocus = 0;
    if (visualMacroMode && visualMacro >= patchRef().getMetadata().macros.size())
        visualMacro = 0;
    if (visualState != nullptr)
        visualState->mod.drawHash = 0;
    refreshSynthVisualLabels();
    refreshSynthVisual();
    display.synchronizeRefresh();
}

void cInstrumentEditor::synthVisualInsert()
{
    if (visualMacroMode)
    {
        synthVisualMacroInsert();
        return;
    }
    const auto& meta = patchRef().getMetadata();
    PageItems pg;
    buildPage(meta, visualPage, pg);
    const Item* items = pg.items;
    const int idx = pg.index(visualScreen, visualRow);
    if (idx < pg.count && items[idx].slot)
    {
        if (visualState != nullptr && visualState->compare)
            synthVisualCompare();
        const int slotId = items[idx].id;
        const int part = partIdx();
        sequencer.stopManualNotes();

        GlobalFileBrowserConfig cfg;
        cfg.mode = GlobalFileBrowserConfig::Mode::kLoadWav;
        cfg.title = "Load Sample - " + getSynth()->getSampleSlotName(part, slotId);
        cfg.initialDirectory = getSynth()->getEngineSampleFolder(part);
        cfg.extensionFilter = ".wav";
        cfg.contextKey = "synth_smp_" + getSynth()->getSynthName(part);
        cfg.returnModule = this;
        cfg.returnModuleOptions = 0;
        cfg.onPadEvent = [](uint8_t pad, uint8_t state, int16_t) { VE->playSynthNoteByPad(pad, state); };
        cfg.onConfirm = [part, slotId](const std::string& fullPath)
        {
            bool ok = VE->getSynth()->loadSampleByPath(part, slotId, fullPath);
            mtPopups.show(0, ok ? "Sample loaded" : "Invalid WAV file");
        };
        openGlobalFileBrowser(cfg);
        return;
    }
    synthVisualCompare();
}

void cInstrumentEditor::synthVisualShiftButton(uint8_t button)
{
    const int part = partIdx();
    switch (button)
    {
        case 0: functVisualSave(); break;
        case 1: functVisualSaveAs(); break;
        case 2:
            if (visualState != nullptr && visualState->compare)
                synthVisualCompare();
            showSynthPatchInitPopup();
            ip->clearButtonsRange(interfaceButton0, interfaceButton7);
            ip->blockAllInputsExcept(interfaceButton6, interfaceButton7);
            ip->setButtonObj(interfaceButton6, buttonPress, functVisualInitCancel);
            ip->setButtonObj(interfaceButton7, buttonPress, functVisualInitConfirm);
            break;
        case 3:
            if (!getSynth()->supportsRandomizePatch(part))
                return;
            if (visualState != nullptr && visualState->compare)
                synthVisualCompare();
            synthVisualRandomizeKeepingLocks(); // the saved patch stays the one Compare plays
            display.setControlHide(noteLabel);
            display.refreshControl(noteLabel);
            showTitleBar();
            refreshSynthVisualLabels();
            refreshSynthVisual();
            display.synchronizeRefresh();
            break;
        case 4:
            if (!visualMacroMode)
                synthVisualPageRandom();
            break;
        case 5: synthVisualOpenMacros(); break; // or back to the settings
        case 6:
            if (!visualMacroMode)
                synthVisualToggleLock();
            break;
        case 7:
            sequencer.stopManualNotes();
            cleanPatchEditorResources();
            mode = mtInstEditModeSynth;
            start(0);
            break;
        default: break;
    }
}

//==============================================================================================
// inputs

namespace
{
void functVisualSave()
{
    const int part = partIdx();
    if (VE->visualState != nullptr && VE->visualState->compare)
        VE->synthVisualCompare();
    std::string curName = VE->getSynth()->getPatchName(part);
    if (curName == Synth::kRandomPatchName)
    {
        functVisualSaveAs();
        return;
    }
    const bool ok = VE->getSynth()->savePatch(part);
    mtPopups.show(0, ok ? "Patch saved" : "Error saving patch");
    if (ok)
    {
        VE->synthVisualTakeBaseline();
        VE->refreshSynthVisual();
        display.synchronizeRefresh();
    }
}

void functVisualSaveAs()
{
    if (VE->visualState != nullptr && VE->visualState->compare)
        VE->synthVisualCompare();
    // the classic Save As: its browser stops this module (the editor's state goes) and comes
    // back to Edit Patch, which takes the saved patch again
    VE->visualShiftLabels = false;
    VE->synthPatchSaveAs();
}
} // namespace

static void functVisualButtons(uint8_t button)
{
    if (VE->buttons->isButtonPressed(interfaceButtonShift))
    {
        VE->synthVisualShiftButton(button);
        return;
    }
    VE->synthVisualPageButton(button);
}

static void functVisualEncoder(int16_t value)
{
    if (VE->keyboardManager.getState()) // CE-CC 1.1.114: naming a macro
    {
#ifdef TRACKER_MINI
        VE->keyboardManager.confirmKey();
#endif
        return;
    }
    VE->synthVisualChangeValue(value);
}

static void functVisualUp()
{
    if (VE->keyboardManager.getState())
    {
        VE->keyboardManager.makeMove('w');
        return;
    }
    VE->synthVisualSelectRow(-1);
}

static void functVisualDown()
{
    if (VE->keyboardManager.getState())
    {
        VE->keyboardManager.makeMove('s');
        return;
    }
    VE->synthVisualSelectRow(1);
}

static void functVisualLeft()
{
    if (VE->keyboardManager.getState())
    {
        VE->keyboardManager.makeMove('a');
        return;
    }
    VE->synthVisualChangePage(-1);
}

static void functVisualRight()
{
    if (VE->keyboardManager.getState())
    {
        VE->keyboardManager.makeMove('d');
        return;
    }
    VE->synthVisualChangePage(1);
}

static void functVisualDelete()
{
    if (VE->buttons->isButtonPressed(interfaceButtonShift))
        VE->synthVisualUndo();
    else
        VE->synthVisualDefault();
}

// CE-CC 1.1.118: Copy copies the set shown (A or B: the switch's), Shift + Copy pastes it
static void functVisualCopy(uint8_t state)
{
    if (state != buttonPress || VE->keyboardManager.getState())
        return;
    VE->synthVisualCopyPaste(VE->buttons->isButtonPressed(interfaceButtonShift));
}

static void functVisualInsert()
{
    VE->synthVisualInsert();
}

static void functVisualMiniMiddle(uint8_t state)
{
    if (VE->keyboardManager.getState())
    {
        if (state == buttonPress)
            VE->keyboardManager.confirmKey();
        return;
    }
    if (mtPopups.getStepPopupState() != enumStepPopups::stepPopupNone)
        return;
    // CE-CC 1.1.100: a page named with its note (PERC's "Snare (D4)") plays that note
    if (state == buttonPress)
    {
        const auto& meta = patchRef().getMetadata();
        const int note = VE->visualPage < sectionCount(meta)
                           ? drumNote(meta.layoutFlat.sections[VE->visualPage].name.c_str())
                           : -1;
        if (note >= 0)
        {
            // played like a pad (CE-CC 1.1.102), so the note is the tracker's, as in a pattern
            if (VE->visualCenterNote >= 0)
                sequencer.handleNoteOff(Sequencer::GRID_OUTSIDE_PATTERN, VE->visualCenterNote, 0,
                                        VE->visualCenterNote + 100);
            VE->visualCenterNote = static_cast<int16_t>(note);
            sequencer.handleNoteOn(Sequencer::GRID_OUTSIDE_PATTERN, note, -1, note + 100);
            return;
        }
    }
    else if (state == buttonRelease && VE->visualCenterNote >= 0)
    {
        sequencer.handleNoteOff(Sequencer::GRID_OUTSIDE_PATTERN, VE->visualCenterNote, 0, VE->visualCenterNote + 100);
        VE->visualCenterNote = -1;
        return;
    }
    VE->synthCommonPreviewButtonFunct(state);
}

static void functVisualShift(uint8_t state)
{
    if (state == buttonPress)
    {
        if (mtPopups.isNoteKeyboardPopupActive())
            mtPopups.toggleNoteKeyboardPopup(InterfacePopups::noteKeyboardOption::kShowEditButtons);
        VE->visualShiftLabels = true;
        VE->refreshSynthVisualLabels();
        display.synchronizeRefresh();
    }
    else if (state == buttonRelease)
    {
        if (mtPopups.isNoteKeyboardPopupActive())
            mtPopups.toggleNoteKeyboardPopup(InterfacePopups::noteKeyboardOption::kForceShow);
        VE->visualShiftLabels = false;
        VE->refreshSynthVisualLabels();
        display.synchronizeRefresh();
    }
}

static void functVisualPads(uint8_t pad, uint8_t state, int16_t)
{
    if (state != buttonPress && state != buttonRelease)
        return;
    VE->playSynthNoteByPad(pad, state, pad);
}

static void functVisualInitConfirm()
{
    VE->initCurrentPatch();
    VE->synthVisualTakeBaseline();
    functVisualInitCancel();
}

static void functVisualInitCancel()
{
    VE->ip->unblockAllInputs();
    mtPopups.hideInfoPopup();
    VE->showSynthPatchEditorScreen();
    VE->setSynthPatchEditorScreenFunct();
}

//==============================================================================================
// CE-CC 1.1.118: copy and paste a set. A synth that keeps its sound twice (MORPH's A and B)
// names the settings "Cutoff A", "Cutoff B" and has a switch for the set shown; Copy keeps the
// shown set's values, Shift + Copy writes them into the set shown, setting by name. The
// clipboard outlives the editor, so a set can go to another part with the same synth.

namespace
{
struct SetClipboard
{
    static constexpr uint32_t kMagic = 0x53455443; // "SETC"
    static constexpr int kMax = 96;
    uint32_t magic;
    int32_t typeId;
    uint8_t count;
    char set[8];
    int16_t id[kMax];
    float value[kMax];
};
__NOINIT(EXTERNAL_RAM) SetClipboard s_setClip;

// a name's set suffix (" A"): true and the base's length when it ends so
bool endsWithSet(const std::string& name, const char* set, size_t& baseLen)
{
    const size_t sl = strlen(set);
    if (sl == 0 || name.size() < sl + 2 || name[name.size() - sl - 1] != ' ' ||
        name.compare(name.size() - sl, sl, set) != 0)
        return false;
    baseLen = name.size() - sl - 1;
    return true;
}
} // namespace

void cInstrumentEditor::synthVisualCopyPaste(bool paste)
{
    if (visualMacroMode || !onSynth())
        return;
    auto& patch = patchRef();
    const auto& meta = patch.getMetadata();
    const int sw = firstSwitch(meta);
    if (sw < 0)
    {
        mtPopups.show(0, "Copy", "This synth has no A and B to copy");
        return;
    }
    char set[8];
    formatValue(patch, meta.params[sw], paramValue(patch, meta.params[sw], sw), set, sizeof(set));
    const int params = static_cast<int>(meta.params.size());
    __NOINIT(EXTERNAL_RAM) static char s_msg[40];

    if (!paste)
    {
        s_setClip.count = 0;
        for (int id = 0; id < params && s_setClip.count < SetClipboard::kMax; id++)
        {
            size_t baseLen = 0;
            if (!endsWithSet(meta.params[id].displayName, set, baseLen))
                continue;
            s_setClip.id[s_setClip.count] = static_cast<int16_t>(id);
            s_setClip.value[s_setClip.count] = paramValue(patch, meta.params[id], id);
            s_setClip.count++;
        }
        s_setClip.magic = SetClipboard::kMagic;
        s_setClip.typeId = meta.instrumentTypeId;
        polystrncpy(s_setClip.set, set, sizeof(s_setClip.set));
        snprintf(s_msg, sizeof(s_msg), "%s copied", set);
        mtPopups.show(0, s_msg);
        return;
    }

    if (s_setClip.magic != SetClipboard::kMagic || s_setClip.count == 0 || s_setClip.typeId != meta.instrumentTypeId)
    {
        mtPopups.show(0, "Paste", "Copy a set of this synth first");
        return;
    }
    // each copied setting into the one of the same name in the set shown
    int done = 0;
    DISABLE_AUDIO_INTERRUPTS();
    patch.startBatchUpdate();
    for (int i = 0; i < s_setClip.count; i++)
    {
        const int from = s_setClip.id[i];
        size_t baseLen = 0;
        if (from < 0 || from >= params || !endsWithSet(meta.params[from].displayName, s_setClip.set, baseLen))
            continue;
        const std::string target = meta.params[from].displayName.substr(0, baseLen) + " " + set;
        for (int id = 0; id < params; id++)
        {
            if (meta.params[id].displayName == target)
            {
                patch.setParamValue(id, s_setClip.value[i], polysynth::Patch::ParamChangeSource::kKnob);
                done++;
                break;
            }
        }
    }
    patch.finishBatchUpdate();
    ENABLE_AUDIO_INTERRUPTS();
    getSynth()->setPatchDirty(partIdx());
    if (strcmp(s_setClip.set, set) == 0)
        snprintf(s_msg, sizeof(s_msg), "%s pasted back", set);
    else
        snprintf(s_msg, sizeof(s_msg), "%s pasted into %s", s_setClip.set, set);
    mtPopups.show(0, done > 0 ? s_msg : "Nothing to paste");
    refreshSynthVisual();
    display.synchronizeRefresh();
}

//==============================================================================================
// CE-CC 1.1.114/115: the macros, in the editor's own page (Shift + Macros), laid out as the
// classic editor's: the buttons are the macros; on the left a user macro's name, value and
// bipolar, then each target's setting and amount (Velocity and Pressure: only the targets); on
// the right the list a line picks from (the settings, or Off / On), else a drawing of what the
// macro reaches. Left / Right move between the two, the encoder sets the line's value.

namespace
{
enum MacroLineKind : uint8_t
{
    kMacroName,
    kMacroValue,
    kMacroBipolar,
    kMacroTarget,
    kMacroAmount,
};
struct MacroLine
{
    uint8_t kind;
    int8_t mod; // the modifier, for a target and its amount
};
constexpr int kMacroMods = cInstrumentEditor::kMaxMacroParamMods;
constexpr int kMacroLinesMax = 3 + kMacroMods * 2;
static_assert(kMacroLinesMax <= strSynthVisual::kListLines);

bool userMacro(const VisualMeta& meta, int macro)
{
    return macro >= 0 && macro < kSynthMacrosCount && macro < static_cast<int>(meta.macros.size()) &&
           !meta.macros[macro].system;
}

int modParam(const VisualMeta::Macro& mc, int mod)
{
    return mod >= 0 && mod < static_cast<int>(mc.modifiers.size()) && mc.modifiers[mod].paramId ? *mc.modifiers[mod].paramId
                                                                                                   : -1;
}

// as the classic editor: every modifier the macro has, and one unassigned after them
int macroLines(const VisualMeta& meta, int macro, MacroLine* out)
{
    if (macro < 0 || macro >= static_cast<int>(meta.macros.size()))
        return 0;
    int n = 0;
    const auto& mc = meta.macros[macro];
    if (userMacro(meta, macro))
    {
        out[n++] = { kMacroName, -1 };
        out[n++] = { kMacroValue, -1 };
        out[n++] = { kMacroBipolar, -1 };
    }
    for (int i = 0; i < kMacroMods; i++)
    {
        out[n++] = { kMacroTarget, static_cast<int8_t>(i) };
        out[n++] = { kMacroAmount, static_cast<int8_t>(i) };
        if (i >= static_cast<int>(mc.modifiers.size()))
            break;
    }
    return n;
}

bool linePicks(uint8_t kind)
{
    return kind == kMacroTarget || kind == kMacroBipolar;
}

const char* macroName(const VisualMeta& meta, int macro, char* buf, int len)
{
    if (macro >= 0 && macro < static_cast<int>(meta.macros.size()) && !meta.macros[macro].displayName.empty())
        polystrncpy(buf, meta.macros[macro].displayName.c_str(), len);
    else
        snprintf(buf, len, "Macro %d", macro + 1);
    return buf;
}

// a setting's position along its bar after `amount` of its range (as the macro moves it)
float reach01(const VisualMeta::Param& p, float value, float amount)
{
    const float range = static_cast<float>(p.maxValue) - static_cast<float>(p.minValue);
    return editMapped(p, std::clamp(value + amount * range, static_cast<float>(p.minValue), static_cast<float>(p.maxValue)));
}

void macroNameButtons(uint8_t button);
} // namespace

void cInstrumentEditor::refreshSynthVisualMacros()
{
    auto& patch = patchRef();
    const auto& meta = patch.getMetadata();
    strSynthVisual& v = *visualData;
    auto& mod = visualState->mod;
    const int part = partIdx();

    MacroLine lines[kMacroLinesMax];
    const int n = macroLines(meta, visualMacro, lines);
    if (visualMacroRow >= n)
        visualMacroRow = static_cast<uint8_t>(n > 0 ? n - 1 : 0);
    const MacroLine sel = n > 0 ? lines[visualMacroRow] : MacroLine{ 0xFF, -1 };
    if (!linePicks(sel.kind))
        visualMacroFocus = 0;

    char name[kMaxSynthListStringLen];
    macroName(meta, visualMacro, name, sizeof(name));
    polystrncpy(v.pageName, name, sizeof(v.pageName));
    v.compare = false;
    v.listMode = true;
    v.focusRight = visualMacroFocus != 0;
    v.listSel = static_cast<uint8_t>(visualMacroRow);
    v.listCount = static_cast<uint8_t>(n);
    for (int r = 0; r < kRows; r++)
    {
        v.rows[r] = {};
        v.envPartOfRow[r] = strSynthVisual::kEnvNone;
        mod.rowParam[r] = -1;
    }
    mod.pageEnv = mod.pageLfo = mod.pageCutoff = -1;

    const auto* mc = visualMacro < meta.macros.size() ? &meta.macros[visualMacro] : nullptr;
    const auto& settings = mtProject.values.synthPart[part];
    const float k = VisualMeta::Macro::ParamModifier::kMaxAmount;
    for (int i = 0; i < n && mc != nullptr; i++)
    {
        auto& ln = v.list[i];
        ln = {};
        const MacroLine& ml = lines[i];
        switch (ml.kind)
        {
            case kMacroName:
                polystrncpy(ln.name, "Macro name", sizeof(ln.name));
                polystrncpy(ln.value, name, sizeof(ln.value));
                break;
            case kMacroValue:
            {
                const int val = visualMacro < kSynthMacrosCount ? settings.macroValue[visualMacro] : 0;
                const int max = getMacroMax(part, visualMacro);
                polystrncpy(ln.name, "Value", sizeof(ln.name));
                ln.kind = mc->bipolar ? 2 : 1;
                if (mc->bipolar)
                    snprintf(ln.value, sizeof(ln.value), "%+d", val - kCCMidValue);
                else
                    snprintf(ln.value, sizeof(ln.value), "%d", val);
                ln.bar01 = max > 0 ? std::clamp(static_cast<float>(val) / max, 0.0f, 1.0f) : 0.0f;
                break;
            }
            case kMacroBipolar:
                polystrncpy(ln.name, "Bipolar", sizeof(ln.name));
                polystrncpy(ln.value, mc->bipolar ? "On" : "Off", sizeof(ln.value));
                break;
            case kMacroTarget:
            {
                const int id = modParam(*mc, ml.mod);
                snprintf(ln.name, sizeof(ln.name), "Parameter %d", ml.mod + 1);
                if (id >= 0)
                    polystrncpy(ln.value, getSynth()->getParamFullName(part, id).c_str(), sizeof(ln.value));
                else
                    polystrncpy(ln.value, "Unassigned", sizeof(ln.value));
                ln.dim = id < 0;
                break;
            }
            default: // amount
            {
                const bool used = modParam(*mc, ml.mod) >= 0;
                const float amount = ml.mod < static_cast<int>(mc->modifiers.size()) ? mc->modifiers[ml.mod].amount : 0.0f;
                snprintf(ln.name, sizeof(ln.name), "Amount %d", ml.mod + 1);
                snprintf(ln.value, sizeof(ln.value), "%+.2f", amount);
                ln.kind = 2;
                ln.bar01 = std::clamp((amount / k + 1.0f) * 0.5f, 0.0f, 1.0f);
                ln.dim = !used;
                break;
            }
        }
    }

    // the right: the list the line picks from, else the drawing
    v.pickCount = 0;
    v.pickSel = -1;
    v.pickFirst = 0;
    v.pickTotal = 0;
    if (mc != nullptr && sel.kind == kMacroTarget)
    {
        const int total = static_cast<int>(meta.params.size()) + 1;
        const int chosen = std::clamp(modParam(*mc, sel.mod) + 1, 0, total - 1);
        const int window = std::min(total, static_cast<int>(strSynthVisual::kPickLines));
        const int first = std::clamp(chosen - window / 2 + 1, 0, total - window);
        for (int i = 0; i < window; i++)
        {
            const int idx = first + i;
            if (idx == 0)
                polystrncpy(v.pick[i], "Unassigned", sizeof(v.pick[i]));
            else
                polystrncpy(v.pick[i], getSynth()->getParamFullName(part, idx - 1).c_str(), sizeof(v.pick[i]));
        }
        v.pickCount = static_cast<uint8_t>(window);
        v.pickSel = static_cast<int8_t>(chosen - first);
        v.pickFirst = static_cast<uint16_t>(first);
        v.pickTotal = static_cast<uint16_t>(total);
        polystrncpy(v.widgetName, "Parameter", sizeof(v.widgetName));
    }
    else if (mc != nullptr && sel.kind == kMacroBipolar)
    {
        polystrncpy(v.pick[0], "Off", sizeof(v.pick[0]));
        polystrncpy(v.pick[1], "On", sizeof(v.pick[1]));
        v.pickCount = 2;
        v.pickSel = mc->bipolar ? 1 : 0;
        v.pickTotal = 2;
        polystrncpy(v.widgetName, "Bipolar", sizeof(v.widgetName));
    }
    else
    {
        polystrncpy(v.widgetName, "Reach", sizeof(v.widgetName));
    }
    v.widget = strSynthVisual::kWidgetCustom;
    mod.drawHash = 0;
    synthVisualMacroDrawing();

    // the help line
    switch (sel.kind)
    {
        case kMacroName: polystrncpy(v.help, "Insert renames the macro.", sizeof(v.help)); break;
        case kMacroValue:
            polystrncpy(v.help, "Where the macro is now, as on the Macros screen. Delete: its default.", sizeof(v.help));
            break;
        case kMacroBipolar:
            polystrncpy(v.help, "On: the macro moves its settings both ways from the middle.", sizeof(v.help));
            break;
        case kMacroTarget:
            polystrncpy(v.help,
                        visualMacroFocus ? "Up / Down pick the setting, Left goes back. Delete: unassign."
                                         : "The encoder or Right (then Up / Down) picks the setting. Delete: unassign.",
                        sizeof(v.help));
            break;
        case kMacroAmount:
            polystrncpy(v.help, "How far the macro moves the setting, either way. Delete: none.", sizeof(v.help));
            break;
        default: polystrncpy(v.help, "This macro has nothing to set.", sizeof(v.help)); break;
    }

    v.showDebug = mtConfig.common.synthEditorDebug != 0;
    if (synthVisualControl >= 0)
        display.refreshControl(synthVisualControl);
}

// the drawing: a lane per target, its setting's bar with where it sits, how far this macro takes
// it (the bracket) and where it is now with every macro; the macro's own value on top
bool cInstrumentEditor::synthVisualMacroDrawing()
{
    if (visualData == nullptr || visualState == nullptr || !onSynth())
        return false;
    strSynthVisual& v = *visualData;
    auto& patch = patchRef();
    const auto& meta = patch.getMetadata();
    const int part = partIdx();
    int count = 0;
    auto put = [&](uint8_t op, uint8_t color, uint8_t width, int x0, int y0, int x1 = 0, int y1 = 0)
    {
        if (count < strSynthVisual::kDrawMax)
            visualDrawBuf[count++] = { op, color, width, 0, static_cast<int16_t>(x0), static_cast<int16_t>(y0),
                                       static_cast<int16_t>(x1), static_cast<int16_t>(y1) };
    };
    constexpr uint8_t kLine = 1, kRect = 2, kPoint = 4;
    constexpr uint8_t kGrid = 1, kSelected = 2, kMod = 3, kDim = 4, kMacro = 7;
    const int w = strSynthVisual::kDrawW;
    const int left = 12, right = w - 12;
    const auto xOf = [&](float t) { return left + static_cast<int>(std::clamp(t, 0.0f, 1.0f) * (right - left)); };

    if (visualMacro < meta.macros.size())
    {
        const auto& mc = meta.macros[visualMacro];
        // the macro's value
        int top = 20;
        if (visualMacro < kSynthMacrosCount && !mc.system)
        {
            const int max = getMacroMax(part, visualMacro);
            const float t = max > 0 ? static_cast<float>(mtProject.values.synthPart[part].macroValue[visualMacro]) / max : 0.0f;
            put(kRect, kGrid, 0, left, top, right, top + 10);
            if (mc.bipolar)
                put(kRect, kMacro, 0, std::min(xOf(0.5f), xOf(t)), top, std::max(xOf(0.5f), xOf(t)), top + 10);
            else
                put(kRect, kMacro, 0, left, top, xOf(t), top + 10);
            top += 34;
        }
        // the targets
        MacroLine lines[kMacroLinesMax];
        const int n = macroLines(meta, visualMacro, lines);
        const int selMod = n > 0 && visualMacroRow < n ? lines[visualMacroRow].mod : -1;
        const float span = mc.bipolar ? 1.0f : 0.0f; // a bipolar macro goes below its setting too
        int lane = 0;
        for (int i = 0; i < static_cast<int>(mc.modifiers.size()) && i < kMacroMods; i++)
        {
            const int id = modParam(mc, i);
            if (id < 0 || id >= static_cast<int>(meta.params.size()))
                continue;
            const auto& p = meta.params[id];
            const float value = paramValue(patch, p, id);
            const float base = editMapped(p, value);
            const float hi = reach01(p, value, mc.modifiers[i].amount);
            const float lo = reach01(p, value, -mc.modifiers[i].amount * span);
            const float now = editMapped(p, patch.getParamFinalValue(id).value_or(value));
            const int y = top + 14 + lane * 46;
            const bool sel = i == selMod;
            put(kLine, kGrid, 48, left, y, right, y);
            put(kLine, sel ? kSelected : kMacro, sel ? 64 : 40, xOf(std::min(lo, hi)), y - 9, xOf(std::max(lo, hi)), y - 9);
            put(kLine, kMacro, 16, xOf(hi), y - 14, xOf(hi), y - 4);
            put(kPoint, kDim, 0, xOf(base), y, 4);
            put(kPoint, sel ? kSelected : kMod, 0, xOf(now), y, 6);
            lane++;
        }
        if (lane == 0)
            put(kLine, kDim, 16, left, top + 14, right, top + 14);
    }

    v.draw = visualDrawBuf;
    v.drawCount = static_cast<uint16_t>(count);
    uint32_t h = 2166136261u;
    const auto* bytes = reinterpret_cast<const uint8_t*>(visualDrawBuf);
    for (size_t i = 0; i < count * sizeof(strSynthVisual::DrawCmd); i++)
        h = (h ^ bytes[i]) * 16777619u;
    h ^= static_cast<uint32_t>(count);
    const bool changed = h != visualState->mod.drawHash;
    visualState->mod.drawHash = h;
    return changed;
}

// Up / Down: the left line, or on the right the list's choice
void cInstrumentEditor::synthVisualMacroSelect(int dir)
{
    if (visualMacroFocus)
    {
        synthVisualMacroPickStep(dir);
        return;
    }
    MacroLine lines[kMacroLinesMax];
    const int n = macroLines(patchRef().getMetadata(), visualMacro, lines);
    if (n == 0)
        return;
    visualMacroRow = static_cast<uint8_t>(std::clamp(visualMacroRow + dir, 0, n - 1));
    refreshSynthVisual();
    display.synchronizeRefresh();
}

// Left / Right: between the lines and the list they pick from
void cInstrumentEditor::synthVisualMacroFocus(int dir)
{
    MacroLine lines[kMacroLinesMax];
    const int n = macroLines(patchRef().getMetadata(), visualMacro, lines);
    const bool picks = n > 0 && visualMacroRow < n && linePicks(lines[visualMacroRow].kind);
    const uint8_t focus = dir > 0 && picks ? 1 : 0;
    if (focus == visualMacroFocus)
        return;
    visualMacroFocus = focus;
    refreshSynthVisual();
    display.synchronizeRefresh();
}

// the right list's choice, `steps` along: a target's setting, or bipolar
void cInstrumentEditor::synthVisualMacroPickStep(int steps)
{
    auto& patch = patchRef();
    const auto& meta = patch.getMetadata();
    const int part = partIdx();
    MacroLine lines[kMacroLinesMax];
    const int n = macroLines(meta, visualMacro, lines);
    if (n == 0 || visualMacroRow >= n || visualMacro >= meta.macros.size())
        return;
    const MacroLine ml = lines[visualMacroRow];
    if (ml.kind == kMacroBipolar)
    {
        synthVisualMacroBipolar(steps > 0);
        return;
    }
    if (ml.kind != kMacroTarget)
        return;
    const int total = static_cast<int>(meta.params.size()) + 1;
    const int cur = std::clamp(modParam(meta.macros[visualMacro], ml.mod) + 1, 0, total - 1);
    const int next = std::clamp(cur + steps, 0, total - 1);
    if (next == cur)
        return;
    DISABLE_AUDIO_INTERRUPTS();
    patch.setMacroModifier(visualMacro, ml.mod, next > 0 ? tiny_optional<int>(next - 1) : std::nullopt);
    ENABLE_AUDIO_INTERRUPTS();
    getSynth()->setPatchDirty(part);
    refreshSynthVisual();
    display.synchronizeRefresh();
}

// the encoder: the line's value
void cInstrumentEditor::synthVisualMacroChange(int16_t value)
{
    auto& patch = patchRef();
    const auto& meta = patch.getMetadata();
    const int part = partIdx();
    MacroLine lines[kMacroLinesMax];
    const int n = macroLines(meta, visualMacro, lines);
    if (n == 0 || visualMacroRow >= n || visualMacro >= meta.macros.size())
        return;
    const MacroLine ml = lines[visualMacroRow];
    if (linePicks(ml.kind))
    {
        synthVisualMacroPickStep(value);
        return;
    }
    if (ml.kind == kMacroValue && visualMacro < kSynthMacrosCount)
    {
        changeSynthMacro(visualMacro, value);
    }
    else if (ml.kind == kMacroAmount && modParam(meta.macros[visualMacro], ml.mod) >= 0)
    {
        const float k = VisualMeta::Macro::ParamModifier::kMaxAmount;
        const float amount = std::clamp((meta.macros[visualMacro].modifiers[ml.mod].amount * 100.0f + value) / 100.0f, -k, k);
        DISABLE_AUDIO_INTERRUPTS();
        patch.setMacroModifierAmount(visualMacro, ml.mod, amount);
        ENABLE_AUDIO_INTERRUPTS();
        getSynth()->setPatchDirty(part);
    }
    else
    {
        return;
    }
    refreshSynthVisual();
    display.synchronizeRefresh();
}

void cInstrumentEditor::synthVisualMacroBipolar(bool on)
{
    auto& patch = patchRef();
    const int part = partIdx();
    if (patch.getMetadata().macros[visualMacro].bipolar == on)
        return;
    DISABLE_AUDIO_INTERRUPTS();
    patch.setMacroBipolar(visualMacro, on);
    getSynth()->initSynthPartMacroValue(part, visualMacro, mtProject.values.synthPart[part]);
    engine.refreshSynthInstrumentParams(mtProject.values.synthPart[part], part);
    ENABLE_AUDIO_INTERRUPTS();
    getSynth()->setPatchDirty(part);
    refreshSynthVisual();
    display.synchronizeRefresh();
}

// Insert: rename on the name, switch bipolar, on a target over to its list and back
void cInstrumentEditor::synthVisualMacroInsert()
{
    auto& patch = patchRef();
    const auto& meta = patch.getMetadata();
    MacroLine lines[kMacroLinesMax];
    const int n = macroLines(meta, visualMacro, lines);
    if (n == 0 || visualMacroRow >= n || visualMacro >= meta.macros.size())
        return;
    const MacroLine ml = lines[visualMacroRow];
    const auto& mc = meta.macros[visualMacro];

    if (ml.kind == kMacroName)
    {
        // the keyboard, then back here (macroNameButtons)
        keyboardManager.fillName(mc.displayName.c_str());
        keyboardManager.activateKeyboard(VisualMeta::Macro::kMaxDisplayNameLen);
        sequencer.stopManualNotes();
        if (synthVisualControl >= 0)
        {
            display.setControlHide(synthVisualControl);
            display.refreshControl(synthVisualControl);
        }
        display.setControlHide(bgLabel);
        titleBar->setTitle("Edit Macro Name");
        ip->clearButtonsRange(interfaceButton0, interfaceButton7);
        for (uint8_t i = interfaceButton0; i <= interfaceButton7; i++)
            ip->setButtonObj(i, buttonPress, macroNameButtons);
        showSaveAsKeyboard();
        return;
    }
    if (ml.kind == kMacroBipolar)
    {
        synthVisualMacroBipolar(!mc.bipolar);
        return;
    }
    if (ml.kind == kMacroTarget)
        synthVisualMacroFocus(visualMacroFocus ? -1 : 1);
}

// Delete: a line back to nothing (unassigned, no amount, the default value, bipolar off)
void cInstrumentEditor::synthVisualMacroDelete()
{
    auto& patch = patchRef();
    const auto& meta = patch.getMetadata();
    const int part = partIdx();
    MacroLine lines[kMacroLinesMax];
    const int n = macroLines(meta, visualMacro, lines);
    if (n == 0 || visualMacroRow >= n || visualMacro >= meta.macros.size())
        return;
    const MacroLine ml = lines[visualMacroRow];
    const auto& mc = meta.macros[visualMacro];
    if (ml.kind == kMacroTarget && modParam(mc, ml.mod) >= 0)
    {
        DISABLE_AUDIO_INTERRUPTS();
        patch.setMacroModifier(visualMacro, ml.mod, std::nullopt);
        ENABLE_AUDIO_INTERRUPTS();
        getSynth()->setPatchDirty(part);
    }
    else if (ml.kind == kMacroAmount && modParam(mc, ml.mod) >= 0)
    {
        DISABLE_AUDIO_INTERRUPTS();
        patch.setMacroModifierAmount(visualMacro, ml.mod, 0.0f);
        ENABLE_AUDIO_INTERRUPTS();
        getSynth()->setPatchDirty(part);
    }
    else if (ml.kind == kMacroValue && visualMacro < kSynthMacrosCount)
        setDefaultSynthMacroValue(visualMacro);
    else if (ml.kind == kMacroBipolar)
    {
        synthVisualMacroBipolar(false);
        return;
    }
    else
        return;
    refreshSynthVisual();
    display.synchronizeRefresh();
}

// back from the name keyboard
void cInstrumentEditor::synthVisualMacroNameDone(bool keep)
{
    if (keep && visualMacro < patchRef().getMetadata().macros.size())
    {
        const int part = partIdx();
        DISABLE_AUDIO_INTERRUPTS();
        patchRef().setMacroDisplayName(visualMacro, keyboardManager.getName());
        ENABLE_AUDIO_INTERRUPTS();
        getSynth()->setPatchDirty(part);
    }
    keyboardManager.deactivateKeyboard();
    showSynthVisualScreen();
    setSynthVisualScreenFunct();
}

namespace
{
void macroNameButtons(uint8_t button)
{
    if (!VE->keyboardManager.getState())
        return;
    switch (button)
    {
        case interfaceButton0: VE->keyboardManager.confirmKey(); break;
        case interfaceButton1: VE->keyboardManager.setRandomName(); break;
        case interfaceButton6: VE->synthVisualMacroNameDone(false); break;
        case interfaceButton7: VE->synthVisualMacroNameDone(true); break;
        default: break;
    }
}
} // namespace

#endif // GUI_HANDLE_SYNTH
