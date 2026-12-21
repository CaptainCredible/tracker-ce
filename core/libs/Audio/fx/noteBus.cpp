#include "noteBus.h"

#include <cr_section_macros.h>

#include <cmath>

namespace notebus
{
namespace
{
// Each channel's held notes in slots of their own: note + 1 (0: empty) and when it was pressed.
// Written from the MIDI handlers and the sequencer, which may interrupt each other: each change is
// one slot's fields, so an interrupted one can lose or repeat a note, never mix the list up.
// Zero-initialised: nothing held.
struct Held
{
    volatile uint8_t note;
    volatile uint32_t order;
};
// CE-CC 1.1.106: in the on-chip RAM (zeroed at boot like DTCM, cached), to leave DTCM room
__BSS(SRAM_OC) Held held[kChannels][kHeldMax];
volatile uint32_t pressCount;

float hzOf(int note)
{
    return 440.0f * std::exp2((note - 69) / 12.0f);
}
} // namespace

void noteOn(uint8_t channel, uint8_t note)
{
    if (channel < 1 || channel > kChannels || note >= 128)
        return;
    Held* h = held[channel - 1];
    const uint8_t v = static_cast<uint8_t>(note + 1);
    const uint32_t order = pressCount + 1;
    pressCount = order;
    int at = -1, oldest = 0;
    for (int i = 0; i < kHeldMax; i++)
    {
        if (h[i].note == v)
        {
            at = i; // pressed again: it becomes the newest
            break;
        }
        if (at < 0 && h[i].note == 0)
            at = i;
        if (h[i].order < h[oldest].order)
            oldest = i;
    }
    if (at < 0)
        at = oldest; // all taken: the oldest makes way
    h[at].order = order;
    h[at].note = v;
}

void noteOff(uint8_t channel, uint8_t note)
{
    if (channel < 1 || channel > kChannels || note >= 128)
        return;
    Held* h = held[channel - 1];
    for (int i = 0; i < kHeldMax; i++)
    {
        if (h[i].note == note + 1)
            h[i].note = 0;
    }
}

void releaseAll()
{
    for (auto& ch : held)
    {
        for (Held& h : ch)
            h.note = 0;
    }
}

float heldHz(int channel)
{
    float hz = 0.0f;
    return heldNotes(channel, &hz, 1) > 0 ? hz : 0.0f;
}

int heldNotes(int channel, float* hz, int max)
{
    if (channel < 1 || channel > kChannels || max <= 0)
        return 0;
    max = max > kHeldMax ? kHeldMax : max;
    int note[kHeldMax];
    uint32_t order[kHeldMax];
    int count = 0;
    for (const Held& h : held[channel - 1])
    {
        const int v = h.note;
        if (v == 0)
            continue;
        const uint32_t o = h.order;
        int i = count++; // insertion sort by when it was pressed
        while (i > 0 && order[i - 1] > o)
        {
            note[i] = note[i - 1];
            order[i] = order[i - 1];
            i--;
        }
        note[i] = v - 1;
        order[i] = o;
    }
    const int first = count > max ? count - max : 0;
    for (int i = first; i < count; i++)
        hz[i - first] = hzOf(note[i]);
    return count - first;
}

uint32_t newestPress(int channel)
{
    if (channel < 1 || channel > kChannels)
        return 0;
    uint32_t newest = 0;
    for (const Held& h : held[channel - 1])
    {
        if (h.note != 0 && h.order > newest)
            newest = h.order;
    }
    return newest;
}

} // namespace notebus
