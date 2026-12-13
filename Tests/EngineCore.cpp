// Headless test of the processing chain (no JUCE): latency, resampling, block-size independence, linked stereo,
// and noise reduction on synthetic sung material.   Run with MIDCLEAR_REPORT=1 for the measurement tables.
#include "NoiseEngine.h"
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cmath>
#include <vector>
#include <algorithm>
#include <functional>

using namespace midclear;
using Sig = std::vector<float>;

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf ("FAIL  %s  (line %d)\n", #cond, __LINE__); ++failures; } else std::printf ("ok    %s\n", #cond); } while (0)

struct Rng { uint64_t s; explicit Rng (uint64_t seed) : s (seed * 2654435761u + 88172645463325252ull) {}
    float next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return (float) ((s >> 11) * (1.0 / 9007199254740992.0)) * 2.0f - 1.0f; } };

static const double PI = 3.14159265358979323846;
static double db (double a) { return 20.0 * std::log10 (std::max (a, 1.0e-9)); }
static double rms (const Sig& x, size_t a, size_t b) { double s = 0; for (size_t i = a; i < b; ++i) s += (double) x[i] * x[i]; return std::sqrt (s / (double) (b - a)); }

// ---- test material ----
static Sig whiteNoise (double fs, double sec, double rmsDb, int seed)
{
    Rng r (seed); Sig x ((size_t) (fs * sec));
    for (auto& v : x) v = r.next() * 1.732f;
    const float g = (float) std::pow (10.0, rmsDb / 20.0);
    for (auto& v : x) v *= g;
    return x;
}
static Sig pinkish (double fs, double sec, double rmsDb, int seed)     // room-tone-like: low-passed noise + rumble
{
    Sig w = whiteNoise (fs, sec, 0.0, seed), x (w.size());
    float a = 0, b = 0;
    for (size_t i = 0; i < w.size(); ++i) { a += 0.12f * (w[i] - a); b += 0.02f * (w[i] - b); x[i] = a + 3.0f * b; }
    const double r = rms (x, 0, x.size());
    const float g = (float) (std::pow (10.0, rmsDb / 20.0) / r);
    for (auto& v : x) v *= g;
    return x;
}
static Sig hum (double fs, double sec, double rmsDb)
{
    Sig x ((size_t) (fs * sec));
    for (size_t i = 0; i < x.size(); ++i) { const double t = (double) i / fs; x[i] = (float) (std::sin (2*PI*50*t) + 0.5*std::sin (2*PI*100*t) + 0.3*std::sin (2*PI*150*t)); }
    const double r = rms (x, 0, x.size()); const float g = (float) (std::pow (10.0, rmsDb / 20.0) / r);
    for (auto& v : x) v *= g;
    return x;
}
// a sung phrase: harmonic series with formants, vibrato, soft attack/release
static Sig sungPhrase (double fs, double sec, double f0, double peakDb, int seed)
{
    Rng r (seed);
    Sig x ((size_t) (fs * sec), 0.0f);
    const double formants[3][2] = { { 650, 250 }, { 1700, 300 }, { 2700, 350 } };
    double phase[48] = {};
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = (double) i / fs;
        const double f = f0 * std::pow (2.0, 0.25 / 12.0 * std::sin (2*PI*5.5*t));      // vibrato +-25 cents
        double s = 0;
        for (int k = 1; k < 48 && f * k < 8000.0; ++k)
        {
            phase[k] += 2*PI*f*k/fs;
            double env = 0.02;
            for (auto& fm : formants) env += std::exp (-0.5 * std::pow ((f * k - fm[0]) / fm[1], 2.0));
            s += env / std::pow ((double) k, 0.8) * std::sin (phase[k]);
        }
        const double a = std::min (1.0, t / 0.04) * std::min (1.0, (sec - t) / 0.12);
        x[i] = (float) (s * a);
    }
    float pk = 0; for (float v : x) pk = std::max (pk, std::abs (v));
    const float g = (float) std::pow (10.0, peakDb / 20.0) / pk;
    for (auto& v : x) v *= g;
    (void) r;
    return x;
}
// [0.5 s silence][phrase 1.2 s][0.6 s gap][phrase 1.2 s][0.7 s silence]  (returns segment boundaries too)
struct Take { Sig clean; std::vector<std::pair<size_t, size_t>> voiced, gaps; };
static Take makeTake (double fs, double f1, double f2, double peakDb)
{
    Take t; const size_t n = (size_t) (fs * 4.2); t.clean.assign (n, 0.0f);
    auto put = [&] (double at, const Sig& s) { for (size_t i = 0; i < s.size(); ++i) t.clean[(size_t) (at * fs) + i] += s[i]; };
    put (0.5, sungPhrase (fs, 1.2, f1, peakDb, 1));
    put (2.3, sungPhrase (fs, 1.2, f2, peakDb, 2));
    t.voiced = { { (size_t) (0.75 * fs), (size_t) (1.55 * fs) }, { (size_t) (2.55 * fs), (size_t) (3.35 * fs) } };
    t.gaps   = { { (size_t) (0.1 * fs), (size_t) (0.4 * fs) }, { (size_t) (2.0 * fs), (size_t) (2.2 * fs) }, { (size_t) (3.9 * fs), (size_t) (4.1 * fs) } };
    return t;
}

