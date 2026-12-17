// CE-CC: renders the manual's audio examples with the Mini's own effect code (core/libs/Audio/fx),
// built for the computer by render.py. The test sounds are made here (drums, bass, chords, a
// formant "voice"), so nothing needs a licence. Each example is a short clip, the dry sound and the
// same sound through one effect, with the Mini's 128-sample blocks, sample rate and song clock.
//
//   render <out dir>     writes <name>.wav for every example, and dry_<source>.wav

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "insertChannels.h"
#include "insertFx.h"
#include "noteBus.h"
#include "punch.h"
#include "sidechain.h"
#include "songClock.h"

using namespace insertfx;

namespace
{
constexpr float kFs = 44117.647f; // the Mini's rate
constexpr int kBlock = 128;
constexpr float kBpm = 120.0f;
constexpr float kBeat = 60.0f / kBpm;
constexpr int kBars = 4;
const int kLen = static_cast<int>(kBars * 4 * kBeat * kFs);
constexpr float kTwoPi = 6.28318531f;

struct Stereo
{
    std::vector<float> l, r;
    Stereo() : l(kLen, 0.0f), r(kLen, 0.0f) {}
};

std::mt19937 rng(20261212);
float noise()
{
    return std::uniform_real_distribution<float>(-1.0f, 1.0f)(rng);
}

float noteHz(float midi)
{
    return 440.0f * std::exp2((midi - 69.0f) / 12.0f);
}

void normalise(Stereo& s, float peak)
{
    float m = 1e-9f;
    for (int i = 0; i < kLen; i++)
        m = std::max(m, std::max(std::fabs(s.l[i]), std::fabs(s.r[i])));
    for (int i = 0; i < kLen; i++)
    {
        s.l[i] *= peak / m;
        s.r[i] *= peak / m;
    }
}

int at(float beats)
{
    return static_cast<int>(beats * kBeat * kFs);
}

// Drums: a kick, a snare and hats, a plain beat with a fill in the last bar.
Stereo drums()
{
    Stereo s;
    auto kick = [&](int start, float gain) {
        float ph = 0.0f;
        for (int i = 0; i < at(1.0f) && start + i < kLen; i++)
        {
            const float t = i / kFs;
            ph += (45.0f + 110.0f * std::exp(-t * 28.0f)) / kFs;
            const float v = gain * std::sin(kTwoPi * ph) * std::exp(-t * 6.0f) +
                            gain * 0.3f * noise() * std::exp(-t * 300.0f);
            s.l[start + i] += v;
            s.r[start + i] += v;
        }
    };
    auto snare = [&](int start, float gain) {
        float lp = 0.0f, ph = 0.0f;
        for (int i = 0; i < at(0.75f) && start + i < kLen; i++)
        {
            const float t = i / kFs;
            const float n = noise();
            lp += 0.35f * (n - lp);
            ph += 185.0f / kFs;
            const float v = gain * ((n - lp) * std::exp(-t * 16.0f) + 0.6f * std::sin(kTwoPi * ph) * std::exp(-t * 30.0f));
            s.l[start + i] += v * 0.95f;
            s.r[start + i] += v;
        }
    };
    auto hat = [&](int start, float gain, float decay, float pan) {
        float prev = 0.0f;
        for (int i = 0; i < at(0.5f) && start + i < kLen; i++)
        {
            const float t = i / kFs;
            const float n = noise();
            const float v = gain * (n - prev) * std::exp(-t * decay);
            prev = n;
            s.l[start + i] += v * (1.0f - pan);
            s.r[start + i] += v * (1.0f + pan);
        }
    };
    for (int bar = 0; bar < kBars; bar++)
    {
        const float b = bar * 4.0f;
        kick(at(b), 1.0f);
        kick(at(b + 1.5f), 0.8f);
        kick(at(b + 2.0f), 1.0f);
        if (bar == kBars - 1)
        {
            kick(at(b + 2.75f), 0.7f);
            snare(at(b + 3.5f), 0.5f);
            snare(at(b + 3.75f), 0.6f);
        }
        snare(at(b + 1.0f), 0.8f);
        snare(at(b + 3.0f), 0.8f);
        for (int h = 0; h < 8; h++)
            hat(at(b + h * 0.5f), h % 2 ? 0.25f : 0.35f, h == 7 ? 12.0f : 60.0f, 0.2f);
    }
    normalise(s, 0.5f);
    return s;
}

const float kRoots[4] = { 45.0f, 41.0f, 48.0f, 43.0f }; // A1, F1, C2, G1
const float kChords[4][3] = { { 57, 60, 64 }, { 53, 57, 60 }, { 60, 64, 67 }, { 55, 59, 62 } };

// Bass: a saw through a low pass, eighth notes on the chord's root.
Stereo bass()
{
    Stereo s;
    float ph = 0.0f, lp1 = 0.0f, lp2 = 0.0f;
    for (int i = 0; i < kLen; i++)
    {
        const float beats = i / (kBeat * kFs);
        const int bar = static_cast<int>(beats / 4.0f) % 4;
        const float in8 = std::fmod(beats * 2.0f, 1.0f);
        const int step = static_cast<int>(beats * 2.0f) % 8;
        const float hz = noteHz(kRoots[bar] + (step == 3 || step == 6 ? 12.0f : 0.0f));
        ph += hz / kFs;
        ph -= std::floor(ph);
        const float saw = 2.0f * ph - 1.0f;
        const float env = std::exp(-in8 * 3.0f) * (in8 < 0.8f ? 1.0f : (1.0f - in8) * 5.0f);
        const float c = 1.0f - std::exp(-kTwoPi * (200.0f + 1600.0f * env) / kFs);
        lp1 += c * (saw - lp1);
        lp2 += c * (lp1 - lp2);
        s.l[i] = s.r[i] = lp2 * env;
    }
    normalise(s, 0.5f);
    return s;
}

// Chords: detuned saws, a chord a bar (Am, F, C, G), the two sides a little apart.
Stereo chords()
{
    Stereo s;
    float ph[3][2] = {};
    float lp[2] = {};
    for (int i = 0; i < kLen; i++)
    {
        const float beats = i / (kBeat * kFs);
        const int bar = static_cast<int>(beats / 4.0f) % 4;
        const float inBar = std::fmod(beats, 4.0f);
        const float env = std::min(1.0f, inBar * 8.0f) * (inBar > 3.85f ? (4.0f - inBar) / 0.15f : 1.0f);
        float out[2] = {};
        for (int v = 0; v < 3; v++)
        {
            for (int side = 0; side < 2; side++)
            {
                ph[v][side] += noteHz(kChords[bar][v] + (side ? 0.07f : -0.07f)) / kFs;
                ph[v][side] -= std::floor(ph[v][side]);
                out[side] += 2.0f * ph[v][side] - 1.0f;
            }
        }
        const float c = 1.0f - std::exp(-kTwoPi * 2500.0f / kFs);
        lp[0] += c * (out[0] - lp[0]);
        lp[1] += c * (out[1] - lp[1]);
        s.l[i] = lp[0] * env;
        s.r[i] = lp[1] * env;
    }
    normalise(s, 0.5f);
    return s;
}

// A formant "voice": a pulse at a sung pitch through three vowel resonances, a syllable a beat.
Stereo voice()
{
    Stereo s;
    struct Vowel { float f[3], g[3]; };
    const Vowel vowels[5] = { { { 730, 1090, 2440 }, { 1.0f, 0.5f, 0.25f } },  // a
                              { { 530, 1840, 2480 }, { 1.0f, 0.45f, 0.3f } },  // e
                              { { 270, 2290, 3010 }, { 1.0f, 0.25f, 0.2f } },  // i
                              { { 570, 840, 2410 }, { 1.0f, 0.6f, 0.2f } },    // o
                              { { 300, 870, 2240 }, { 1.0f, 0.4f, 0.15f } } }; // u
    const float melody[16] = { 57, 57, 60, 59, 57, 55, 57, 0, 60, 62, 64, 62, 60, 59, 57, 0 };
    float ph = 0.0f, z[3][2] = {};
    for (int i = 0; i < kLen; i++)
    {
        const float beats = i / (kBeat * kFs);
        const int syl = static_cast<int>(beats) % 16;
        const float in = beats - std::floor(beats);
        if (melody[syl] == 0.0f)
            continue;
        const float vib = 1.0f + 0.006f * std::sin(kTwoPi * 5.5f * i / kFs) * std::min(1.0f, in * 3.0f);
        ph += noteHz(melody[syl] - 12.0f) * vib / kFs;
        ph -= std::floor(ph);
        const float src = std::exp(-ph * 9.0f) - 0.12f + 0.02f * noise(); // a glottal pulse
        const Vowel& a = vowels[syl % 5];
        const Vowel& b = vowels[(syl + 1) % 5];
        const float m = std::max(0.0f, (in - 0.6f) / 0.4f) * 0.5f; // glide toward the next vowel
        float out = 0.0f;
        for (int k = 0; k < 3; k++)
        {
            const float f = a.f[k] + (b.f[k] - a.f[k]) * m, g = a.g[k] + (b.g[k] - a.g[k]) * m;
            const float rr = std::exp(-3.14159f * (60.0f + 30.0f * k) / kFs);
            const float c = 2.0f * rr * std::cos(kTwoPi * f / kFs);
            const float y = (1.0f - rr) * src + c * z[k][0] - rr * rr * z[k][1];
            z[k][1] = z[k][0];
            z[k][0] = y;
            out += g * y;
        }
        const float env = std::min(1.0f, in * 20.0f) * (in > 0.85f ? (1.0f - in) / 0.15f : 1.0f);
        const float sib = (syl % 4 == 2 && in < 0.12f) ? noise() * 0.3f * (1.0f - in / 0.12f) : 0.0f; // an "s"
        s.l[i] = s.r[i] = out * env + sib;
    }
    normalise(s, 0.5f);
    return s;
}

Stereo mixOf(const Stereo& d, const Stereo& b, const Stereo& c)
{
    Stereo s;
    for (int i = 0; i < kLen; i++)
    {
        s.l[i] = 0.8f * d.l[i] + 0.55f * b.l[i] + 0.35f * c.l[i];
        s.r[i] = 0.8f * d.r[i] + 0.55f * b.r[i] + 0.35f * c.r[i];
    }
    normalise(s, 0.5f);
    return s;
}

void writeWav(const std::string& path, const Stereo& s)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f)
    {
        std::perror(path.c_str());
        return;
    }
    const uint32_t rate = 44100, bytes = kLen * 4;
    auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
    std::fwrite("RIFF", 1, 4, f);
    u32(36 + bytes);
    std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16);
    u16(1);
    u16(2);
    u32(rate);
    u32(rate * 4);
    u16(4);
    u16(16);
    std::fwrite("data", 1, 4, f);
    u32(bytes);
    for (int i = 0; i < kLen; i++)
    {
        for (float v : { s.l[i], s.r[i] })
        {
            v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;
            u16(static_cast<uint16_t>(static_cast<int16_t>(std::lround(v * 32767.0f))));
        }
    }
    std::fclose(f);
}

