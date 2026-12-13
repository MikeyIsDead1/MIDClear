#pragma once
#include "Resampler.h"
#include <vector>
#include <array>
#include <memory>

struct DenoiseState;

namespace midclear
{
/** The whole processing chain, independent of any plugin API so it can be tested headless:

      host rate -> 48 kHz -> RNNoise (10 ms frames; stereo = both channels, linked) -> host rate  (+ delayed dry for the 0 % end)

    One control: amount 0..1.  0 = untouched, 1 = maximum reduction. */
class NoiseEngine
{
public:
    NoiseEngine();
    ~NoiseEngine();

    /** numChannels is 1 or 2. Allocates; call from prepareToPlay, not from the audio thread. */
    void prepare (double hostSampleRate, int numChannels);
    /** Clears all audio memory. keepNetwork = true (what a transport restart should do) keeps what the network
        has learned about the noise; false starts completely cold. Real-time safe. */
    void reset (bool keepNetwork = true);

    /** total delay the host has to compensate for, in host samples */
    int getLatencySamples() const { return latency; }
    int getUnderflowCount() const { return underflows; }

    /** in place, real-time safe (no allocation, no locks) */
    void process (float* const* channels, int numChannels, int numSamples, float amount);

    /** tests only: force RNNoise's strength (and a fully wet mix) regardless of the knob; negative = off */
    void setStrengthOverrideForTesting (float s) { strengthOverride = s; }

    // mapping of the knob onto RNNoise's strength (exposed for the tests)
    static float strengthForAmount (float amount);
    static float wetMixForAmount (float amount);

    static constexpr int kFrame = 480;           // RNNoise frame (10 ms at 48 kHz)
    static constexpr int kChunk = 2048;          // host samples handled per internal iteration

private:
    void processChunk (float* const* channels, int n, float amount);
    void runFrames (float strength);
    void destroyStates();

    int numCh = 0;
    double hostRate = 48000.0;
    bool resampling = false;
    int latency = 0;
    int underflows = 0;

    std::array<RationalResampler, 2> down, up;
    std::array<DenoiseState*, 3> states { nullptr, nullptr, nullptr };    // mono: [0]; stereo: [0] = left, [1] = right

    // 48 kHz side (float, int16 range inside RNNoise)
    std::array<std::vector<float>, 2> tmp48, in48, out48;
    std::array<int, 2> in48Count { 0, 0 }, out48Count { 0, 0 };
    // host side
    std::array<std::vector<float>, 2> hostOut, tmpHost, dryRing;
    std::array<int, 2> hostOutCount { 0, 0 };
    int dryPos = 0, dryLen = 1;

    float strengthOverride = -1.0f;
    bool primed = false;
    float strengthSmoothed = 0.0f;
    float mixSmoothed = 0.0f;
    float frameIn[2][kFrame], frameOut[2][kFrame];
    int prefill = 0;
};
} // namespace midclear