// ---- running the engine ----
static Sig runEngine (const Sig& in, double fs, float amount, int block, NoiseEngine* keep = nullptr, float strengthOverride = -1.0f)
{
    NoiseEngine local; NoiseEngine& e = keep ? *keep : local;
    e.prepare (fs, 1);
    e.setStrengthOverrideForTesting (strengthOverride);
    Sig out = in;
    for (size_t pos = 0; pos < in.size(); pos += (size_t) block)
    {
        const int n = (int) std::min ((size_t) block, in.size() - pos);
        float* ch[1] = { out.data() + pos };
        e.process (ch, 1, n, amount);
    }
    return out;
}
static void runStereo (const Sig& L, const Sig& R, Sig& oL, Sig& oR, double fs, float amount, int block)
{
    NoiseEngine e; e.prepare (fs, 2); oL = L; oR = R;
    for (size_t pos = 0; pos < L.size(); pos += (size_t) block)
    {
        const int n = (int) std::min ((size_t) block, L.size() - pos);
        float* ch[2] = { oL.data() + pos, oR.data() + pos };
        e.process (ch, 2, n, amount);
    }
}
// delay (in samples) at which out best matches in
static int measureDelay (const Sig& in, const Sig& out, int maxLag)
{
    double best = -1e30; int bestLag = 0;
    for (int lag = 0; lag <= maxLag; ++lag)
    {
        double c = 0;
        for (size_t i = 6000; i + (size_t) lag < in.size() - 100 && i < 30000; ++i) c += (double) in[i] * out[i + (size_t) lag];
        if (c > best) { best = c; bestLag = lag; }
    }
    return bestLag;
}

