#ifdef FEATURE_SYNTH

#include "synth_PolySynth.h"
#include "PolySynth/sdk/SynthVoiceSDK.h"

#include "PolySynth/Instrument.h"
#include "PolySynth/Synth.h"
#include "Synth.h"
#include "Platform.h"
#include "Tracker.h"
#include "config.h"
#include "synth_part_clip.h"
#include "fx/insertChannels.h"
#include "cpuMeter.h"
#include "interruptsControl.h"
#include <cr_section_macros.h>
#include <span>
//#include "Audio.h"
//#include "dspinst.h'
//#include "util_math.h"
//#include <cr_section_macros.h>

AUDIO_CORE_RAM void PolySynth::update(void)
{
    if (isBlocked)
    {
        return;
    }

    static constexpr uint32_t kMaxSynthRealtimeBudgetUs = 2100;
    static constexpr uint8_t kOverloadCooldownBlocks = 32;

    if (!AudioStream::renderMode && overloadCooldownBlocks > 0)
    {
        --overloadCooldownBlocks;
        return;
    }

    Timer* timer = (!AudioStream::renderMode && Tracker::getInstance() != nullptr &&
                    Tracker::getInstance()->getPlatform() != nullptr)
                     ? Tracker::getInstance()->getPlatform()->getTimer()
                     : nullptr;
    const uint32_t maxCycles =
      timer != nullptr ? kMaxSynthRealtimeBudgetUs * timer->clockCyclesPerUs() : 0;
    const uint32_t startCycles = timer != nullptr ? timer->clockCycles() : 0;

    static_assert(std::is_same<polysynth::sample_t, float>::value);

    static std::array<polysynth::sample_t, polysynth::kAudioBufferSize> tempBufSendsCommonLeft;
    static std::array<polysynth::sample_t, polysynth::kAudioBufferSize> tempBufSendsCommonRight;
    static std::array<polysynth::sample_t, polysynth::kAudioBufferSize> tempBufPostfaderLeft;
    static std::array<polysynth::sample_t, polysynth::kAudioBufferSize> tempBufPostfaderRight;

    static std::array<std::array<polysynth::sample_t, polysynth::kAudioBufferSize>, 2> tempBufSend;

    for (int partIdx = 0; partIdx < kSynthParts; partIdx++)
    {
        // CE-CC 1.1.101: the part's time (its inserts included), for the Inserts page's CPU view
        struct PartMeter
        {
            uint8_t channel;
            uint32_t start;
            bool on;
            ~PartMeter()
            {
                if (on)
                    cpumeter::addChannel(channel, cpumeter::now() - start);
            }
        } partMeter{ static_cast<uint8_t>(insertfx::kSynth0 + partIdx), cpumeter::enabled ? cpumeter::now() : 0,
                     cpumeter::enabled };
        auto& part = trackerSynth->parts[partIdx];

        if (part.loading.load(std::memory_order_acquire) || part.instrument->getVoiceCount() == 0)
        {
            if (!AudioStream::renderMode)
            {
                continue;
            }

            audio_block_t* blockZero = allocate();
            if (blockZero == NULL)
            {
                return;
            }
            std::fill(std::begin(blockZero->data), std::end(blockZero->data), 0);
            transmit(blockZero, partIdx);
            transmit(blockZero, kRightChannelOffset + partIdx);
            transmit(blockZero, kSend1Offset + partIdx);
            transmit(blockZero, kSend2Offset + partIdx);
            release(blockZero);
            continue;
        }

        insertfx::Channel& inserts =
          insertfx::channel(static_cast<insertfx::ChannelId>(insertfx::kSynth0 + partIdx));
        const bool hasInserts = insertfx::hasActiveSlot(inserts);

#ifdef AUDIO_NULL_IS_SILENCE
        // A part with inserts keeps rendering, so their tails (reverb, delay) ring out; CE-CC: until
        // the part is idle and the tails have died out (inserts.sleeping, set below).
        if (!AudioStream::renderMode && (!hasInserts || (inserts.sleeping && !insertfx::keepsAwake(inserts))) &&
            trackerSynth->synth != nullptr &&
            trackerSynth->synth->prepareSilentInstrument(partIdx))
        {
            continue;
        }
#endif

        if (partIdx > 0 && timer != nullptr && (timer->clockCycles() - startCycles) > maxCycles)
        {
            overloadCooldownBlocks = kOverloadCooldownBlocks;
            return;
        }

        bool isStereo =
          part.patch != nullptr && part.patch->getMetadata().outputChannels ==
                                     polysynth::Patch::Metadata::OutputChannels::kStereo;

        const bool rendersStereo = isStereo;
        // A widening insert (chorus, reverb) turns a mono part into a stereo one.
        isStereo = isStereo || (hasInserts && insertfx::widensStereo(inserts));

        bool hasSends = part.patch != nullptr && part.patch->getMetadata().rendersAuxSends;
        const bool reuseUnmodifiedMono = (!hasSends && !isStereo && gainDB[partIdx] == 0.0f);

        audio_block_t* blockPostFaderLeft = allocate();
        audio_block_t* blockPostFaderRight = isStereo ? allocate() : NULL;
        audio_block_t* blockSendsCommonOrSend1 = allocate();
        audio_block_t* blockSend2 = hasSends ? allocate() : NULL;

        if (blockPostFaderLeft == NULL || (isStereo && blockPostFaderRight == NULL) ||
            blockSendsCommonOrSend1 == NULL || (hasSends && blockSend2 == NULL))
        {
            if (blockPostFaderLeft != NULL)
            {
                release(blockPostFaderLeft);
            }

            if (blockPostFaderRight != NULL)
            {
                release(blockPostFaderRight);
            }

            if (blockSendsCommonOrSend1 != NULL)
            {
                release(blockSendsCommonOrSend1);
            }

            if (blockSend2 != NULL)
            {
                release(blockSend2);
            }

            return;
        }

        std::array<polysynth::AudioBufferRef, 2> tempSendsBufArray = { tempBufSend[0],
                                                                       tempBufSend[1] };

        trackerSynth->synth->renderAudioBuffer(
          { tempBufSendsCommonLeft, tempBufSendsCommonRight },
          std::span<polysynth::AudioBufferRef>(tempSendsBufArray),
          partIdx);

        if (synthscope::part == partIdx) // CE-CC 1.1.104: the editor's scope
        {
            uint32_t at = synthscope::written;
            for (int i = 0; i < polysynth::kAudioBufferSize; i++, at++)
            {
                const float v = std::clamp(tempBufSendsCommonLeft[i], -1.0f, 1.0f);
                synthscope::ring[at % synthscope::kSize] = static_cast<int16_t>(v * 32767.0f);
            }
            synthscope::written = at;
        }

        if (hasInserts)
        {
            if (isStereo && !rendersStereo)
            {
                tempBufSendsCommonRight = tempBufSendsCommonLeft;
            }
            insertfx::processChannel(inserts,
                                     tempBufSendsCommonLeft.data(),
                                     isStereo ? tempBufSendsCommonRight.data() : nullptr,
                                     polysynth::kAudioBufferSize);

            // CE-CC: once the part is idle and the inserts' output is below -100 dB, the part may
            // be skipped again like a part without inserts; a note wakes it (prepareSilentInstrument
            // then returns false).
            float tail = 0.0f;
            for (int i = 0; i < polysynth::kAudioBufferSize; i++)
            {
                tail = std::max(tail, std::fabs(tempBufSendsCommonLeft[i]));
                if (isStereo)
                    tail = std::max(tail, std::fabs(tempBufSendsCommonRight[i]));
            }
            inserts.sleeping = tail < 1.0e-5f && trackerSynth->synth->isInstrumentIdle(partIdx) &&
                               !insertfx::keepsAwake(inserts); // CE-CC 1.1.79: a Loopr
        }
        else
        {
            insertfx::meterChannel(inserts,
                                   tempBufSendsCommonLeft.data(),
                                   rendersStereo ? tempBufSendsCommonRight.data() : nullptr,
                                   polysynth::kAudioBufferSize);
        }

        bool budgetExceeded =
          (timer != nullptr && (timer->clockCycles() - startCycles) > maxCycles);
        if (budgetExceeded)
        {
            overloadCooldownBlocks = kOverloadCooldownBlocks;
        }

        if (!hasSends && !isStereo)
        {
            static_assert(kSynthParts == 3);
            static part_clip::GainCache<kSynthParts> gainCache = {
                { __builtin_nanf(""), __builtin_nanf(""), __builtin_nanf("") },
                { 0.0f, 0.0f, 0.0f }
            };
            const float postGainAmp =
              reuseUnmodifiedMono
                ? 1.0f
                : gainCache.get(partIdx, gainDB[partIdx], polysynth::sdk::dbToAmplitude);

            part_clip::monoPart<polysynth::kAudioBufferSize>(
              tempBufSendsCommonLeft.data(),
              postGainAmp,
              reuseUnmodifiedMono,
              blockSendsCommonOrSend1->data,
              blockPostFaderLeft->data);

            transmit(blockSendsCommonOrSend1, kSend1Offset + partIdx);
            transmit(blockSendsCommonOrSend1, kSend2Offset + partIdx);
            release(blockSendsCommonOrSend1);
        }
        else
        {
            tempBufPostfaderLeft = tempBufSendsCommonLeft;
            if (isStereo)
            {
                tempBufPostfaderRight = tempBufSendsCommonRight;
            }

            polysynth::AudioBufferRef tempBufRef = tempBufSendsCommonLeft;

            if (hasSends)
            {
                auto* srcSend1 = tempBufSend[0].begin();
                auto* srcSend2 = tempBufSend[1].begin();

                auto* destSend1 = blockSendsCommonOrSend1->data;
                auto* destSend2 = blockSend2->data;

                for (int i = 0; i < polysynth::kAudioBufferSize; i++)
                {
                    *(destSend1++) = static_cast<int16_t>(*(srcSend1++) * INT16_MAX);
                    *(destSend2++) = static_cast<int16_t>(*(srcSend2++) * INT16_MAX);
                }
            }
            else
            {
                if (isStereo)
                {
                    for (int idx = 0; idx < polysynth::kAudioBufferSize; idx++)
                    {
                        tempBufSendsCommonLeft[idx] =
                          (tempBufSendsCommonLeft[idx] + tempBufSendsCommonRight[idx]) / 2.0f;
                    }
                }

                polysynth::sdk::saturateSoftClip(tempBufRef, 0.0f);

                auto* src = tempBufSendsCommonLeft.begin();
                auto* dest = blockSendsCommonOrSend1->data;

                for (int i = 0; i < polysynth::kAudioBufferSize; i++)
                {
                    *(dest++) = static_cast<int16_t>(*(src++) * INT16_MAX);
                }
            }

            transmit(blockSendsCommonOrSend1, kSend1Offset + partIdx);
            transmit(hasSends ? blockSend2 : blockSendsCommonOrSend1, kSend2Offset + partIdx);
            release(blockSendsCommonOrSend1);
            if (blockSend2 != NULL)
            {
                release(blockSend2);
            }

            tempBufRef = tempBufPostfaderLeft;
            polysynth::sdk::saturateSoftClip(tempBufRef, gainDB[partIdx]);

            if (isStereo)
            {
                tempBufRef = tempBufPostfaderRight;
                polysynth::sdk::saturateSoftClip(tempBufRef, gainDB[partIdx]);
            }

            if (isStereo)
            {
                auto* srcL = tempBufPostfaderLeft.begin();
                auto* srcR = tempBufPostfaderRight.begin();

                auto* destL = blockPostFaderLeft->data;
                auto* destR = blockPostFaderRight->data;

                for (int i = 0; i < polysynth::kAudioBufferSize; i++)
                {
                    *(destL++) = static_cast<int16_t>(*(srcL++) * INT16_MAX);
                    *(destR++) = static_cast<int16_t>(*(srcR++) * INT16_MAX);
                }
            }
            else
            {
                auto* src = tempBufPostfaderLeft.begin();
                auto* dest = blockPostFaderLeft->data;

                for (int i = 0; i < polysynth::kAudioBufferSize; i++)
                {
                    *(dest++) = static_cast<int16_t>(*(src++) * INT16_MAX);
                }
            }
        }

        transmit(blockPostFaderLeft, partIdx);
        transmit(isStereo ? blockPostFaderRight : blockPostFaderLeft,
                 kRightChannelOffset + partIdx);
        release(blockPostFaderLeft);
        if (blockPostFaderRight != NULL)
        {
            release(blockPostFaderRight);
        }
        if (budgetExceeded)
        {
            break;
        }
    }
}

namespace synthscope
{
volatile int8_t part = -1;
__NOINIT(EXTERNAL_RAM) int16_t ring[kSize]; // plain, so it may live there (no initialiser)
volatile uint32_t written = 0;

bool take(int16_t* out, int count)
{
    if (count > kSize)
        return false;
    DISABLE_AUDIO_INTERRUPTS();
    const uint32_t end = written;
    if (end >= static_cast<uint32_t>(count))
    {
        for (int i = 0; i < count; i++)
            out[i] = ring[(end - count + i) % kSize];
    }
    ENABLE_AUDIO_INTERRUPTS();
    return end >= static_cast<uint32_t>(count);
}
} // namespace synthscope

void PolySynth::init(Synth* trackerSynth)
{
    setCpuTag(cpumeter::kSelfTimed); // CE-CC 1.1.101: it times its parts itself
    PolySynth::trackerSynth = trackerSynth;
    isBlocked = false;
}

AUDIO_CORE_FLASH void PolySynth::setGain(int idx, float gainDB)
{
    assert(idx < kSynthParts);
    PolySynth::gainDB[idx] = gainDB;
}

#endif
