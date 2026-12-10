#include "fft.h"
#include "fftTables.h"

namespace fft
{
namespace
{
constexpr int kHalf = kSize / 2; // the complex FFT's size

// In place, radix 2, decimation in time, on kHalf complex values (re, im interleaved). sign -1: forward.
void complexFft(float* d, float sign)
{
    // bit reversal
    for (int i = 1, j = 0; i < kHalf; i++)
    {
        int bit = kHalf >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
        {
            float t = d[2 * i];
            d[2 * i] = d[2 * j];
            d[2 * j] = t;
            t = d[2 * i + 1];
            d[2 * i + 1] = d[2 * j + 1];
            d[2 * j + 1] = t;
        }
    }
    for (int len = 2; len <= kHalf; len <<= 1)
    {
        const int half = len >> 1;
        const int step = kSize / len; // twiddle k: exp(-2 pi i k / len) = table[k * step] (of 2 pi / kSize)
        for (int i = 0; i < kHalf; i += len)
        {
            for (int k = 0; k < half; k++)
            {
                const float wr = kCos[k * step], wi = sign * kSin[k * step];
                float* a = d + 2 * (i + k);
                float* b = d + 2 * (i + k + half);
                const float tr = b[0] * wr - b[1] * wi, ti = b[0] * wi + b[1] * wr;
                b[0] = a[0] - tr;
                b[1] = a[1] - ti;
                a[0] += tr;
                a[1] += ti;
            }
        }
    }
}
} // namespace

void forward(float* d)
{
    complexFft(d, -1.0f);
    // split the packed transform into the real signal's bins
    const float r0 = d[0], i0 = d[1];
    d[0] = r0 + i0;
    d[1] = r0 - i0;
    for (int k = 1; k <= kHalf / 2; k++)
    {
        const int m = kHalf - k;
        const float ar = d[2 * k], ai = d[2 * k + 1], br = d[2 * m], bi = d[2 * m + 1];
        const float er = 0.5f * (ar + br), ei = 0.5f * (ai - bi); // even part
        const float orr = 0.5f * (ai + bi), oi = -0.5f * (ar - br); // odd part
        const float wr = kCos[k], wi = -kSin[k];
        const float tr = orr * wr - oi * wi, ti = orr * wi + oi * wr;
        d[2 * k] = er + tr;
        d[2 * k + 1] = ei + ti;
        if (m != k)
        {
            const float wr2 = kCos[m], wi2 = -kSin[m];
            const float or2 = orr, oi2 = -oi; // the odd part's conjugate for bin m
            const float tr2 = or2 * wr2 - oi2 * wi2, ti2 = or2 * wi2 + oi2 * wr2;
            d[2 * m] = er + tr2;
            d[2 * m + 1] = -ei + ti2;
        }
    }
}

void inverse(float* d)
{
    const float x0 = d[0], xn = d[1];
    d[0] = 0.5f * (x0 + xn);
    d[1] = 0.5f * (x0 - xn);
    for (int k = 1; k <= kHalf / 2; k++)
    {
        const int m = kHalf - k;
        const float ar = d[2 * k], ai = d[2 * k + 1], br = d[2 * m], bi = d[2 * m + 1];
        // even = (X[k] + conj X[m]) / 2, odd = (X[k] - conj X[m]) / 2 * exp(+2 pi i k / N)
        const float er = 0.5f * (ar + br), ei = 0.5f * (ai - bi);
        const float dr = 0.5f * (ar - br), di = 0.5f * (ai + bi);
        const float wr = kCos[k], wi = kSin[k];
        const float orr = dr * wr - di * wi, oi = dr * wi + di * wr;
        // z[k] = even + i odd
        d[2 * k] = er - oi;
        d[2 * k + 1] = ei + orr;
        if (m != k)
        {
            // z[m] = conj(even) + i conj(odd)
            d[2 * m] = er + oi;
            d[2 * m + 1] = -ei + orr;
        }
    }
    complexFft(d, 1.0f);
    const float scale = 1.0f / kHalf;
    for (int i = 0; i < kSize; i++)
        d[i] *= scale;
}

} // namespace fft