int paramIndex(Type type, const char* label)
{
    const Desc& d = describe(type);
    for (int i = 0; i < d.count; i++)
    {
        if (std::strcmp(d.p[i].label, label) == 0)
            return i;
    }
    std::fprintf(stderr, "%s has no %s\n", d.name, label);
    std::exit(1);
}

struct Set
{
    const char* label;
    int value;
};

struct Example
{
    const char* file;
    Type type;
    const char* source;
    std::vector<Set> set;
    const char* sweep = nullptr; // a parameter moved from..to over the clip
    int from = 0, to = 0;
    float pressFrom = -1.0f, pressTo = -1.0f; // beats: the punch-in held (or an insert's macro A up)
    punch::Settings* settings = nullptr;      // run as a punch-in, with these settings
};

void setSlot(ChannelId id, int idx, Type type, const std::vector<Set>& set)
{
    Slot slot;
    setDefaults(slot, type);
    for (const Set& s : set)
        slot.params[paramIndex(type, s.label)] = static_cast<int16_t>(s.value);
    if (!insertfx::setSlot(id, idx, slot))
    {
        std::fprintf(stderr, "setSlot refused %s\n", describe(type).name);
        std::exit(1);
    }
}

void clearAll()
{
    initChannels();
    punch::init();
    punch::setTempo(kBpm);
}

