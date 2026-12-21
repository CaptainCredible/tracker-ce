#include "cpuMeter.h"

#include "Platform.h"
#include "fx/insertChannels.h"
#include "interruptsControl.h"

#include <string.h>

static_assert(cpumeter::kChannels == insertfx::kChannelCount);
static_assert(cpumeter::kSlots == insertfx::kSlots);

namespace cpumeter
{
volatile bool enabled = false;
Totals acc = {};

namespace
{
Timer* cycleTimer = nullptr;
}

void setTimer(Timer* timer)
{
    cycleTimer = timer;
}

uint32_t now()
{
    return cycleTimer != nullptr ? cycleTimer->clockCycles() : 0;
}

uint32_t cyclesPerUs()
{
    return cycleTimer != nullptr ? cycleTimer->clockCyclesPerUs() : 600;
}

void take(Totals& out)
{
    DISABLE_AUDIO_INTERRUPTS();
    out = acc;
    memset(&acc, 0, sizeof(acc));
    ENABLE_AUDIO_INTERRUPTS();
}
} // namespace cpumeter
