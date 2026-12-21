// CE-CC: PLUCK, a plucked string synth (Karplus-Strong), after the idea of the OP-1's string engine.
//
// Each voice is a string: a delay line one period long whose output is fed back through a damping
// low pass, an optional pair of all-passes (Stretch: the overtones go sharp, like a stiff string) and
// a loss that sets how long it rings. The loop is tuned exactly: the filters' delay at the note's
// frequency is taken off the delay line's length, so every note stays in tune at any setting.
//
// A note fills the string's last period with an excitation (added to what is already ringing, so a
// re-pluck sounds like one): Pick (bright noise), Soft (darker, rounded noise), Mallet (one smooth
// pulse) or Bow (noise fed in for as long as the note is held). Position takes out the overtones
// that a pick at that point along the string cannot make. A second string (Double), detuned and
// panned the other way, makes it stereo. Body adds three resonances of a wooden box.

#include "psyn/psyn_cpp_bridge.h"
#include "PolySynth/sdk/SynthVoiceSDK.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace polysynth
{

namespace
{

enum class PluckParamId : int
{
    kExciter = 0,
    kBright,
    kPosition,
    kDecay,
    kDamping,
    kStretch,
    kDouble,
    kDetune,
    kBody,
    kBodySize,
    kVelBright,
    kRelease,
    kTune,
    kFine,
    kVibRate,
    kVibDepth,
    kPlayMode,
    kGlideTime,
    kVolume,
};

enum class Exciter : int
{
    kPick = 0,
    kSoft,
    kMallet,
    kBow,
};

static constexpr std::array<const char*, 4> kExciterNames = { "Pick", "Soft", "Mallet", "Bow" };

// The string's delay line: 2048 samples is a period down to 21.5 Hz (below the lowest note's
// 27.5 Hz at A0 even with the filters' delay taken off).
static constexpr int kLineSize = 2048;
static constexpr int kLineMask = kLineSize - 1;
static constexpr float kMaxPeriod = static_cast<float>(kLineSize - 8);

struct Complex
{
    float re;
    float im;
};

inline Complex div(Complex a, Complex b)
{
    const float d = b.re * b.re + b.im * b.im;
    return { (a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d };
}

// One string: the delay line and the loop's filters.
struct String
{
    std::array<float, kLineSize> line{};
    int write = 0;
    float lp = 0.0f;              // damping low pass state
    std::array<float, 2> apX{};   // all-pass states (stretch)
    std::array<float, 2> apY{};
    float delay = 100.0f;         // read distance in samples (fractional)
    float gain = 0.99f;           // loss per trip round the loop
    float lpCoef = 1.0f;          // a in y += a (x - y)
    float apCoef = 0.0f;          // c in (c + z^-1) / (1 + c z^-1)

    void clear()
    {
        line.fill(0.0f);
        lp = 0.0f;
        apX.fill(0.0f);
        apY.fill(0.0f);
    }

    // 4-point Hermite read, distance d behind the write position.
    float read(float d) const
    {
        const float pos = static_cast<float>(write) - d;
        const float fl = std::floor(pos);
        const float t = pos - fl;
        const int i = static_cast<int>(fl);
        const float xm1 = line[(i - 1) & kLineMask];
        const float x0 = line[i & kLineMask];
        const float x1 = line[(i + 1) & kLineMask];
        const float x2 = line[(i + 2) & kLineMask];
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * t + c2) * t + c1) * t + x0;
    }

    // One sample round the loop, with excite added at the input; returns the string's output.
    float tick(float excite)
    {
        const float y = read(delay);
        lp += lpCoef * (y - lp);
        float s = lp;
        if (apCoef != 0.0f)
        {
            for (int k = 0; k < 2; ++k)
            {
                const float o = apCoef * s + apX[k] - apCoef * apY[k];
                apX[k] = s;
                apY[k] = o;
                s = o;
            }
        }
        line[write] = s * gain + excite;
        write = (write + 1) & kLineMask;
        return y;
    }

    // Sets the loop for a frequency: the delay line's length less the filters' delay there, and
    // the loss that makes the fundamental fall 60 dB in t60 seconds.
    void tune(float freq, float t60)
    {
        const float period = std::clamp(sdk::kSampleRate / freq, 4.0f, kMaxPeriod);
        const float w = 6.2831853f / period;
        const Complex z1 = { std::cos(w), -std::sin(w) }; // e^-jw
        // low pass a / (1 - (1 - a) z^-1): its lag at w (0..pi/2) and its gain there
        const Complex lp = div({ lpCoef, 0.0f }, { 1.0f - (1.0f - lpCoef) * z1.re, -(1.0f - lpCoef) * z1.im });
        float lag = -std::atan2(lp.im, lp.re);
        if (apCoef != 0.0f)
        {
            // each all-pass lags 0..pi; summed one by one so nothing wraps
            const Complex ap = div({ apCoef + z1.re, z1.im }, { 1.0f + apCoef * z1.re, apCoef * z1.im });
            float apLag = -std::atan2(ap.im, ap.re);
            if (apLag < 0.0f)
            {
                apLag += 6.2831853f;
            }
            lag += 2.0f * apLag;
        }
        delay = std::clamp(period - lag / w, 3.0f, kMaxPeriod);
        const float mag = std::sqrt(lp.re * lp.re + lp.im * lp.im);
        const float target = std::pow(0.001f, 1.0f / (std::max(0.01f, t60) * freq));
        gain = std::min(0.99995f, target / std::max(0.05f, mag));
    }
};

// Two-pole band pass (TPT state variable), for the body.
struct BandPass
{
    float g = 0.0f;
    float k = 0.5f;
    float s1 = 0.0f;
    float s2 = 0.0f;

    void set(float freq, float q)
    {
        g = std::tan(3.1415927f * std::min(freq, 18000.0f) / sdk::kSampleRate);
        k = 1.0f / q;
    }

    float tick(float x)
    {
        const float hp = (x - (g + k) * s1 - s2) / (1.0f + g * (g + k));
        const float bp = g * hp + s1;
        s1 = g * hp + bp;
        const float lpo = g * bp + s2;
        s2 = g * bp + lpo;
        return bp * k;
    }
};

class PluckVoice : public sdk::CustomSynthVoice<PluckVoice, PluckParamId>
{
  public:
    PluckVoice() { setBody(); }

    bool isActive() final { return active; }

    void tickIdle(const InstrumentVoiceContext& /*ctx*/) final {}

    void onNoteOn(const InstrumentVoiceContext& /*ctx*/,
                  note_t note,
                  float velocity,
                  bool isLegatoStep) final
    {
        const float target = static_cast<float>(note);
        if (!hasPlayedAnyNote || glideTimeSec <= 0.001f ||
            (playMode == PlayMode::kLegato && !isLegatoStep))
        {
            currentNote = target;
        }
        targetNote = target;
        hasPlayedAnyNote = true;
        held = true;
        velocity_ = velocity;

        if (!active)
        {
            strings[0].clear();
            strings[1].clear();
            for (auto& b : body)
            {
                b.s1 = b.s2 = 0.0f;
            }
            dcIn[0] = dcIn[1] = dcOut[0] = dcOut[1] = 0.0f;
        }
        active = true;
        quietBlocks = 0;
        if (isLegatoStep)
        {
            return; // a legato step glides the string that is ringing
        }
        updateLoops();
        excite(0, 0x1234567u + note * 977u);
        if (doubleAmt > 0.0f)
        {
            excite(1, 0x89abcdeu + note * 131u);
        }
    }

    void onNoteOff(const InstrumentVoiceContext& /*ctx*/, note_t /*note*/) final { held = false; }

    void renderVoiceAudio(const InstrumentVoiceContext& /*ctx*/, AudioBufferStereoRef outputBuffer)
    {
        auto outL = outputBuffer[0];
        auto outR = outputBuffer[1];
        if (!active)
        {
            std::fill(outL.begin(), outL.end(), 0.0f);
            std::fill(outR.begin(), outR.end(), 0.0f);
            return;
        }

        // Pitch moves (glide, vibrato, bend) and the release retune the loops once a block.
        const float n = static_cast<float>(outL.size());
        if (std::abs(currentNote - targetNote) > 0.001f)
        {
            const float step = (glideTimeSec > 0.001f) ? 24.0f * n / (glideTimeSec * sdk::kSampleRate) : 1000.0f;
            const float diff = targetNote - currentNote;
            currentNote += std::clamp(diff, -step, step);
        }
        vibPhase += vibRateHz * n / sdk::kSampleRate;
        vibPhase -= std::floor(vibPhase);
        updateLoops();

        const bool bowing = held && exciter == Exciter::kBow;
        // fed in at the rate the loop loses it, so a held bow settles at a steady level
        const float bowGain = bowing ? 6.0f * (1.0f - strings[0].gain + 1e-4f) : 0.0f;
        const float bowLp = 0.05f + 0.6f * brightEff * brightEff;
        const float d2 = doubleAmt;
        const float w = 0.3f * d2;              // the two strings pull apart as Double rises
        const float norm = 1.0f / (1.0f + 0.5f * d2);
        float peak = 0.0f;

        for (size_t i = 0; i < outL.size(); ++i)
        {
            float e0 = 0.0f;
            float e1 = 0.0f;
            if (bowing)
            {
                bowState[0] += bowLp * (noise() - bowState[0]);
                e0 = bowState[0] * bowGain;
                if (d2 > 0.0f)
                {
                    bowState[1] += bowLp * (noise() - bowState[1]);
                    e1 = bowState[1] * bowGain;
                }
            }
            const float s1 = strings[0].tick(e0);
            const float s2 = d2 > 0.0f ? strings[1].tick(e1) * d2 : 0.0f;

            float b = 0.0f;
            if (bodyAmt > 0.0f)
            {
                const float m = s1 + s2;
                b = (body[0].tick(m) + 0.7f * body[1].tick(m) + 0.45f * body[2].tick(m)) * bodyAmt * 1.6f;
            }
            const float l = (s1 * (1.0f + w) + s2 * (1.0f - w)) * norm + b;
            const float r = (s1 * (1.0f - w) + s2 * (1.0f + w)) * norm + b;
            // DC blockers (the loop passes DC)
            const float hl = l - dcIn[0] + 0.9985f * dcOut[0];
            dcIn[0] = l;
            dcOut[0] = hl;
            const float hr = r - dcIn[1] + 0.9985f * dcOut[1];
            dcIn[1] = r;
            dcOut[1] = hr;
            outL[i] = hl * volume;
            outR[i] = hr * volume;
            peak = std::max(peak, std::abs(hl) + std::abs(hr));
        }

        // Asleep once the strings have died away (and no bow is feeding them).
        if (!bowing && peak < 2e-4f)
        {
            if (++quietBlocks > 8)
            {
                active = false;
                strings[0].clear();
                strings[1].clear();
            }
        }
        else
        {
            quietBlocks = 0;
        }
    }

    void renderVoiceAudio(const InstrumentVoiceContext& ctx,
                          [[maybe_unused]] std::optional<AudioBufferStereoRef> inputBuffer,
                          AudioBufferStereoRef outputBuffer,
                          std::span<AudioBufferRef> /*auxOutBuffer*/)
    {
        renderVoiceAudio(ctx, outputBuffer);
    }

    // The string's shape: one period of the first string as it rings.
    void renderGraph(std::span<float> points) override
    {
        const String& s = strings[0];
        const float period = std::max(4.0f, s.delay);
        float peak = 1e-6f;
        for (size_t i = 0; i < points.size(); ++i)
        {
            const float d = period - period * static_cast<float>(i) / static_cast<float>(points.size());
            points[i] = s.read(std::max(3.0f, d));
            peak = std::max(peak, std::abs(points[i]));
        }
        const float norm = peak > 0.05f ? 0.95f / peak : 1.0f;
        for (auto& p : points)
        {
            p = std::clamp(p * norm, -1.0f, 1.0f);
        }
    }

    // CE-CC: what the voice does now, for the editor (PSYN_FLAG_HAS_LIVE_STATE): Bright after
    // velocity, the pitch as it glides and wobbles, and the vibrato.
    int getLiveValues(std::span<LiveValue> out) override
    {
        int n = 0;
        auto put = [&](PluckParamId id, uint8_t kind, float value, float phase)
        {
            if (n < static_cast<int>(out.size()))
            {
                out[n++] = LiveValue{ .paramId = static_cast<int16_t>(*id), .kind = kind, .stage = 0, .value = value,
                                      .phase = phase };
            }
        };
        const float vib = vibDepth > 0.0f ? sdk::fastSine(vibPhase) * vibDepth : 0.0f;
        put(PluckParamId::kBright, 0, active ? brightEff : bright, 0.0f);
        put(PluckParamId::kTune, 0, tuneSemi + (active ? currentNote - targetNote : 0.0f), 0.0f);
        put(PluckParamId::kFine, 0, fineCents + 100.0f * (vib + pitchBendSemitones), 0.0f);
        put(PluckParamId::kVibRate, 2, sdk::fastSine(vibPhase), vibPhase);
        return n;
    }

    // CE-CC: the editor's pages (PSYN_FLAG_HAS_EDITOR_PAGES): flat sections String, Tone, Amp, Pitch
    static bool editorPage(int section, EditorPage& page)
    {
        auto title = [&](const char* t) { std::strncpy(page.title, t, sizeof(page.title) - 1); };
        switch (section)
        {
            case 0: page.widget = 5; title("String"); return true;
            case 1: page.widget = 5; title("Body"); return true;
            case 3:
                page.widget = 3; // LFO
                page.bind[0] = *PluckParamId::kVibRate;
                page.bind[1] = *PluckParamId::kVibDepth;
                page.option = 0; // sine
                title("Vibrato");
                return true;
            default: return false;
        }
    }

    // CE-CC: the custom pages. String: the string between its bridges as it rings now, and where
    // it is plucked. Body: the body's resonances over frequency, and the note against them.
    int drawEditor(int section, int selectedParam, int w, int h, std::span<DrawCmd> out) override
    {
        int n = 0;
        auto put = [&](uint8_t op, uint8_t color, uint8_t width, int x0, int y0, int x1 = 0, int y1 = 0)
        {
            if (n < static_cast<int>(out.size()))
            {
                out[n++] = DrawCmd{ .op = op, .color = color, .width = width, .reserved = 0,
                                    .x0 = static_cast<int16_t>(x0), .y0 = static_cast<int16_t>(y0),
                                    .x1 = static_cast<int16_t>(x1), .y1 = static_cast<int16_t>(y1) };
            }
        };
        constexpr uint8_t kLine = 1, kRect = 2, kPoint = 4, kStrip = 5, kTo = 6;
        constexpr uint8_t kDrawing = 0, kGrid = 1, kSelected = 2, kMod = 3, kDim = 4;
        const auto sel = [&](PluckParamId id, uint8_t otherwise) { return selectedParam == *id ? kSelected : otherwise; };

        if (section == 0)
        {
            const int left = 16, right = w - 16, mid = h / 2;
            put(kLine, kGrid, 16, left, mid, right, mid);
            put(kLine, kGrid, 48, left, mid - 40, left, mid + 40);
            put(kLine, kGrid, 48, right, mid - 40, right, mid + 40);
            // the string's shape: one trip round the loop, laid along the string, held at the ends
            const String& s = strings[0];
            const float period = std::max(4.0f, s.delay);
            constexpr int kPoints = 56;
            for (int i = 0; i < kPoints; ++i)
            {
                const float u = static_cast<float>(i) / (kPoints - 1);
                const float v = s.read(std::max(3.0f, period * (1.0f - u))) * std::sin(3.1415927f * u);
                const int y = mid - static_cast<int>(std::clamp(v, -1.0f, 1.0f) * (h * 0.42f));
                put(i == 0 ? kStrip : kTo, sel(PluckParamId::kDecay, kDrawing), 32, left + static_cast<int>(u * (right - left)), y);
            }
            // where it is plucked, drawn as what plucks it
            const int px = left + static_cast<int>(std::clamp(position, 0.0f, 1.0f) * (right - left));
            const uint8_t c = selectedParam == *PluckParamId::kPosition || selectedParam == *PluckParamId::kExciter
                                ? kSelected
                                : (active ? kMod : kDim);
            put(kLine, kDim, 16, px, 24, px, h - 24);
            switch (exciter)
            {
                case Exciter::kSoft: put(kPoint, c, 0, px, mid - 22, 10); break;
                case Exciter::kMallet: put(kRect, c, 0, px - 9, mid - 34, px + 9, mid - 16); break;
                case Exciter::kBow: put(kLine, c, 64, px - 40, mid - 20, px + 40, mid - 20); break;
                default: put(kPoint, c, 0, px, mid - 20, 6); break;
            }
            return n;
        }
        if (section == 1)
        {
            // frequency, 40 Hz to 2.5 kHz on a log scale
            const int left = 8, right = w - 8, top = 24, bottom = h - 24;
            const float lo = std::log2(40.0f), hi = std::log2(2500.0f);
            const auto xOf = [&](float f)
            { return left + static_cast<int>((std::log2(std::max(f, 1.0f)) - lo) / (hi - lo) * (right - left)); };
            for (float f : { 100.0f, 1000.0f })
            {
                put(kLine, kGrid, 16, xOf(f), top, xOf(f), bottom);
            }
            put(kLine, kGrid, 16, left, bottom, right, bottom);
            // the three resonances (setBody), each a band pass with its own Q, at their mix
            const float f0 = 80.0f * std::exp2(bodySize * 2.0f);
            const float fr[3] = { f0, f0 * 2.27f, f0 * 5.13f };
            const float q[3] = { 3.0f, 3.5f, 4.0f };
            const float mix[3] = { 1.0f, 0.7f, 0.45f };
            constexpr int kPoints = 64;
            const uint8_t c = sel(PluckParamId::kBodySize, sel(PluckParamId::kBody, kDrawing));
            for (int i = 0; i < kPoints; ++i)
            {
                const float u = static_cast<float>(i) / (kPoints - 1);
                const float f = std::exp2(lo + u * (hi - lo));
                float mag = 0.0f;
                for (int k = 0; k < 3; ++k)
                {
                    const float d = q[k] * (f / fr[k] - fr[k] / f);
                    mag += mix[k] / std::sqrt(1.0f + d * d);
                }
                const float y = std::clamp(mag * bodyAmt * 0.8f, 0.0f, 1.0f);
                put(i == 0 ? kStrip : kTo, c, 32, left + static_cast<int>(u * (right - left)),
                    bottom - static_cast<int>(y * (bottom - top)));
            }
            for (int k = 0; k < 3; ++k)
            {
                put(kPoint, kDim, 0, xOf(fr[k]), bottom, 3);
            }
            // the note now, and the doubled string's
            if (active)
            {
                const float note = currentNote + tuneSemi + fineCents * 0.01f + pitchBendSemitones;
                const float f = 440.0f * std::exp2((note - 69.0f) / 12.0f);
                put(kLine, kMod, 24, xOf(f), top, xOf(f), bottom);
                if (doubleAmt > 0.0f)
                {
                    const float f2 = f * std::exp2(detuneCents / 1200.0f);
                    put(kLine, sel(PluckParamId::kDetune, kMod), 16, xOf(f2), top + 40, xOf(f2), bottom);
                }
            }
            return n;
        }
        return -1;
    }

    // CE-CC: the editor's help line for each setting
    static const char* paramHelp(int id)
    {
        switch (static_cast<PluckParamId>(id))
        {
            case PluckParamId::kExciter: return "What starts the string: pick, soft finger, mallet or bow";
            case PluckParamId::kBright: return "How sharp the pluck is: more high harmonics at the start";
            case PluckParamId::kPosition: return "Where along the string it is plucked: near the end is thin";
            case PluckParamId::kDecay: return "How long the string rings while the note is held";
            case PluckParamId::kDamping: return "How fast the high harmonics die away: a duller ring";
            case PluckParamId::kStretch: return "Inharmonic partials, as on a stiff piano string";
            case PluckParamId::kDouble: return "A second string, tuned by Detune, for a chorus of two";
            case PluckParamId::kDetune: return "The second string's tuning against the first, in cents";
            case PluckParamId::kBody: return "How much of the wooden body's resonance comes through";
            case PluckParamId::kBodySize: return "The body's size: small is boxy, large is deep";
            case PluckParamId::kVelBright: return "How much a soft note plucks darker than a hard one";
            case PluckParamId::kRelease: return "How fast the string is stopped after the note ends";
            case PluckParamId::kTune: return "Pitch in semitones; the bar moves as it glides";
            case PluckParamId::kFine: return "Pitch in cents; the bar shows vibrato and bend";
            case PluckParamId::kVibRate: return "Vibrato speed";
            case PluckParamId::kVibDepth: return "Vibrato depth, up to a semitone";
            case PluckParamId::kPlayMode: return "When it glides: always, on overlapping notes, or legato";
            case PluckParamId::kGlideTime: return "How long it takes to slide to a new note";
            case PluckParamId::kVolume: return "Output level";
            default: return nullptr;
        }
    }

    static void randomizePatch(Patch& patch, uint32_t seed)
    {
        psyn::Rng rng(seed);
        auto set = [&](PluckParamId id, float val)
        { patch.setParamValue(*id, val, Patch::ParamChangeSource::kPatchAssign); };

        set(PluckParamId::kExciter, static_cast<float>(rng.chance(0.8f) ? rng.rangeInt(0, 2) : 3));
        set(PluckParamId::kBright, rng.range(0.25f, 0.95f));
        set(PluckParamId::kPosition, rng.range(0.05f, 0.45f));
        set(PluckParamId::kDecay, rng.expRange(0.4f, 8.0f));
        set(PluckParamId::kDamping, rng.range(0.0f, 0.8f));
        set(PluckParamId::kStretch, rng.chance(0.7f) ? rng.range(0.0f, 0.15f) : rng.range(0.2f, 0.9f));
        set(PluckParamId::kDouble, rng.chance(0.5f) ? rng.range(0.3f, 1.0f) : 0.0f);
        set(PluckParamId::kDetune, rng.range(2.0f, 14.0f));
        set(PluckParamId::kBody, rng.range(0.0f, 0.6f));
        set(PluckParamId::kBodySize, rng.range(0.1f, 0.9f));
        set(PluckParamId::kRelease, rng.expRange(0.08f, 2.0f));
        set(PluckParamId::kVibDepth, rng.chance(0.2f) ? rng.range(0.02f, 0.2f) : 0.0f);
    }

    static void createMetadata(const Patch& /*patch*/, Patch::Metadata& metadata)
    {
        using namespace polysynth::sdk;

        metadata.params.resize(enumutil::EnumMax<PluckParamId>::value + 1);
        metadata.params.shrink_to_fit();
        if (paramHandlers.empty())
        {
            paramHandlers.resize(enumutil::EnumMax<PluckParamId>::value + 1);
        }
        ParamHelper<PluckVoice> helper(metadata, paramHandlers);

        helper.addParam(
          *PluckParamId::kExciter,
          {
            .displayName = "Exciter",
            .defaultValue = 0,
            .minValue = 0,
            .maxValue = static_cast<Patch::paramvalue_short_t>(kExciterNames.size() - 1),
            .isEnum = true,
            .midiCC = *MidiCCs::kOscParam0,
            .valueFormatter =
              [](const Patch&, Patch::paramvalue_t value)
            { return std::string(kExciterNames[std::clamp<int>(std::lround(value), 0, 3)]); },
          },
          [](auto& v, Patch::optional_paramvalue_t val)
          { v.exciter = static_cast<Exciter>(std::clamp<int>(std::lround(*val), 0, 3)); });

        helper.addParam(*PluckParamId::kBright,
                        { .displayName = "Bright",
                          .defaultValue = 0.65f,
                          .minValue = 0,
                          .maxValue = 1,
                          .midiCC = *MidiCCs::kOscParam0 + 1,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.bright = *val; });

        helper.addParam(*PluckParamId::kPosition,
                        { .displayName = "Position",
                          .defaultValue = 0.18f,
                          .minValue = 0,
                          .maxValue = 0.5f,
                          .midiCC = *MidiCCs::kOscParam0 + 2,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.position = *val; });

        helper.addParam(*PluckParamId::kDecay,
                        { .displayName = "Decay",
                          .defaultValue = 2.5f,
                          .minValue = 0.05f,
                          .maxValue = 30.0f,
                          .editCurve = Param::Curve::kExponential,
                          .midiCC = *MidiCCs::kOscParam0 + 3,
                          .valueFormatter = createTimeFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.decaySec = *val; });

        helper.addParam(*PluckParamId::kDamping,
                        { .displayName = "Damping",
                          .defaultValue = 0.35f,
                          .minValue = 0,
                          .maxValue = 1,
                          .midiCC = *MidiCCs::kOscParam0 + 4,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.damping = *val; });

        helper.addParam(*PluckParamId::kStretch,
                        { .displayName = "Stretch",
                          .defaultValue = 0.0f,
                          .minValue = 0,
                          .maxValue = 1,
                          .midiCC = *MidiCCs::kOscParam0 + 5,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.stretch = *val; });

        helper.addParam(*PluckParamId::kDouble,
                        { .displayName = "Double",
                          .defaultValue = 0.0f,
                          .minValue = 0,
                          .maxValue = 1,
                          .midiCC = *MidiCCs::kOscParam0 + 6,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.doubleAmt = *val; });

        helper.addParam(*PluckParamId::kDetune,
                        { .displayName = "Detune",
                          .defaultValue = 6.0f,
                          .minValue = 0,
                          .maxValue = 50,
                          .midiCC = *MidiCCs::kOscParam0 + 7,
                          .valueFormatter = createCentsFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.detuneCents = *val; });

        helper.addParam(*PluckParamId::kBody,
                        { .displayName = "Body",
                          .defaultValue = 0.25f,
                          .minValue = 0,
                          .maxValue = 1,
                          .midiCC = *MidiCCs::kOscParam0 + 8,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.bodyAmt = *val; });

        helper.addParam(*PluckParamId::kBodySize,
                        { .displayName = "Body Size",
                          .defaultValue = 0.5f,
                          .minValue = 0,
                          .maxValue = 1,
                          .midiCC = *MidiCCs::kOscParam0 + 9,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val)
                        {
                            v.bodySize = *val;
                            v.setBody();
                        });

        helper.addParam(*PluckParamId::kVelBright,
                        { .displayName = "Vel > Bright",
                          .defaultValue = 0.5f,
                          .minValue = 0,
                          .maxValue = 1,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.velBright = *val; });

        helper.addParam(*PluckParamId::kRelease,
                        { .displayName = "Release",
                          .defaultValue = 0.4f,
                          .minValue = 0.02f,
                          .maxValue = 30.0f,
                          .editCurve = Param::Curve::kExponential,
                          .valueFormatter =
                            [](const Patch&, Patch::paramvalue_t value)
                          {
                              return value >= 29.9f ? std::string("Ring")
                                                    : (value < 1.0f ? fmt::format("{:.2f} s", value)
                                                                    : fmt::format("{:.1f} s", value));
                          } },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.releaseSec = *val; });

        helper.addParam(*PluckParamId::kTune,
                        { .displayName = "Tune",
                          .defaultValue = 0.0f,
                          .minValue = -24,
                          .maxValue = 24,
                          .midiCC = *MidiCCs::kOscParam0 + 10,
                          .valueFormatter = createSemitoneFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.tuneSemi = std::round(*val); });

        helper.addParam(*PluckParamId::kFine,
                        { .displayName = "Fine",
                          .defaultValue = 0.0f,
                          .minValue = -100,
                          .maxValue = 100,
                          .midiCC = *MidiCCs::kOscParam0 + 11,
                          .valueFormatter = createCentsFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.fineCents = *val; });

        helper.addParam(*PluckParamId::kVibRate,
                        { .displayName = "Vib Rate",
                          .defaultValue = 5.0f,
                          .minValue = 0.1f,
                          .maxValue = 20.0f,
                          .editCurve = Param::Curve::kExponential,
                          .midiCC = *MidiCCs::kLfo1Frequency,
                          .valueFormatter = createFrequencyFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.vibRateHz = *val; });

        helper.addParam(*PluckParamId::kVibDepth,
                        { .displayName = "Vib Depth",
                          .defaultValue = 0.0f,
                          .minValue = 0,
                          .maxValue = 1,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.vibDepth = *val; });

        helper.addParam(
          *PluckParamId::kPlayMode,
          { .displayName = "Glide Mode",
            .defaultValue = 0,
            .minValue = 0,
            .maxValue = 2,
            .isEnum = true,
            .valueFormatter =
              [](const Patch&, Patch::paramvalue_t value)
            {
                constexpr std::array kModes = { "Always", "Overlap", "Legato" };
                return std::string(kModes.at(std::clamp<int>(std::lround(value), 0, 2)));
            } },
          [](auto& v, Patch::optional_paramvalue_t val)
          { v.playMode = static_cast<PlayMode>(std::clamp<int>(std::lround(*val), 0, 2)); });

        helper.addParam(*PluckParamId::kGlideTime,
                        { .displayName = "Glide Time",
                          .defaultValue = 0.0f,
                          .minValue = 0.0f,
                          .maxValue = 2.0f,
                          .editCurve = Param::Curve::kExponential,
                          .valueFormatter = createTimeFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.glideTimeSec = *val; });

        helper.addParam(*PluckParamId::kVolume,
                        { .displayName = "Volume",
                          .defaultValue = 1.0f,
                          .minValue = 0.0f,
                          .maxValue = 2.0f,
                          .macroOperation = Param::MacroOperation::kMult,
                          .valueFormatter = createPercentFormatter() },
                        [](auto& v, Patch::optional_paramvalue_t val) { v.volume = *val; });

        auto P = [](PluckParamId id) { return EditorElement{ .type = EditorElement::Type::kParam, .id = *id }; };
        const EditorElement E{ .type = EditorElement::Type::kEmpty };

        metadata.layout33 = Patch::Metadata::EditorLayout{
            .sections = {
              { .name = "String",
                .shortName = "String",
                .subsections = { { .elements = { P(PluckParamId::kExciter), P(PluckParamId::kBright), P(PluckParamId::kPosition),
                                                 P(PluckParamId::kDecay), P(PluckParamId::kDamping), P(PluckParamId::kStretch),
                                                 P(PluckParamId::kRelease), P(PluckParamId::kVelBright), P(PluckParamId::kVolume) } } } },
              { .name = "Tone",
                .shortName = "Tone",
                .subsections = { { .elements = { P(PluckParamId::kDouble), P(PluckParamId::kDetune), E,
                                                 P(PluckParamId::kBody), P(PluckParamId::kBodySize) } } } },
              { .name = "Pitch",
                .shortName = "Pitch",
                .subsections = { { .elements = { P(PluckParamId::kTune), P(PluckParamId::kFine), E,
                                                 P(PluckParamId::kVibRate), P(PluckParamId::kVibDepth), E,
                                                 P(PluckParamId::kPlayMode), P(PluckParamId::kGlideTime) } } } },
            },
        };

        metadata.layoutFlat = Patch::Metadata::EditorLayout{
            .sections = {
              { .name = "String",
                .shortName = "String",
                .elements = { P(PluckParamId::kExciter), P(PluckParamId::kBright), P(PluckParamId::kPosition),
                              P(PluckParamId::kDecay), P(PluckParamId::kDamping), P(PluckParamId::kStretch) } },
              { .name = "Tone",
                .shortName = "Tone",
                .elements = { P(PluckParamId::kDouble), P(PluckParamId::kDetune), P(PluckParamId::kBody),
                              P(PluckParamId::kBodySize), P(PluckParamId::kVelBright) } },
              { .name = "Amp",
                .shortName = "Amp",
                .elements = { P(PluckParamId::kRelease), P(PluckParamId::kVolume) } },
              { .name = "Pitch",
                .shortName = "Pitch",
                .elements = { P(PluckParamId::kTune), P(PluckParamId::kFine), P(PluckParamId::kVibRate),
                              P(PluckParamId::kVibDepth), P(PluckParamId::kPlayMode), P(PluckParamId::kGlideTime) } },
            },
        };
        metadata.layout23 = metadata.layoutFlat;

        metadata.initDefaultMacros = [](auto& macros)
        {
            macros[0] = Patch::Metadata::Macro{ .displayName = "Bright",
                                                .modifiers = { { *PluckParamId::kBright, 0.8f } },
                                                .bipolar = true };
            macros[1] = Patch::Metadata::Macro{ .displayName = "Decay",
                                                .modifiers = { { *PluckParamId::kDecay, 0.8f },
                                                               { *PluckParamId::kRelease, 0.5f } },
                                                .bipolar = true };
            macros[2] = Patch::Metadata::Macro{ .displayName = "Position",
                                                .modifiers = { { *PluckParamId::kPosition, 0.8f } },
                                                .bipolar = true };
            macros[3] = Patch::Metadata::Macro{ .displayName = "Stretch",
                                                .modifiers = { { *PluckParamId::kStretch, 1.0f } },
                                                .bipolar = false };
            macros[4] = Patch::Metadata::Macro{ .displayName = "Double",
                                                .modifiers = { { *PluckParamId::kDouble, 1.0f } },
                                                .bipolar = false };
            macros[5] = Patch::Metadata::Macro{ .displayName = "Body",
                                                .modifiers = { { *PluckParamId::kBody, 1.0f } },
                                                .bipolar = true };
            macros[*Patch::SystemMacroId::kVelocity].modifiers = { { *PluckParamId::kVolume, 1.0f } };
        };

        metadata.outputChannels = Patch::Metadata::OutputChannels::kStereo;
    }

  private:
    float noise()
    {
        uint32_t x = noiseState;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        noiseState = x;
        return static_cast<int32_t>(x) * (1.0f / 2147483648.0f);
    }

    void setBody()
    {
        const float f = 80.0f * std::exp2(bodySize * 2.0f); // 80..320 Hz
        body[0].set(f, 3.0f);
        body[1].set(f * 2.27f, 3.5f);
        body[2].set(f * 5.13f, 4.0f);
    }

    // The loops for the current pitch, damping, stretch, and decay or release.
    void updateLoops()
    {
        const float vib = vibDepth > 0.0f ? sdk::fastSine(vibPhase) * vibDepth * 1.0f : 0.0f;
        const float note = currentNote + tuneSemi + fineCents * 0.01f + pitchBendSemitones + vib;
        const float freq = 440.0f * sdk::fastPow2((note - 69.0f) * (1.0f / 12.0f));
        const float t60 = held || releaseSec >= 29.9f ? decaySec : std::min(decaySec, releaseSec);
        // Damping's cutoff follows the note (a number of harmonics), so the tone is the same
        // all the way up: about 128 harmonics at 0, 4 at 100 %. The low pass takes a little off
        // the fundamental too (a loop gain above 1 would let DC run away), so heavy damping
        // shortens high notes, as on a real string.
        const float fc = freq * 4.0f * sdk::fastPow2((1.0f - damping) * 5.0f);
        const float lpCoef = std::min(1.0f, 1.0f - std::exp(-6.2831853f * fc / sdk::kSampleRate));
        const float apCoef = -0.75f * stretch;
        for (int k = 0; k < 2; ++k)
        {
            strings[k].lpCoef = lpCoef;
            strings[k].apCoef = apCoef;
        }
        strings[0].tune(freq, t60);
        if (doubleAmt > 0.0f)
        {
            strings[1].tune(freq * sdk::fastPow2(detuneCents * (1.0f / 1200.0f)), t60);
        }
    }

    // Adds a pluck to the last period of string k.
    void excite(int k, uint32_t seed)
    {
        String& s = strings[k];
        noiseState = (seed ^ (++plucks * 0x9E3779B9u)) | 1u; // no two plucks quite alike
        brightEff = std::clamp(bright * (1.0f - velBright + velBright * velocity_), 0.0f, 1.0f);
        const int period = std::clamp(static_cast<int>(s.delay + 0.5f), 4, kLineSize - 8);
        std::array<float, kLineSize>& buf = scratch;
        const float amp = 1.0f; // velocity sets the level through the Velocity macro (Volume)

        switch (exciter)
        {
            case Exciter::kMallet:
            {
                // one raised-cosine pulse, wider when darker
                const int width = std::clamp(static_cast<int>(2.0f + (1.0f - brightEff) * period * 0.5f), 2, period);
                for (int i = 0; i < period; ++i)
                {
                    buf[i] = i < width ? 0.5f - 0.5f * std::cos(6.2831853f * (i + 0.5f) / width) : 0.0f;
                }
                break;
            }
            case Exciter::kBow:
            {
                // a gentle start: the bow does the rest
                float st = 0.0f;
                const float a = 0.05f + 0.6f * brightEff * brightEff;
                for (int i = 0; i < period; ++i)
                {
                    st += a * (noise() - st);
                    buf[i] = st * 0.3f;
                }
                break;
            }
            default:
            {
                const bool soft = exciter == Exciter::kSoft;
                const float b = soft ? brightEff * 0.6f : brightEff;
                const float a = 0.03f + 0.97f * b * b;
                float st = 0.0f;
                for (int i = 0; i < period; ++i)
                {
                    st += a * (noise() - st);
                    const float win = soft ? (0.5f - 0.5f * std::cos(6.2831853f * (i + 0.5f) / period)) : 1.0f;
                    buf[i] = st * win;
                }
                break;
            }
        }

        // the pick's position: a comb takes out the overtones with a node there
        const int pos = static_cast<int>(position * period + 0.5f);
        if (pos > 0)
        {
            for (int i = period - 1; i >= pos; --i)
            {
                buf[i] -= buf[i - pos];
            }
        }

        // no DC, and the same peak whatever the colour
        float mean = 0.0f;
        for (int i = 0; i < period; ++i)
        {
            mean += buf[i];
        }
        mean /= static_cast<float>(period);
        float peak = 1e-6f;
        for (int i = 0; i < period; ++i)
        {
            buf[i] -= mean;
            peak = std::max(peak, std::abs(buf[i]));
        }
        const float g = amp * 0.6f / peak;
        for (int i = 0; i < period; ++i)
        {
            s.line[(s.write - period + i) & kLineMask] += buf[i] * g;
        }
    }

    Exciter exciter = Exciter::kPick;
    float bright = 0.65f;
    float position = 0.18f;
    float decaySec = 2.5f;
    float damping = 0.35f;
    float stretch = 0.0f;
    float doubleAmt = 0.0f;
    float detuneCents = 6.0f;
    float bodyAmt = 0.25f;
    float bodySize = 0.5f;
    float velBright = 0.5f;
    float releaseSec = 0.4f;
    float tuneSemi = 0.0f;
    float fineCents = 0.0f;
    float vibRateHz = 5.0f;
    float vibDepth = 0.0f;
    float glideTimeSec = 0.0f;
    float volume = 1.0f;

    bool active = false;
    bool held = false;
    bool hasPlayedAnyNote = false;
    int quietBlocks = 0;
    float velocity_ = 1.0f;
    float brightEff = 0.65f;
    float currentNote = 60.0f;
    float targetNote = 60.0f;
    float vibPhase = 0.0f;
    uint32_t noiseState = 0x1234567u;
    std::array<float, 2> bowState{};
    std::array<float, 2> dcIn{};
    std::array<float, 2> dcOut{};
    std::array<BandPass, 3> body{};
    std::array<String, 2> strings{};

    // the pluck is built here, one voice at a time on the audio thread: shared, not per voice
    static inline std::array<float, kLineSize> scratch{};
    static inline uint32_t plucks = 0;
};

} // namespace

} // namespace polysynth

PSYN_REGISTER_CPP_VOICE(polysynth::PluckVoice)