void advanceClock(int block)
{
    const float rowsPerSample = 4.0f / (kBeat * kFs); // a row is a 16th
    songclock::update(block * kBlock * rowsPerSample, rowsPerSample, true);
}

Stereo render(const Example& ex, const Stereo& in)
{
    clearAll();
    const bool isPunch = ex.settings != nullptr;
    const ChannelId id = isPunch ? kPunch : kTrack0;
    setSlot(id, 0, ex.type, ex.set);
    if (isPunch)
        punch::setSettings(0, *ex.settings);
    Stereo out = in;
    const int sweepIdx = ex.sweep ? paramIndex(ex.type, ex.sweep) : -1;
    for (int b = 0; b * kBlock < kLen; b++)
    {
        const int start = b * kBlock, n = std::min(kBlock, kLen - start);
        sidechain::nextBlock();
        advanceClock(b);
        const float beats = start / (kBeat * kFs);
        const bool pressed = ex.pressFrom >= 0.0f && beats >= ex.pressFrom && beats < ex.pressTo;
        if (sweepIdx >= 0)
        {
            Slot slot = getSlot(id, 0);
            const float t = static_cast<float>(start) / kLen;
            slot.params[sweepIdx] = static_cast<int16_t>(std::lround(ex.from + (ex.to - ex.from) * t));
            channel(id).slot[0] = slot;
        }
        if (isPunch)
        {
            punch::setGate(0, pressed, -1);
            punch::process(&out.l[start], &out.r[start], n);
        }
        else
        {
            if (ex.pressFrom >= 0.0f)
                setMacro(id, 0, 0, pressed ? 100 : -1);
            processChannel(channel(id), &out.l[start], &out.r[start], n);
        }
    }
    // The drive effects divide by their gain, so on a loud sound more DRIVE is quieter (up to about
    // 30 dB). Their sweeps are brought back to the dry sound's level, to hear the sound, not the drop.
    if (describe(ex.type).family == kFamilyDrive && ex.sweep)
    {
        const float k = 1.0f - std::exp(-static_cast<float>(kBlock) / (0.3f * kFs));
        float ed = 1e-6f, ew = 1e-6f;
        for (int start = 0; start < kLen; start += kBlock)
        {
            float sd = 0.0f, sw = 0.0f;
            const int n = std::min(kBlock, kLen - start);
            for (int i = start; i < start + n; i++)
            {
                sd += in.l[i] * in.l[i] + in.r[i] * in.r[i];
                sw += out.l[i] * out.l[i] + out.r[i] * out.r[i];
            }
            ed += k * (sd / n - ed);
            ew += k * (sw / n - ew);
            float g = std::sqrt(ed / ew);
            g = g < 0.1f ? 0.1f : g > 40.0f ? 40.0f : g;
            for (int i = start; i < start + n; i++)
            {
                out.l[i] *= g;
                out.r[i] *= g;
            }
        }
    }
    float m = 0.0f;
    for (int i = 0; i < kLen; i++)
        m = std::max(m, std::max(std::fabs(out.l[i]), std::fabs(out.r[i])));
    if (m > 0.95f) // keep it from clipping (the drive effects at full tilt)
    {
        for (int i = 0; i < kLen; i++)
        {
            out.l[i] *= 0.95f / m;
            out.r[i] *= 0.95f / m;
        }
    }
    return out;
}

