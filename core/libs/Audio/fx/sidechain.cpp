#include "sidechain.h"

#include <cr_section_macros.h>
#include <cstring>

namespace sidechain
{
namespace
{
// [which half][bus][side][sample]: one half is written this block, the other read
__NOINIT(EXTERNAL_RAM) float buffers[2][kBuses][2][kBlock];
__NOINIT(EXTERNAL_RAM) bool sent[2][kBuses];
uint8_t writing = 0; // .bss: zero before init
bool ready = false;
} // namespace

void init()
{
    ready = false;
    std::memset(buffers, 0, sizeof(buffers));
    std::memset(sent, 0, sizeof(sent));
    writing = 0;
    ready = true;
}

void nextBlock()
{
    if (!ready)
        return;
    writing ^= 1;
    for (int b = 0; b < kBuses; b++)
    {
        if (sent[writing][b])
            std::memset(buffers[writing][b], 0, sizeof(buffers[writing][b]));
        sent[writing][b] = false;
    }
}

void send(int bus, const float* l, const float* r, uint32_t n, float gain)
{
    if (!ready || bus < 0 || bus >= kBuses || n > kBlock)
        return;
    float* dl = buffers[writing][bus][0];
    float* dr = buffers[writing][bus][1];
    if (r == nullptr)
        r = l;
    for (uint32_t i = 0; i < n; i++)
    {
        dl[i] += l[i] * gain;
        dr[i] += r[i] * gain;
    }
    sent[writing][bus] = true;
}

const float* left(int bus)
{
    if (!ready || bus < 0 || bus >= kBuses || !sent[writing ^ 1][bus])
        return nullptr;
    return buffers[writing ^ 1][bus][0];
}

const float* right(int bus)
{
    if (!ready || bus < 0 || bus >= kBuses || !sent[writing ^ 1][bus])
        return nullptr;
    return buffers[writing ^ 1][bus][1];
}

} // namespace sidechain
