#pragma once
#include <vector>
#include <cmath>
#include <numeric>
#include <cstring>
#include <algorithm>

namespace midclear
{
/** Streaming rational-ratio resampler (polyphase windowed-sinc, linear phase).
    Converts inRate -> outRate for any pair of integer rates, e.g. 44100 -> 48000 (L/M = 160/147).
    No allocation after configure(). Deterministic: the result does not depend on how the input is chopped into calls. */
class RationalResampler
{
public:
    static constexpr int kTaps = 96;                 // taps per phase: ~2.6 kHz transition band at 44.1 kHz, > 85 dB stop band

    void configure (int inRate, int outRate, int maxInputPerCall)
    {
        const int g = std::gcd (inRate, outRate);
        L = outRate / g;
        M = inRate / g;
        this->inRate = inRate;
        this->outRate = outRate;
        maxIn = maxInputPerCall;

        // prototype low-pass designed at the up-sampled rate (inRate * L)
        const int total = kTaps * L;
        const double fs = (double) inRate * (double) L;
        const double cutoff = 0.5 * (double) std::min (inRate, outRate) * 0.93;     // 93 % of the narrower Nyquist
        const double fc = cutoff / fs;
        const double centre = 0.5 * (double) (total - 1);
        const double beta = 9.0;
        const double i0b = bessel0 (beta);

        coef.assign ((size_t) L * kTaps, 0.0f);
        std::vector<double> h ((size_t) total);
        double sum = 0.0;
        for (int i = 0; i < total; ++i)
        {
            const double t = (double) i - centre;
            const double x = 2.0 * fc * t;
            const double sinc = std::abs (x) < 1.0e-12 ? 1.0 : std::sin (kPi * x) / (kPi * x);
            const double r = t / centre;
            const double win = bessel0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / i0b;
            h[(size_t) i] = 2.0 * fc * sinc * win;
            sum += h[(size_t) i];
        }
        const double norm = (double) L / sum;       // unity gain at DC after the L-fold interpolation
        for (int phase = 0; phase < L; ++phase)
            for (int k = 0; k < kTaps; ++k)
                coef[(size_t) phase * kTaps + (size_t) k] = (float) (h[(size_t) (phase + k * L)] * norm);

        work.assign ((size_t) (kTaps - 1 + maxIn), 0.0f);
        reset();
    }

    void reset()
    {
        std::fill (work.begin(), work.end(), 0.0f);
        n0 = 0;
        phase = 0;
    }

    bool isIdentity() const { return L == 1 && M == 1; }

    /** max number of output samples one call with n inputs can produce */
    int maxOutputFor (int n) const { return (int) (((long long) n * L) / M) + 2; }

    /** group delay of the filter, in INPUT samples */
    double delayInputSamples() const { return ((double) kTaps - 1.0 / (double) L) * 0.5; }
    /** group delay of the filter, in OUTPUT samples */
    double delayOutputSamples() const { return delayInputSamples() * (double) L / (double) M; }

    /** Resamples n input samples, writes the produced samples to out and returns how many. */
    int process (const float* in, int n, float* out)
    {
        if (n > maxIn) n = maxIn;
        // work = [ last kTaps-1 inputs of the previous call | the n new inputs ]
        float* w = work.data();
        std::memcpy (w + (kTaps - 1), in, sizeof (float) * (size_t) n);

        int produced = 0;
        while (n0 < n)
        {
            const float* x = w + (kTaps - 1) + n0;                // x[n0]
            const float* c = coef.data() + (size_t) phase * kTaps;
            float acc = 0.0f;
            for (int k = 0; k < kTaps; ++k) acc += c[k] * x[-k];
            out[produced++] = acc;

            const int step = phase + M;
            n0 += step / L;
            phase = step % L;
        }
        n0 -= n;

        // keep the newest kTaps-1 samples for the next call
        std::memmove (w, w + n, sizeof (float) * (size_t) (kTaps - 1));
        return produced;
    }

private:
    static double bessel0 (double x)
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 60; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; if (term < 1.0e-14 * sum) break; }
        return sum;
    }
    static constexpr double kPi = 3.14159265358979323846;

    int L = 1, M = 1, inRate = 48000, outRate = 48000, maxIn = 0;
    int n0 = 0, phase = 0;
    std::vector<float> coef, work;
};
} // namespace midclear