// SC Send: the drums feed SC1 from track 1, the chords on track 2 duck under them with a Comp
// listening to SC1. Out: both channels summed.
Stereo renderSidechain(const Stereo& dr, const Stereo& ch)
{
    clearAll();
    setSlot(kTrack0, 0, kScSend, { { "BUS", 0 } });
    setSlot(static_cast<ChannelId>(kTrack0 + 1), 0, kComp,
            { { "THRESH", -30 }, { "RATIO", 110 }, { "ATTACK", 10 }, { "RELEASE", 55 }, { "SIDECHN", 1 } });
    Stereo d = dr, c = ch, out;
    for (int b = 0; b * kBlock < kLen; b++)
    {
        const int start = b * kBlock, n = std::min(kBlock, kLen - start);
        sidechain::nextBlock();
        advanceClock(b);
        processChannel(channel(kTrack0), &d.l[start], &d.r[start], n);
        processChannel(channel(static_cast<ChannelId>(kTrack0 + 1)), &c.l[start], &c.r[start], n);
    }
    for (int i = 0; i < kLen; i++)
    {
        out.l[i] = 0.6f * d.l[i] + 0.9f * c.l[i];
        out.r[i] = 0.6f * d.r[i] + 0.9f * c.r[i];
    }
    return out;
}

