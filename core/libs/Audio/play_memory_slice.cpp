#include "Audio.h"
#include "play_memory.h"
#include "utility/dspinst.h"
#include "fx/songClock.h"
#include "sliceShape.h"

#include <algorithm>
#include <cmath>

AUDIO_CORE_FLASH void AudioPlayMemory::playSlice(uint8_t instrIdx, int8_t note)
{
    //	__disable_irq();
    AudioNoInterrupts();

    if (instrIdx > kSampleInstrumentsCount - 1)
        instrIdx = kSampleInstrumentsCount - 1;
    if (note > MAX_NOTE)
        note = MAX_NOTE;

    lastInstrIdxInPlay = currentInstrIdxInPlay;
    currentInstrIdxInPlay = instrIdx;
    currentInstrIdx = instrIdx;

    refreshStartParameters();

    constrainCurrentTune(note);

    setStartPitch(note);

    applyFinetuneOnPitch(note);

    calculateGlidePitch(note);

    lastNote = note;

    uint16_t startSlice, endSlice;

    if (sliceForcedFlag)
    {
        startSlice = (mtProject.instrument[instrIdx].sliceNumber > 0)
                       ? mtProject.instrument[instrIdx].slices[forcedSlice]
                       : 0;
        endSlice = (!mtProject.instrument[instrIdx].slicePlayThru &&
                    (mtProject.instrument[instrIdx].sliceNumber > 1) &&
                    ((mtProject.instrument[instrIdx].sliceNumber - 1) != forcedSlice))
                     ? mtProject.instrument[instrIdx].slices[forcedSlice + 1]
                     : MAX_16BIT;
    }
    else
    {
        startSlice =
          (mtProject.instrument[instrIdx].sliceNumber > 0)
            ? mtProject.instrument[instrIdx].slices[mtProject.instrument[instrIdx].selectedSlice]
            : 0;
        endSlice = (!mtProject.instrument[instrIdx].slicePlayThru &&
                    (mtProject.instrument[instrIdx].sliceNumber > 1) &&
                    ((mtProject.instrument[instrIdx].sliceNumber - 1) !=
                     mtProject.instrument[instrIdx].selectedSlice))
                     ? mtProject.instrument[instrIdx]
                         .slices[mtProject.instrument[instrIdx].selectedSlice + 1]
                     : MAX_16BIT;
    }

    if (samplePointsSource != nullptr)
    {
        pointsInSamples.start = samplePointsSource->pointsInSamples.start;
        pointsInSamples.end = samplePointsSource->pointsInSamples.end;
    }
    else
    {
        pointsInSamples.start = calculatePointPositionAndSnapToZero(
          startSlice, (uint32_t)currentSampleLength, (int16_t*)currentStartAddress);
        pointsInSamples.end = calculatePointPositionAndSnapToZero(
          endSlice, (uint32_t)currentSampleLength, (int16_t*)currentStartAddress);
    }

    pointsInSamples.loop1 = 0;
    pointsInSamples.loop2 = 0;

    constrainsInSamples.endPoint = pointsInSamples.end - pointsInSamples.start;

    next = currentStartAddress + pointsInSamples.start;
    length = currentSampleLength - pointsInSamples.start;
    iPitchCounter = reverseDirectionFlag ? constrainsInSamples.endPoint - 1 : 0;

    if (currentIsStreamed)
    {
        if (!reverseDirectionFlag && mtProject.instrument[instrIdx].sliceNumber > 0)
        {
            uint8_t activeSlice =
              sliceForcedFlag ? forcedSlice : mtProject.instrument[instrIdx].selectedSlice;
            voiceStreamManager.getSlicePreCache(instrIdx,
                                                activeSlice,
                                                channel,
                                                pointsInSamples.start,
                                                currentSliceCacheAddress,
                                                currentSliceCacheFrames);
        }
        if (channel == 0 && voiceIndex >= 0)
        {
            voiceStreamManager.notifyNoteOn((uint8_t)voiceIndex,
                                            instrIdx,
                                            pointsInSamples.start,
                                            pointsInSamples.start,
                                            pointsInSamples.end,
                                            pointsInSamples.end,
                                            currentPlayMode,
                                            reverseDirectionFlag != 0,
                                            pitchControl,
                                            currentSliceCacheFrames);
        }
    }

    setupSliceShape(instrIdx);

    playing = 1;
    //	__enable_irq();
    AudioInterrupts();
}

