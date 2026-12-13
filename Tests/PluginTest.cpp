// Headless test of the plugin shell: layouts, parameter, latency, processing, state, editor.
#include "PluginProcessor.h"
#include <cstdio>

static int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::printf ("FAIL  %s  (line %d)\n", #cond, __LINE__); ++failures; } else std::printf ("ok    %s\n", #cond); } while (0)

static float getAmount (MIDClearProcessor& p) { auto* a = p.apvts.getParameter ("amount"); return a->convertFrom0to1 (a->getValue()); }
static void setAmount (MIDClearProcessor& p, float v) { auto* a = p.apvts.getParameter ("amount"); a->setValueNotifyingHost (a->convertTo0to1 (v)); }

static juce::AudioBuffer<float> noiseTake (int channels, int n, float amp, int seed)
{
    juce::Random r (seed); juce::AudioBuffer<float> b (channels, n);
    for (int c = 0; c < channels; ++c) for (int i = 0; i < n; ++i) b.setSample (c, i, (r.nextFloat() * 2.0f - 1.0f) * amp);
    return b;
}
static double rms (const juce::AudioBuffer<float>& b, int ch, int from, int to)
{
    double s = 0; for (int i = from; i < to; ++i) s += (double) b.getSample (ch, i) * b.getSample (ch, i);
    return std::sqrt (s / (to - from));
}

int main()
{
    juce::ScopedJuceInitialiser_GUI init;

    // 1. default is 50 %, one parameter only
    {
        MIDClearProcessor p;
        CHECK (std::abs (getAmount (p) - 50.0f) < 0.01f);
        CHECK (p.getParameters().size() == 1);
        CHECK (p.getName() == "MIDClear");
    }

    // 2. stereo and mono layouts, latency reported to the host
    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        MIDClearProcessor p; p.setRateAndBufferSizeDetails (fs, 512); p.prepareToPlay (fs, 512);
        CHECK (p.getLatencySamples() > 0 && p.getLatencySamples() == p.getEngineLatency());
        std::printf ("      %.0f Hz: latency %d samples (%.1f ms)\n", fs, p.getLatencySamples(), 1000.0 * p.getLatencySamples() / fs);
    }
    {
        MIDClearProcessor m;
        juce::AudioProcessor::BusesLayout lay; lay.inputBuses.add (juce::AudioChannelSet::mono()); lay.outputBuses.add (juce::AudioChannelSet::mono());
        CHECK (m.setBusesLayout (lay));
        juce::AudioProcessor::BusesLayout bad; bad.inputBuses.add (juce::AudioChannelSet::stereo()); bad.outputBuses.add (juce::AudioChannelSet::mono());
        CHECK (! m.checkBusesLayoutSupported (bad));
    }

    // 3. 0 % leaves the signal alone (delayed by the reported latency); 100 % reduces steady noise
    for (int channels : { 1, 2 })
    {
        MIDClearProcessor p;
        if (channels == 1) { juce::AudioProcessor::BusesLayout lay; lay.inputBuses.add (juce::AudioChannelSet::mono()); lay.outputBuses.add (juce::AudioChannelSet::mono()); p.setBusesLayout (lay); }
        const double fs = 44100.0; p.setRateAndBufferSizeDetails (fs, 480); p.prepareToPlay (fs, 480);
        const int n = (int) (fs * 3.0), lat = p.getLatencySamples();
        auto in = noiseTake (channels, n, 0.0008f, 5);            // about -62 dBFS hiss
        auto work = in;
        setAmount (p, 0.0f);
        juce::MidiBuffer midi;
        for (int pos = 0; pos < n; pos += 480)
        {
            const int len = juce::jmin (480, n - pos);
            juce::AudioBuffer<float> blk (work.getArrayOfWritePointers(), channels, pos, len);
            p.processBlock (blk, midi);
        }
        double maxDiff = 0; for (int i = lat + 10; i < n; ++i) maxDiff = juce::jmax (maxDiff, (double) std::abs (work.getSample (0, i) - in.getSample (0, i - lat)));
        CHECK (maxDiff < 1.0e-6);

        MIDClearProcessor q; if (channels == 1) { juce::AudioProcessor::BusesLayout lay; lay.inputBuses.add (juce::AudioChannelSet::mono()); lay.outputBuses.add (juce::AudioChannelSet::mono()); q.setBusesLayout (lay); }
        q.setRateAndBufferSizeDetails (fs, 480); q.prepareToPlay (fs, 480); setAmount (q, 100.0f);
        auto w2 = in;
        for (int pos = 0; pos < n; pos += 480)
        {
            const int len = juce::jmin (480, n - pos);
            juce::AudioBuffer<float> blk (w2.getArrayOfWritePointers(), channels, pos, len);
            q.processBlock (blk, midi);
        }
        const double red = 20.0 * std::log10 (rms (w2, 0, (int) (2.0 * fs) + lat, (int) (3.0 * fs)) / rms (in, 0, (int) (2.0 * fs), (int) (3.0 * fs)));
        std::printf ("      %d channel(s): steady hiss at 100 %% reduced by %.1f dB\n", channels, -red);
        CHECK (red < -30.0);
    }

    // 4. state round trip
    {
        MIDClearProcessor a; setAmount (a, 73.0f);
        juce::MemoryBlock st; a.getStateInformation (st);
        MIDClearProcessor b; b.setStateInformation (st.getData(), (int) st.getSize());
        CHECK (std::abs (getAmount (b) - 73.0f) < 0.11f);
    }

    // 5. reset() mid-stream is safe and doesn't allocate-crash; extreme block sizes
    {
        MIDClearProcessor p; const double fs = 48000.0; p.setRateAndBufferSizeDetails (fs, 8192); p.prepareToPlay (fs, 8192);
        juce::MidiBuffer midi; bool ok = true;
        for (int blk : { 1, 7, 480, 8192, 3, 65536 })
        {
            auto b = noiseTake (2, blk, 0.01f, blk);
            p.processBlock (b, midi); p.reset();
            for (int i = 0; i < blk; ++i) if (! std::isfinite (b.getSample (0, i))) ok = false;
        }
        CHECK (ok);
    }

    // 6. editor constructs (+ optional snapshot)
    {
        MIDClearProcessor p;
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        CHECK (ed != nullptr && ed->getWidth() == 380 && ed->getHeight() == 440);
        if (auto* path = std::getenv ("MIDCLEAR_SNAPSHOT"))
        {
            setAmount (p, 64.0f);
            for (int i = 0; i < 4; ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil (40);
            auto img = ed->createComponentSnapshot (ed->getLocalBounds());
            juce::File out (path); out.deleteFile();
            juce::PNGImageFormat png; juce::FileOutputStream os (out); png.writeImageToStream (img, os);
        }
    }

    std::printf ("\n%s (%d failures)\n", failures == 0 ? "ALL PASSED" : "FAILED", failures);
    return failures;
}