// An effect following MIDI channel 1 with POLY: the chords (Am, F, C, G, a fourth note on top) held a
// bar each. Speek: the voice sings the chords; Comb: the drums ring at them.
Stereo renderChords(const Stereo& in, Type type, const std::vector<Set>& set)
{
    clearAll();
    setSlot(kTrack0, 0, type, set);
    Stereo out = in;
    int held[4] = { -1, -1, -1, -1 };
    for (int b = 0; b * kBlock < kLen; b++)
    {
        const int start = b * kBlock, n = std::min(kBlock, kLen - start);
        const int bar = static_cast<int>(start / (4.0f * kBeat * kFs)) % 4;
        const int notes[4] = { static_cast<int>(kChords[bar][0]), static_cast<int>(kChords[bar][1]),
                               static_cast<int>(kChords[bar][2]), static_cast<int>(kChords[bar][0]) + 12 };
        if (notes[0] != held[0])
        {
            for (int k = 0; k < 4; k++)
                if (held[k] >= 0)
                    notebus::noteOff(1, static_cast<uint8_t>(held[k]));
            for (int k = 0; k < 4; k++)
            {
                held[k] = notes[k];
                notebus::noteOn(1, static_cast<uint8_t>(notes[k]));
            }
        }
        sidechain::nextBlock();
        advanceClock(b);
        processChannel(channel(kTrack0), &out.l[start], &out.r[start], n);
    }
    notebus::releaseAll();
    float m = 0.0f;
    for (int i = 0; i < kLen; i++)
        m = std::max(m, std::max(std::fabs(out.l[i]), std::fabs(out.r[i])));
    for (int i = 0; i < kLen && m > 0.0f; i++)
    {
        out.l[i] *= 0.5f / m;
        out.r[i] *= 0.5f / m;
    }
    return out;
}

// An effect following single notes on MIDI channel 1: notes[k] held from beat k * beatsPerNote (0: none).
// play: a parameter set to 1 from beat playFrom (Loopr's PLAY), or nullptr.
Stereo renderMelody(const Stereo& in, Type type, const std::vector<Set>& set, const std::vector<int>& notes,
                    float beatsPerNote, const char* play = nullptr, float playFrom = 0.0f)
{
    clearAll();
    setSlot(kTrack0, 0, type, set);
    Stereo out = in;
    int held = -1;
    bool playing = false;
    for (int b = 0; b * kBlock < kLen; b++)
    {
        const int start = b * kBlock, n = std::min(kBlock, kLen - start);
        const float beats = start / (kBeat * kFs);
        const int k = static_cast<int>(beats / beatsPerNote);
        const int note = k < static_cast<int>(notes.size()) ? notes[k] : 0;
        if (note != held)
        {
            if (held > 0)
                notebus::noteOff(1, static_cast<uint8_t>(held));
            if (note > 0)
                notebus::noteOn(1, static_cast<uint8_t>(note));
            held = note;
        }
        if (play && !playing && beats >= playFrom)
        {
            Slot slot = getSlot(kTrack0, 0);
            slot.params[paramIndex(type, play)] = 1;
            insertfx::setSlot(kTrack0, 0, slot);
            playing = true;
        }
        sidechain::nextBlock();
        advanceClock(b);
        processChannel(channel(kTrack0), &out.l[start], &out.r[start], n);
    }
    notebus::releaseAll();
    return out;
}