AUDIO_CORE_RAM audio_block_t* AudioPlayMemory::updateSlice()
{
    return updateSliceShaped();
}

//============================================================================== CE-CC slice shaping
// Fades: a fade in from the slice's start, and a fade out that sees the end of the slice coming
// (its end point at the pitch it plays, or the fit's length). Crossfade: a new slice on a sounding
// one starts at once, and the old one goes on as a tail that fades out under it (the tail is mixed
// in after the envelope, at the level it had). Fit: the slice is pitched to last a whole number of
// 1/16, 1/8 or 1/4 notes at the tempo, or plays at its pitch and ping-pongs to fill them.

namespace
{
constexpr float kSamplesPerMs = AUDIO_SAMPLE_RATE_EXACT / 1000.0f;
constexpr uint16_t kFitCutFade = 44; // 1 ms: a fit that ends the slice early never clicks

inline uint32_t fadeSamples(float ms)
{
    const float n = ms * kSamplesPerMs + 0.5f;
    return n < 1.0f ? 0 : (uint32_t)n;
}

// the sample at the playhead, interpolated
inline int32_t sliceSample(const AudioPlayMemory::SliceRead& r)
{
    const int32_t i = (int32_t)(r.pos >> 16);
    const int32_t frac = (int32_t)(r.pos & 0xFFFF);
    const int32_t a = r.in[i];
    const int32_t b = (i + 1 < r.frames) ? r.in[i + 1] : a;
    return a + (((b - a) * frac) >> 16);
}

// on by step; false once a read that does not bounce has left the slice
inline bool sliceAdvance(AudioPlayMemory::SliceRead& r, int32_t step)
{
    const int64_t last = (int64_t)(r.frames - 1) << 16;
    r.pos += (r.dir > 0) ? step : -step;
    if (r.pos > last)
    {
        if (!r.bounce)
            return false;
        r.pos = 2 * last - r.pos;
        r.dir = -1;
        if (r.pos < 0)
            r.pos = 0;
    }
    else if (r.pos < 0)
    {
        if (!r.bounce)
            return false;
        r.pos = -r.pos;
        r.dir = 1;
        if (r.pos > last)
            r.pos = last;
    }
    return true;
}

inline int32_t stepOf(float pitch)
{
    const float q = pitch * 65536.0f;
    return q < 1.0f ? 1 : (q > 2.0e9f ? 2000000000 : (int32_t)q);
}
} // namespace

// After the play function has set the points and the pitch.
AUDIO_CORE_FLASH void AudioPlayMemory::setupSliceShape(uint8_t instrIdx)
{
    const strInstrument& ins = mtProject.instrument[instrIdx];
    SliceShape& s = sliceShape;
    s = {};
    s.pitchMul = 1.0f;
    s.lastGain = 1.0f;
    s.fadeIn = fadeSamples(sliceshape::kFadeMs[sliceshape::fadeInStep(ins)]);
    s.fadeOut = fadeSamples(sliceshape::kFadeMs[sliceshape::fadeOutStep(ins)]);
    s.endless = sliceshape::isLoopMode(currentPlayMode);

    const uint8_t fit =
      (sliceshape::isSliceMode(currentPlayMode) && !ins.slicePlayThru) ? ins.sliceFit : 0;
    const float rowsPerSample = songclock::rowsPerSample();
    const uint32_t frames = std::min<uint32_t>(constrainsInSamples.endPoint, (uint32_t)length);
    if (fit >= 1 && fit < sliceshape::kFits && rowsPerSample > 0.0f && frames >= 2)
    {
        const float grid = (float)sliceshape::fitRows(fit) / rowsPerSample; // output samples
        const float d = (float)frames;
        const float fill = std::max(1.0f, roundf(d / grid)) * grid;
        if (!sliceshape::fitLoops(fit))
        {
            s.pitchMul = std::min(4.0f, std::max(0.25f, d / fill));
        }
        else
        {
            s.total = (uint32_t)(fill + 0.5f);
            if (!currentIsStreamed) // a streamed sample plays to its end or the fit, whichever is first
            {
                s.loop = true;
                s.read.in = (const int16_t*)next;
                s.read.frames = (int32_t)frames;
                s.read.dir = reverseDirectionFlag ? -1 : 1;
                s.read.pos = reverseDirectionFlag ? ((int64_t)(frames - 1) << 16) : 0;
                s.read.bounce = true;
            }
        }
        if (s.fadeOut < kFitCutFade)
            s.fadeOut = kFitCutFade;
    }
    s.on = s.fadeIn || (s.fadeOut && !s.endless) || s.pitchMul != 1.0f || s.total;
}

