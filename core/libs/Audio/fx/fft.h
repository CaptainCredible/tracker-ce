#ifndef LIBS_AUDIO_FX_FFT_H_
#define LIBS_AUDIO_FX_FFT_H_

// CE-CC: a 512-point real FFT for the spectral inserts (Smear). Plain functions on a caller's buffer,
// no state; the twiddles are a const table (fftTables.h, in flash).

namespace fft
{

constexpr int kSize = 512;
constexpr int kBins = kSize / 2 + 1; // 0 .. Nyquist

// In place. Out: data[0] = bin 0 (real), data[1] = bin kSize/2 (real), then bin k's real and imaginary
// parts at data[2k], data[2k + 1] for k = 1 .. kSize/2 - 1.
void forward(float* data);
// The inverse of forward, scaling included: inverse(forward(x)) == x.
void inverse(float* data);

} // namespace fft

#endif // LIBS_AUDIO_FX_FFT_H_