int main()
{
    const bool report = std::getenv ("MIDCLEAR_REPORT") != nullptr;

    // 1. latency is reported correctly at every common sample rate (cross-correlation of a band-limited noise burst)
    for (double fs : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
    {
        Sig x = whiteNoise (fs, 1.0, -20.0, 7);
        // band-limit below ~12 kHz so every path is flat
        float a = 0; for (auto& v : x) { a += 0.45f * (v - a); v = a; }
        NoiseEngine e; e.prepare (fs, 1);
        auto y = runEngine (x, fs, 0.06f, 512, &e);       // 6 %: wet path with almost no reduction
        const int d = measureDelay (x, y, e.getLatencySamples() + 80);
        std::printf ("      %.0f Hz: reported latency %d samples (%.1f ms), measured %d, underflows %d\n", fs, e.getLatencySamples(), 1000.0 * e.getLatencySamples() / fs, d, e.getUnderflowCount());
        CHECK (std::abs (d - e.getLatencySamples()) <= 1);
        CHECK (e.getUnderflowCount() == 0);
    }

    // 2. 0 % is exactly the input, delayed by the reported latency
    {
        Sig x = whiteNoise (44100.0, 0.6, -18.0, 3);
        NoiseEngine e; auto y = runEngine (x, 44100.0, 0.0f, 300, &e);
        const int lat = e.getLatencySamples();
        double maxDiff = 0; for (size_t i = (size_t) lat + 10; i < x.size(); ++i) maxDiff = std::max (maxDiff, (double) std::abs (y[i] - x[i - (size_t) lat]));
        CHECK (maxDiff < 1.0e-6);
    }

    // 3. the output does not depend on how the host chops the audio into blocks (incl. blocks larger than the internal chunk)
    {
        auto take = makeTake (44100.0, 220.0, 330.0, -12.0);
        Sig x = take.clean; Sig n = whiteNoise (44100.0, 4.2, -45.0, 5); for (size_t i = 0; i < x.size(); ++i) x[i] += n[i];
        auto ref = runEngine (x, 44100.0, 0.6f, 480);
        double worst = 0;
        for (int blk : { 1, 37, 64, 512, 1000, 4096, 9000 })
        {
            auto y = runEngine (x, 44100.0, 0.6f, blk);
            double d = 0; for (size_t i = 0; i < x.size(); ++i) d = std::max (d, (double) std::abs (y[i] - ref[i]));
            worst = std::max (worst, d);
        }
        std::printf ("      largest difference between block sizes: %.2e\n", worst);
        CHECK (worst < 1.0e-5);
    }

    // 4. no underflows with awkward random block sizes, at several rates
    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        Sig x = whiteNoise (fs, 3.0, -30.0, 9);
        NoiseEngine e; e.prepare (fs, 1); Rng r (11);
        size_t pos = 0;
        while (pos < x.size())
        {
            const int n = (int) std::min (x.size() - pos, (size_t) (1 + (int) ((r.next() * 0.5f + 0.5f) * 1500)));
            float* ch[1] = { x.data() + pos }; e.process (ch, 1, n, 0.5f); pos += (size_t) n;
        }
        CHECK (e.getUnderflowCount() == 0);
    }

    // 5. the chain itself is transparent: with RNNoise's strength forced to 0 (wet path only), tone levels survive
    //    resampling + the 10 ms analysis/synthesis (a high-pass at ~40 Hz is part of RNNoise)
    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        for (double f : { 100.0, 1000.0, 5000.0, 12000.0, 17000.0 })
        {
            Sig x ((size_t) (fs * 1.5)); for (size_t i = 0; i < x.size(); ++i) x[i] = (float) (0.1 * std::sin (2 * PI * f * (double) i / fs));
            auto y = runEngine (x, fs, 1.0f, 256, nullptr, 0.0f);
            const double ratio = db (rms (y, (size_t) fs, x.size()) / rms (x, (size_t) fs, x.size()));
            if (report) std::printf ("      %.0f Hz host, %.0f Hz tone, strength 0: %+.2f dB\n", fs, f, ratio);
            CHECK (std::abs (ratio) < (f > 15000.0 ? 1.5 : 0.3));
        }
    }

    // 6. linked stereo: both channels get the same gains, so a panned voice keeps its balance
    {
        const double fs = 48000.0;
        auto take = makeTake (fs, 220.0, 330.0, -12.0); Sig nz = whiteNoise (fs, 4.2, -45.0, 6);
        Sig L = take.clean, R = take.clean;
        for (size_t i = 0; i < L.size(); ++i) { L[i] = L[i] * 1.0f + nz[i]; R[i] = R[i] * 0.4f + nz[i] * 0.4f; }     // R is 8 dB quieter
        Sig oL, oR; runStereo (L, R, oL, oR, fs, 0.7f, 512);
        const int lat = NoiseEngine().getLatencySamples(); (void) lat;
        double balIn = db (rms (R, take.voiced[0].first, take.voiced[0].second) / rms (L, take.voiced[0].first, take.voiced[0].second));
        const int shift = 0; (void) shift;
        NoiseEngine probe; probe.prepare (fs, 2); const int d = probe.getLatencySamples();
        auto seg = [&] (const Sig& s, size_t a, size_t b) { return rms (s, a + (size_t) d, b + (size_t) d); };
        double balOut = db (seg (oR, take.voiced[0].first, take.voiced[0].second) / seg (oL, take.voiced[0].first, take.voiced[0].second));
        std::printf ("      voice balance R/L: input %+.2f dB, output %+.2f dB\n", balIn, balOut);
        CHECK (std::abs (balIn - balOut) < 0.5);
    }

    // 6a. stereo removes steady hiss about as well as mono (the linked path keeps RNNoise's full stage chain)
    {
        const double fs = 44100.0; const size_t n = (size_t) (fs * 3.0);
        Sig L = whiteNoise (fs, 3.0, -62.0, 41), R = whiteNoise (fs, 3.0, -62.0, 42);
        NoiseEngine m; m.prepare (fs, 1); Sig ym = L;
        for (size_t p = 0; p < n; p += 480) { int k = (int) std::min<size_t> (480, n - p); float* ch[1] = { ym.data() + p }; m.process (ch, 1, k, 1.0f); }
        Sig sl, sr; runStereo (L, R, sl, sr, fs, 1.0f, 480);
        const size_t a = (size_t) (2.0 * fs), b = n, d = (size_t) m.getLatencySamples();
        const double mono = db (rms (ym, a + d, b) / rms (L, a, b - d)), stereo = db (rms (sl, a + d, b) / rms (L, a, b - d));
        std::printf ("      steady hiss at -62 dBFS, 100 %%: mono %+.1f dB, stereo %+.1f dB\n", mono, stereo);
        CHECK (stereo < -30.0 && stereo < mono + 8.0);
    }

    // 6b. a transport restart (reset) keeps what the network has learned about the noise, so no leak at the start of playback
    {
        const double fs = 48000.0;
        Sig hiss = whiteNoise (fs, 3.0, -58.0, 31);
        NoiseEngine warm; warm.prepare (fs, 1);
        auto feed = [&] (NoiseEngine& e, const Sig& s) { Sig y = s; for (size_t p = 0; p < y.size(); p += 512) { int n = (int) std::min<size_t> (512, y.size() - p); float* ch[1] = { y.data() + p }; e.process (ch, 1, n, 1.0f); } return y; };
        feed (warm, hiss);                                          // let it adapt to this hiss
        warm.reset (true);                                          // host restarts playback
        Sig hiss2 = whiteNoise (fs, 0.5, -58.0, 32);
        auto yWarm = feed (warm, hiss2);
        NoiseEngine cold; cold.prepare (fs, 1);
        auto yCold = feed (cold, hiss2);
        const size_t d = (size_t) warm.getLatencySamples(), a = d + 2400, b = d + 19200;         // 0.05 - 0.4 s after the restart
        const double warmRed = db (rms (yWarm, a, b) / rms (hiss2, 2400, 19200)), coldRed = db (rms (yCold, a, b) / rms (hiss2, 2400, 19200));
        std::printf ("      first 0.4 s after a restart: kept network %+.1f dB, cold start %+.1f dB\n", warmRed, coldRed);
        CHECK (warmRed < -15.0 && warmRed < coldRed - 3.0);
        // and nothing stale leaks out: right after the restart the output is silent until the new audio arrives
        double leak = 0; for (size_t i = 0; i < 400; ++i) leak = std::max (leak, (double) std::abs (yWarm[i]));
        CHECK (leak < 1.0e-3);
    }

    // 7. noise reduction on synthetic sung material: does it reduce noise, and how much of the voice survives?
    struct NoiseKind { const char* name; std::function<Sig (double)> make; };
    const double levelDb = -58.0;
    const NoiseKind kinds[] = {
        { "hiss (white)",       [&] (double fs) { return whiteNoise (fs, 4.2, levelDb, 21); } },
        { "room tone (pink-ish)", [&] (double fs) { return pinkish (fs, 4.2, levelDb + 12, 22); } },
        { "fan hum + hiss",     [&] (double fs) { auto h = hum (fs, 4.2, levelDb + 6); auto w = whiteNoise (fs, 4.2, levelDb - 4, 23); for (size_t i = 0; i < h.size(); ++i) h[i] += w[i]; return h; } },
    };
    double reductionAt50 = 0, reductionAt100 = 0, reductionAt25 = 0, voiceAt50 = 0, voiceAt100 = 0;
    if (report) std::printf ("\n      amount | noise-only gaps: reduction dB | sung phrases: level change dB   (44.1 kHz host)\n");
    for (auto& k : kinds)
    {
        const double fs = 44100.0;
        auto take = makeTake (fs, 220.0, 330.0, -12.0);
        Sig noise = k.make (fs), x = take.clean; for (size_t i = 0; i < x.size(); ++i) x[i] += noise[i];
        NoiseEngine probe; probe.prepare (fs, 1); const size_t d = (size_t) probe.getLatencySamples();
        for (float amount : { 0.25f, 0.5f, 0.75f, 1.0f })
        {
            auto y = runEngine (x, fs, amount, 512);
            // gaps[0] is the very start of the file (the network has not yet heard any noise); the others are after a phrase
            double gapIn = 0, gapOut = 0; for (size_t gi = 1; gi < take.gaps.size(); ++gi) { auto& g = take.gaps[gi]; gapIn += std::pow (rms (x, g.first, g.second), 2); gapOut += std::pow (rms (y, g.first + d, g.second + d), 2); }
            { auto& g0 = take.gaps[0]; const double cold = 10 * std::log10 (std::pow (rms (y, g0.first + d, g0.second + d), 2) / std::pow (rms (x, g0.first, g0.second), 2)); if (report && amount == 1.0f) std::printf ("      %-22s first 0.3 s of the file (cold start), 100 %%: %+.1f dB\n", k.name, cold); }
            double vIn = 0, vOut = 0; for (auto& v : take.voiced) { vIn += std::pow (rms (x, v.first, v.second), 2); vOut += std::pow (rms (y, v.first + d, v.second + d), 2); }
            const double red = 10 * std::log10 (gapOut / gapIn), vch = 10 * std::log10 (vOut / vIn);
            if (report) std::printf ("      %-22s %3.0f %%   gaps %+6.1f dB   voice %+5.1f dB\n", k.name, amount * 100, red, vch);
            if (amount == 0.25f) reductionAt25 += red / 3;
            if (amount == 0.5f) { reductionAt50 += red / 3; voiceAt50 += vch / 3; }
            if (amount == 1.0f) { reductionAt100 += red / 3; voiceAt100 += vch / 3; }
        }
    }
    std::printf ("      average over the three noise types: gaps %+.1f / %+.1f / %+.1f dB at 25 / 50 / 100 %%;  voice %+.1f dB at 50 %%, %+.1f dB at 100 %%\n",
                 reductionAt25, reductionAt50, reductionAt100, voiceAt50, voiceAt100);
    CHECK (reductionAt50 < -6.0);                      // 50 % clearly reduces the noise between phrases
    CHECK (reductionAt100 < reductionAt50 - 3.0);      // and 100 % reduces more
    CHECK (reductionAt50 < reductionAt25);             // monotonic
    CHECK (voiceAt50 > -3.0);                          // the voice itself is not gutted at 50 %

    if (report)
    {
        std::printf ("\n      level dependence of white-noise reduction at 100 %% (48 kHz host, steady noise, 3-4 s):\n");
        for (double lvl : { -70.0, -60.0, -50.0, -40.0, -30.0 })
        {
            Sig x = whiteNoise (48000.0, 4.0, lvl, 5); auto y = runEngine (x, 48000.0, 1.0f, 512);
            std::printf ("        %+.0f dBFS: %+.1f dB\n", lvl, db (rms (y, 144000, 192000) / rms (x, 144000, 192000)));
        }
    }

    std::printf ("\n%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures;
}