AUDIO_CORE_RAM audio_block_t* AudioPlayMemory::updateSliceShaped()
{
    SliceShape& s = sliceShape;
    if (!s.on)
        return updateSingleShot();
    if (!playing)
        return nullptr;

    const float step = pitchControl * s.pitchMul; // source frames per output sample
    float rem;                                    // output samples to the slice's end, from this block
    audio_block_t* block;
    if (s.loop)
    {
        block = allocate();
        if (!block)
            return nullptr;
        const int32_t stepQ = stepOf(step);
        for (int k = 0; k < AUDIO_BLOCK_SAMPLES; k++)
        {
            block->data[k] = (int16_t)sliceSample(s.read);
            sliceAdvance(s.read, stepQ);
        }
        iPitchCounter = (int32_t)(s.read.pos >> 16);
        rem = (float)s.total - (float)s.age;
    }
    else
    {
        const float pos = (float)iPitchCounter + fPitchCounter;
        rem = reverseDirectionFlag ? pos / step : ((float)constrainsInSamples.endPoint - pos) / step;
        if (s.total)
            rem = std::min(rem, (float)s.total - (float)s.age);
        if (s.pitchMul != 1.0f)
        {
            // the block reads at the fitted pitch; a glide's steps in it stay the note's own
            const float notePitch = pitchControl;
            pitchControl = notePitch * s.pitchMul;
            block = updateSingleShot();
            pitchControl = notePitch + (pitchControl - notePitch * s.pitchMul);
        }
        else
        {
            block = updateSingleShot();
        }
        if (!block)
            return nullptr;
    }

    const uint32_t age = s.age;
    s.age += AUDIO_BLOCK_SAMPLES;
    if (s.total && s.age >= s.total && playing)
    {
        playing = 0; // the fit's length is reached
        if (currentIsStreamed && channel == 0 && voiceIndex >= 0)
            voiceStreamManager.notifyNoteOff((uint8_t)voiceIndex);
    }

    applyShapeGain(block, rem, age);
    return block;
}

// A loop mode's block: the fade in only (a loop has no end to fade out to)
AUDIO_CORE_RAM audio_block_t* AudioPlayMemory::shapeLoopBlock(audio_block_t* block)
{
    SliceShape& s = sliceShape;
    if (!s.on || block == nullptr)
        return block;
    const uint32_t age = s.age;
    s.age += AUDIO_BLOCK_SAMPLES;
    applyShapeGain(block, 1.0e9f, age);
    return block;
}

// The fades over one block: rem output samples to the end from its start, age since the note's
AUDIO_CORE_RAM void AudioPlayMemory::applyShapeGain(audio_block_t* block, float rem, uint32_t age)
{
    SliceShape& s = sliceShape;
    const uint32_t fadeOut = s.endless ? 0 : s.fadeOut;
    if (age >= s.fadeIn && (s.endless || rem - AUDIO_BLOCK_SAMPLES >= (float)fadeOut))
    {
        s.lastGain = 1.0f;
        return;
    }
    const float inStep = s.fadeIn ? 1.0f / s.fadeIn : 0.0f;
    const float outStep = fadeOut ? 1.0f / fadeOut : 0.0f;
    float gIn = s.fadeIn ? std::min(1.0f, age * inStep) : 1.0f;
    float g = 1.0f;
    for (int k = 0; k < AUDIO_BLOCK_SAMPLES; k++)
    {
        float gOut = 1.0f;
        if (s.endless)
        {
        }
        else if (fadeOut)
        {
            gOut = (rem - k) * outStep;
            gOut = gOut > 1.0f ? 1.0f : (gOut < 0.0f ? 0.0f : gOut);
        }
        else if (rem - k <= 0.0f)
        {
            gOut = 0.0f;
        }
        g = gIn * gOut;
        block->data[k] = (int16_t)(block->data[k] * g);
        if (gIn < 1.0f)
            gIn = std::min(1.0f, gIn + inStep);
    }
    s.lastGain = g;
}