punch::Settings punchSettings(Type type)
{
    return punch::defaultSettings(type);
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::fprintf(stderr, "usage: render <out dir>\n");
        return 1;
    }
    const std::string dir = argv[1];
    std::map<std::string, Stereo> src;
    src["drums"] = drums();
    src["bass"] = bass();
    src["chords"] = chords();
    src["voice"] = voice();
    src["mix"] = mixOf(src["drums"], src["bass"], src["chords"]);
    {
        Stereo h = src["voice"]; // the voice with a hiss under it, for the Noise Gate
        for (int i = 0; i < kLen; i++)
        {
            const float n = noise() * 0.01f;
            h.l[i] += n;
            h.r[i] += n;
        }
        src["hiss"] = h;
    }
    for (auto& [name, s] : src)
        writeWav(dir + "/dry_" + name + ".wav", s);

    // Grey as a punch-in, AMOUNT brought in over two seconds by the envelope (its slow build).
    punch::Settings grey = punchSettings(kFadeToGrey);
    grey.envTarget = kFadeToGreyAmount;
    grey.envAmount = 100;
    grey.envAttack = 105; // about 2 s
    grey.envSustain = 100;
    grey.release = 70;
    punch::Settings stop = punchSettings(kTapeStop);
    punch::Settings asp = punchSettings(kAsplode);
    punch::Settings asp2 = punchSettings(kAsplode2);

    const std::vector<Example> examples = {
        { "eq3", kEq3, "mix", { { "MF GAIN", 12 }, { "MF Q", 90 } }, "MF FRQ", 0, 127 },
        { "peq4", kPq, "mix", { { "HIGH CUT", 127 } }, "LOW CUT", 0, 127 },
        { "comp", kComp, "drums", { { "THRESH", -32 }, { "RATIO", 100 }, { "ATTACK", 30 }, { "MAKEUP", 12 } } },
        { "limiter", kLimit, "mix", {}, "GAIN", 0, 24 },
        { "gluecomp", kGlue, "mix", { { "THRESH", -24 }, { "RATIO", 1 }, { "MAKEUP", 8 } } },
        { "fetcomp", kFet, "drums", { { "INPUT", 110 }, { "RATIO", 4 }, { "OUTPUT", -6 } } },
        { "noisegate", kNoiseGate, "hiss", { { "THRESH", -30 }, { "RELEASE", 35 } } },
        { "overdrive", kOverdrive, "bass", {}, "DRIVE", 0, 127 },
        { "digiclip", kDigital, "bass", { { "DRIVE", 90 } }, "FOLD", 0, 127 },
        { "bitcrush", kCrush, "mix", { { "BITS", 6 } }, "RATE", 1, 32 },
        { "softclip", kSoftClip, "mix", {}, "DRIVE", 0, 127 },
        { "diode", kDiode, "bass", {}, "DRIVE", 0, 127 },
        { "tape", kTape, "mix", {}, "AMOUNT", 0, 127 },
        { "tube", kTube, "chords", { { "BIAS", 90 } }, "AMOUNT", 0, 127 },
        { "brick", kTransformer, "bass", {}, "AMOUNT", 0, 127 },
        { "console", kConsole, "mix", { { "AIR", 100 } }, "AMOUNT", 0, 127 },
        { "saturator", kSaturate, "mix", {}, "DRIVE", 0, 127 },
        { "exciter", kExciter, "drums", { { "MIX", 127 }, { "FREQ", 0 } }, "AMOUNT", 0, 127 },
        { "cassette", kCassette, "mix", { { "WOW", 70 }, { "FLUTTER", 60 }, { "HISS", 40 } } },
        { "flanger", kFlanger, "mix", { { "FEEDBK", 70 } } },
        { "phaser", kPhaser, "chords", { { "FEEDBK", 60 }, { "STAGES", 2 } } },
        { "chorus", kChorus, "chords", {} },
        { "reverb", kReverb, "drums", { { "MIX", 55 } } },
        { "filter", kFilter, "mix", { { "FLAVOUR", 1 }, { "SLOPE", 2 }, { "RESO", 90 } }, "CUTOFF", 30, 127 },
        { "twinband", kTwinBand, "chords", {} },
        { "noiserect", kNoiseRect, "drums", {}, "THRESH", 0, 127 },
        { "disperser", kDisperser, "drums", { { "PINCH", 90 } }, "STAGES", 1, 96 },
        { "gater", kGate, "chords", { { "PATTERN", 3 } } },
        { "smear", kSmear, "chords", { { "DIFFUSE", 60 } }, "SMEAR", 0, 127 },
        { "ringmod", kRingMod, "voice", {}, "FREQ", 30, 90 },
        { "asplode", kAsplode, "drums", {}, nullptr, 0, 0, 6.0f, 10.0f, &asp },
        { "asplode2", kAsplode2, "drums", {}, nullptr, 0, 0, 6.0f, 10.0f, &asp2 },
        { "tapestop", kTapeStop, "mix", { { "SPIN-UP", 60 } }, nullptr, 0, 0, 6.0f, 10.0f, &stop },
        { "grey", kFadeToGrey, "mix", { { "AMOUNT", 0 } }, nullptr, 0, 0, 4.0f, 12.0f, &grey },
    };
    for (const Example& ex : examples)
    {
        writeWav(dir + "/" + ex.file + ".wav", render(ex, src[ex.source]));
        std::printf("%s %s\n", ex.file, ex.source);
    }
    writeWav(dir + "/speekpoly.wav",
             renderChords(src["voice"], kSpeechChip,
                          { { "EXCITE", 3 }, { "CH", 1 }, { "POLY", 4 }, { "GLIDE", 40 }, { "RATE", 90 }, { "ORDER", 14 }, { "SR", 2 } }));
    writeWav(dir + "/combpoly.wav",
             renderChords(src["drums"], kComb, { { "CH", 1 }, { "POLY", 4 }, { "FEEDBK", 118 }, { "DAMP", 50 }, { "MIX", 110 } }));
    std::printf("combpoly drums\n");
    writeWav(dir + "/wilterpoly.wav",
             renderChords(src["drums"], kWaveFilter, { { "CH", 1 }, { "POLY", 4 }, { "RESO", 110 }, { "HARMS", 32 } }));
    std::printf("speekpoly voice\n");
    // CE-CC 1.1.79: the Shifter hard-tuned to a melody (a note each half bar); Loopr looping a beat of
    // the drums from bar 2, beat 3, played by notes from bar 3 (60: as recorded)
    writeWav(dir + "/shiftertune.wav",
             renderMelody(src["voice"], kShifter, { { "CH", 1 }, { "TRACK", 1 }, { "PITCH", 0 } },
                          { 57, 60, 64, 67, 62, 65, 69, 64 }, 2.0f));
    std::printf("shiftertune voice\n");
    writeWav(dir + "/loopr.wav",
             renderMelody(src["drums"], kLoopr, { { "LENGTH", 9 }, { "CH", 1 }, { "RETRIG", 1 } },
                          { 0, 0, 0, 0, 0, 0, 0, 0, 60, 60, 67, 72, 63, 63, 55, 48 }, 1.0f, "PLAY", 6.0f));
    std::printf("loopr drums\n");
    writeWav(dir + "/scsend.wav", renderSidechain(src["drums"], src["chords"]));
    std::printf("scsend drums+chords\n");
    {
        Stereo both; // the sidechain example's dry: the same two, no ducking
        for (int i = 0; i < kLen; i++)
        {
            both.l[i] = 0.6f * src["drums"].l[i] + 0.9f * src["chords"].l[i];
            both.r[i] = 0.6f * src["drums"].r[i] + 0.9f * src["chords"].r[i];
        }
        writeWav(dir + "/dry_drumschords.wav", both);
    }
    return 0;
}
