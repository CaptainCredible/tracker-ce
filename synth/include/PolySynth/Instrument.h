#pragma once

#include <span>

#include <memory>

#include "LiveValue.h"
#include "MidiEvent.h"
#include "PImpl.h"

namespace polysynth
{
class Patch;
class MidiSource;
class InstrumentImpl;

/**
 * Abstraction of an instrument, as a sound generator.
 */
class Instrument : public PImpl<InstrumentImpl>
{
  public:
    enum class LocalMode
    {
        kOff, // Do not play events directly from pads, only from midi input
        kOn,  // Play events directly from pads as well as from midi input
    };

    virtual void assignPatch(std::shared_ptr<Patch> patch) = 0;
    virtual void connect(MidiSource& midiSource) = 0;
    virtual void setMidiChannel(int channel) = 0;
    [[nodiscard]] virtual int getMidiChannel() const = 0;
    virtual void setLocalMode(LocalMode mode) = 0;
    [[nodiscard]] virtual LocalMode getLocalMode() const = 0;
    [[nodiscard]] virtual int getVoiceCount() const = 0;
    virtual void setVoiceCount(int voiceCount) = 0;
    virtual void reset() = 0;

    /**
     * CE-CC: a snapshot of the first voice's waveform for the editor's drawing
     * (InstrumentVoice::renderGraph). False when the instrument has no voice.
     */
    virtual bool renderGraph(std::span<float> /*points*/) { return false; }
    /**
     * CE-CC 1.1.101: for the editor's modulation display: how many notes have started (it counts
     * up), whether a voice still holds a note, and the last note started. False when the instrument
     * cannot tell.
     */
    virtual bool getNoteActivity(uint32_t& /*noteOns*/, bool& /*held*/, uint8_t& /*lastNote*/, uint8_t& /*lastVelocity*/) const
    {
        return false;
    }
    /**
     * CE-CC: what the voice that started last is doing now (LiveValue), as many as fit. -1 when
     * the engine does not tell (a plugin without PSYN_FLAG_HAS_LIVE_STATE).
     */
    virtual int getLiveValues(std::span<LiveValue> /*out*/) { return -1; }
    /** CE-CC: the last started voice's custom editor drawing; -1 when it does not draw. */
    virtual int drawEditor(int /*section*/, int /*selectedParam*/, int /*w*/, int /*h*/, std::span<DrawCmd> /*out*/)
    {
        return -1;
    }

    virtual ~Instrument() = default;
};
}