// A new slice on a sounding one: crossfade rather than the quick kill and wait
AUDIO_CORE_FLASH bool AudioPlayMemory::sliceCrossfades(uint8_t instrIdx) const
{
    const strInstrument& ins = mtProject.instrument[instrIdx];
    if (!sliceshape::hasFades(ins.playMode) || !sliceshape::hasFades(currentPlayMode))
        return false;
    if (sliceshape::fadeOutStep(ins) == 0) // the old note needs a fade out to go under the new one
        return false;
    // the tail reads the sample memory directly
    return playing && envelope.state != envelopePhaseIdle && !currentIsStreamed;
}

// The sounding slice goes on as a tail, at the level it has now, fading out over the new fade out
AUDIO_CORE_FLASH void AudioPlayMemory::startSliceTail(uint8_t instrIdx)
{
    const SliceShape& s = sliceShape;
    SliceRead read;
    float pitch = pitchControl;
    if (s.on && s.loop)
    {
        read = s.read;
    }
    else
    {
        read.in = (const int16_t*)next;
        read.frames = (int32_t)std::min<uint32_t>(constrainsInSamples.endPoint, (uint32_t)length);
        read.pos = ((int64_t)iPitchCounter << 16) + (int64_t)(fPitchCounter * 65536.0f);
        read.dir = reverseDirectionFlag ? -1 : 1;
        if (sliceshape::isLoopMode(currentPlayMode) && loopBackwardFlag)
            read.dir = -read.dir; // the loop's playhead is on its way back
        read.bounce = false;
        if (s.on)
            pitch *= s.pitchMul;
    }
    if (read.in == nullptr || read.frames < 2 || read.pos < 0 || (read.pos >> 16) >= read.frames - 1)
        return;
    const int32_t step = stepOf(pitch);

    // output samples the tail has left
    float rem;
    if (read.bounce)
        rem = (float)s.total - (float)s.age;
    else if (read.dir > 0)
        rem = (float)((((int64_t)(read.frames - 1) << 16) - read.pos) / step);
    else
        rem = (float)(read.pos / step);
    if (s.on && s.total && !read.bounce)
        rem = std::min(rem, (float)s.total - (float)s.age);
    float fade = (float)fadeSamples(sliceshape::kFadeMs[sliceshape::fadeOutStep(mtProject.instrument[instrIdx])]);
    const float n = std::min(fade, rem);
    if (n < 1.0f)
        return;

    int64_t gain = envelope.mult_hires;
    gain = (int64_t)(gain * (s.on ? s.lastGain : 1.0f));
    if (isHeadroomEnabled)
        gain >>= 1;
    if (gain <= 0)
        return;

    // a free tail, or the quieter one
    SliceTail* t = &sliceTail[0];
    for (int i = 0; i < kSliceTails; i++)
    {
        if (!sliceTail[i].on)
        {
            t = &sliceTail[i];
            break;
        }
        if (sliceTail[i].gain < t->gain)
            t = &sliceTail[i];
    }
    t->read = read;
    t->step = step;
    t->left = (uint32_t)n;
    t->gain = (int32_t)gain;
    t->dec = (int32_t)(gain / (int64_t)t->left);
    if (t->dec < 1)
        t->dec = 1;
    t->on = true;
}

AUDIO_CORE_FLASH void AudioPlayMemory::crossfadeSlice(uint8_t instrIdx, int8_t note, bool isPrev)
{
    startSliceTail(instrIdx);
    stackedPlay.enable = false;
    envelopeSwitchPhase(envelope.passFlag ? envelopePhaseSustain : envelopePhaseDelay);
    if (isPrev)
        playForPrev(instrIdx, note);
    else
        play(instrIdx, note);
}

// After the envelope: the tails at their own level
AUDIO_CORE_RAM void AudioPlayMemory::mixSliceTails(audio_block_t* block)
{
    for (int i = 0; i < kSliceTails; i++)
    {
        SliceTail& t = sliceTail[i];
        if (!t.on)
            continue;
        int16_t* out = block->data;
        for (int k = 0; k < AUDIO_BLOCK_SAMPLES; k++)
        {
            if (t.left == 0 || t.gain <= 0)
            {
                t.on = false;
                break;
            }
            const int32_t v = out[k] + (int32_t)(((int64_t)sliceSample(t.read) * t.gain) >> 30);
            out[k] = (int16_t)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
            t.gain -= t.dec;
            t.left--;
            if (!sliceAdvance(t.read, t.step))
            {
                t.on = false;
                break;
            }
        }
    }
}
