#include "NoiseEngine.h"
#include "rnnoise.h"
#include <mutex>
#include <cstring>

namespace midclear
{
namespace
{
std::mutex stateMutex;

// RNNoise builds some global tables lazily on first use. Do that once, up front, on the calling (non-audio) thread.
void warmUpRnnoise()
{
    static std::once_flag once;
    std::call_once (once, []
    {
        DenoiseState* s = rnnoise_create (nullptr);
        float in[NoiseEngine::kFrame] = {}, out[NoiseEngine::kFrame];
        rnnoise_process_frame (s, out, in);
        rnnoise_destroy (s);
    });
}
} // namespace

NoiseEngine::NoiseEngine() {}
NoiseEngine::~NoiseEngine() { destroyStates(); }

void NoiseEngine::destroyStates()
{
    for (auto& s : states) if (s != nullptr) { rnnoise_destroy (s); s = nullptr; }
}

// The knob: 0 % = nothing. Strength scales RNNoise's attenuation (in dB): 66 % ~ stock RNNoise, 100 % = 1.5x harder.
float NoiseEngine::strengthForAmount (float a) { return 1.5f * std::min (1.0f, std::max (0.0f, a)); }

// below 5 % the output fades to the (delayed) untouched signal, so 0 % is exactly the input
float NoiseEngine::wetMixForAmount (float a) { return std::min (1.0f, std::max (0.0f, a / 0.05f)); }

void NoiseEngine::prepare (double sampleRate, int numChannels)
{
    std::lock_guard<std::mutex> lock (stateMutex);
    warmUpRnnoise();
    destroyStates();

    numCh = std::min (2, std::max (1, numChannels));
    hostRate = sampleRate;
    const int host = (int) std::lround (sampleRate);
    resampling = host != 48000;

    const int n48max = (int) std::ceil ((double) kChunk * 48000.0 / (double) host) + 4;
    const int in48Cap = n48max + 2 * kFrame;
    const int up_maxIn = in48Cap;

    for (int c = 0; c < numCh; ++c)
    {
        if (resampling)
        {
            down[(size_t) c].configure (host, 48000, kChunk);
            up[(size_t) c].configure (48000, host, up_maxIn);
        }
        tmp48[(size_t) c].assign ((size_t) in48Cap, 0.0f);
        in48[(size_t) c].assign ((size_t) in48Cap, 0.0f);
        out48[(size_t) c].assign ((size_t) in48Cap, 0.0f);
        tmpHost[(size_t) c].assign ((size_t) (up_maxIn * std::max(1, host / 48000 + 1) + 64), 0.0f);
    }

    // latency: RNNoise answers one frame late; plus both resamplers; plus a safety FIFO so output is never short
    const double frameDelayHost = (double) kFrame * (double) host / 48000.0;
    const double resDelayHost = resampling ? down[0].delayInputSamples() + up[0].delayOutputSamples() : 0.0;
    prefill = (int) std::ceil (frameDelayHost) + 4;
    latency = (int) std::lround ((double) prefill + frameDelayHost + resDelayHost);

    const int hostCap = prefill + 4 * (up_maxIn * std::max (1, host / 48000 + 1)) + 256;
    for (int c = 0; c < numCh; ++c)
    {
        hostOut[(size_t) c].assign ((size_t) hostCap, 0.0f);
        dryLen = latency + 1;
        dryRing[(size_t) c].assign ((size_t) dryLen, 0.0f);
    }

    const int numStates = numCh;
    for (int s = 0; s < numStates; ++s) states[(size_t) s] = rnnoise_create (nullptr);

    reset (false);
}

void NoiseEngine::reset (bool keepNetwork)
{
    for (int c = 0; c < numCh; ++c)
    {
        down[(size_t) c].reset();
        up[(size_t) c].reset();
        in48Count[(size_t) c] = out48Count[(size_t) c] = 0;
        std::fill (dryRing[(size_t) c].begin(), dryRing[(size_t) c].end(), 0.0f);
        std::fill (hostOut[(size_t) c].begin(), hostOut[(size_t) c].end(), 0.0f);
        hostOutCount[(size_t) c] = prefill;               // pre-filled with silence = the safety FIFO
    }
    dryPos = 0;
    underflows = 0;
    strengthSmoothed = 0.0f;
    mixSmoothed = 0.0f;
    primed = false;
    for (auto* s : states) if (s != nullptr) rnnoise_reset (s, keepNetwork ? 1 : 0);      // no allocation
}

void NoiseEngine::runFrames (float strength)
{
    const float toInt = 32768.0f, toFloat = 1.0f / 32768.0f;
    while (in48Count[0] >= kFrame)
    {
        for (int c = 0; c < numCh; ++c)
            for (int i = 0; i < kFrame; ++i) frameIn[c][i] = in48[(size_t) c][(size_t) i] * toInt;

        if (numCh == 1)
            rnnoise_process_frame_ex (states[0], frameOut[0], frameIn[0], strength);
        else
            rnnoise_process_stereo (states[0], states[1], frameOut[0], frameOut[1], frameIn[0], frameIn[1], strength);

        for (int c = 0; c < numCh; ++c)
        {
            auto& o = out48[(size_t) c];
            for (int i = 0; i < kFrame; ++i) o[(size_t) (out48Count[(size_t) c] + i)] = frameOut[c][i] * toFloat;
            out48Count[(size_t) c] += kFrame;

            auto& in = in48[(size_t) c];
            std::memmove (in.data(), in.data() + kFrame, sizeof (float) * (size_t) (in48Count[(size_t) c] - kFrame));
            in48Count[(size_t) c] -= kFrame;
        }
    }
}

void NoiseEngine::processChunk (float* const* channels, int n, float amount)
{
    // the strength used for the frames completed in this chunk (smoothed so turning the knob never steps)
    if (strengthOverride >= 0.0f) amount = 1.0f;
    const float target = strengthOverride >= 0.0f ? strengthOverride : strengthForAmount (amount);
    if (! primed) { strengthSmoothed = target; mixSmoothed = wetMixForAmount (amount); primed = true; }   // no fade-in at start
    strengthSmoothed += (target - strengthSmoothed) * 0.35f;

    // 1. to 48 kHz
    int n48 = n;
    for (int c = 0; c < numCh; ++c)
    {
        if (resampling) n48 = down[(size_t) c].process (channels[c], n, tmp48[(size_t) c].data());
        else            std::memcpy (tmp48[(size_t) c].data(), channels[c], sizeof (float) * (size_t) n);
        std::memcpy (in48[(size_t) c].data() + in48Count[(size_t) c], tmp48[(size_t) c].data(), sizeof (float) * (size_t) n48);
        in48Count[(size_t) c] += n48;
    }

    // 2. RNNoise
    runFrames (strengthSmoothed);

    // 3. back to the host rate, into the output FIFO
    for (int c = 0; c < numCh; ++c)
    {
        const int have = out48Count[(size_t) c];
        if (have > 0)
        {
            int produced = have;
            float* dst = hostOut[(size_t) c].data() + hostOutCount[(size_t) c];
            if (resampling) produced = up[(size_t) c].process (out48[(size_t) c].data(), have, dst);
            else            std::memcpy (dst, out48[(size_t) c].data(), sizeof (float) * (size_t) have);
            hostOutCount[(size_t) c] += produced;
            out48Count[(size_t) c] = 0;
        }
    }

    // 4. pop n samples, blend with the delayed dry signal, write back
    const float mixTarget = wetMixForAmount (amount);
    for (int c = 0; c < numCh; ++c)
    {
        float* io = channels[c];
        auto& fifo = hostOut[(size_t) c];
        auto& ring = dryRing[(size_t) c];
        const int avail = hostOutCount[(size_t) c];
        const int take = std::min (avail, n);
        if (take < n && c == 0) ++underflows;               // should never happen (see prefill)

        float mix = mixSmoothed;
        const float step = (mixTarget - mixSmoothed) / (float) n;
        int pos = dryPos;
        for (int i = 0; i < n; ++i)
        {
            const float dry = io[i];
            ring[(size_t) pos] = dry;
            if (++pos >= dryLen) pos = 0;
            const float dryDelayed = ring[(size_t) pos];       // written dryLen-1 = latency samples ago
            const float wet = i < take ? fifo[(size_t) i] : 0.0f;
            mix += step;
            io[i] = dryDelayed + (wet - dryDelayed) * mix;
        }
        if (c == numCh - 1) { mixSmoothed = mixTarget; dryPos = pos; }

        std::memmove (fifo.data(), fifo.data() + take, sizeof (float) * (size_t) (avail - take));
        hostOutCount[(size_t) c] = avail - take;
    }
}

void NoiseEngine::process (float* const* channels, int numChannels, int numSamples, float amount)
{
    const int nc = std::min (numChannels, numCh);
    if (nc <= 0 || states[0] == nullptr) return;

    float* ptrs[2] = { channels[0], nc > 1 ? channels[1] : nullptr };
    int done = 0;
    while (done < numSamples)
    {
        const int n = std::min (kChunk, numSamples - done);
        processChunk (ptrs, n, amount);
        ptrs[0] += n;
        if (ptrs[1] != nullptr) ptrs[1] += n;
        done += n;
    }
}
} // namespace midclear
