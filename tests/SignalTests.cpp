#include "CaptureTest.h"
#include "apo/CaptureHost.h"
#include "TestSupport.h"
#include "audio/AudioEngine.h"
#include "effects/PlainEffect.h"

#include <cmath>
#include <numbers>
#include <thread>

namespace
{

constexpr auto rateHz = 48000.0;

/** A processor that counts its calls and adds a tail, without any plugin format involved. */
class CountingProcessor final : public PlainEffect
{
public:
    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        ++calls;
        busy = true;

        if (blockMs > 0)
            juce::Thread::sleep (blockMs);

        buffer.applyGain (gain);

        if (producesNan)
            buffer.setSample (0, 0, std::numeric_limits<float>::quiet_NaN());

        busy = false;
    }

    std::atomic<int> calls { 0 };
    std::atomic<bool> busy { false };
    std::atomic<int> blockMs { 0 };
    float gain = 1.0f;
    bool producesNan = false;
};

struct BridgeRun
{
    std::vector<float> output;
    ClockBridge::Stats stats;
};

/** Simulates two devices with their own clocks, without waiting in real time. The microphone
    delivers packets, which become writer blocks the way AudioEngine does it. */
BridgeRun simulateBridge (double seconds, double readerRateHz, double writerDriftPpm, int writerBlock, int readerBlock,
                          double frequencyHz, double jitterSeconds = 0.0, int packetFrames = 0)
{
    const auto packet = packetFrames > 0 ? packetFrames : writerBlock;
    ClockBridge bridge;
    bridge.prepare (rateHz, readerRateHz, largestBurst (packet, writerBlock), readerBlock);
    const auto writerPeriod = packet / (rateHz * (1.0 + writerDriftPpm * 1.0e-6));
    const auto readerPeriod = readerBlock / readerRateHz;
    juce::AudioBuffer<float> in (2, writerBlock), out (2, readerBlock);
    juce::Random random (42);
    BridgeRun run;
    std::int64_t frame = 0;
    std::int64_t writes = 0, reads = 0;
    auto collected = 0;

    for (;;)
    {
        const auto writeTime = writes * writerPeriod + random.nextDouble() * jitterSeconds;
        const auto readTime = 0.003 + reads * readerPeriod + random.nextDouble() * jitterSeconds;

        if (juce::jmin (writeTime, readTime) > seconds)
            break;

        if (writeTime <= readTime)
        {
            for (int left = packet; left > 0; ++frame)
            {
                const auto phase = std::fmod (static_cast<double> (frame) * frequencyHz / rateHz, 1.0);
                const auto value = static_cast<float> (0.5 * std::sin (2.0 * std::numbers::pi * phase));
                in.setSample (0, collected, value);
                in.setSample (1, collected, value);
                --left;

                if (++collected == writerBlock)
                {
                    bridge.push (in.getArrayOfReadPointers(), writerBlock, writeTime - left / rateHz);
                    collected = 0;
                }
            }

            ++writes;
        }
        else
        {
            bridge.pull (out.getArrayOfWritePointers(), readerBlock, readTime);
            run.output.insert (run.output.end(), out.getReadPointer (1), out.getReadPointer (1) + readerBlock);
            ++reads;
        }
    }

    run.stats = bridge.stats();
    return run;
}

/** The level of everything except the best-fitting sine near the given frequency, in dB relative to it. */
double residualDb (const std::vector<float>& signal, size_t start, size_t length, double cyclesPerFrame)
{
    auto best = 1.0e9;
    auto level = 1.0;

    for (int step = -60; step <= 60; ++step)
    {
        const auto w = 2.0 * std::numbers::pi * cyclesPerFrame * (1.0 + step * 5.0e-6);
        auto ss = 0.0, cc = 0.0, sc = 0.0, sy = 0.0, cy = 0.0, yy = 0.0;

        for (size_t i = 0; i < length; ++i)
        {
            const auto y = static_cast<double> (signal[start + i]);
            const auto s = std::sin (w * static_cast<double> (i));
            const auto c = std::cos (w * static_cast<double> (i));
            ss += s * s; cc += c * c; sc += s * c; sy += s * y; cy += c * y; yy += y * y;
        }

        const auto determinant = ss * cc - sc * sc;
        const auto a = (sy * cc - cy * sc) / determinant;
        const auto b = (cy * ss - sy * sc) / determinant;
        const auto residual = yy - a * sy - b * cy;

        if (residual < best)
        {
            best = residual;
            level = yy;
        }
    }

    return 10.0 * std::log10 (juce::jmax (best, 1.0e-30) / level);
}

class SignalTests final : public juce::UnitTest
{
public:
    SignalTests() : UnitTest ("Signal path", "Signal") {}

    void runTest() override
    {
        testTransparency();
        testBridge();
        testFeed();
        testBypass();
        testListening();
        testEditing();
        testProgressiveChain();
        testVoiceSpeed();
        testCaptureHost();
        testBufferSizes();
    }

private:
    void testTransparency()
    {
        beginTest ("An empty chain passes an impulse unchanged");
        SignalPath path;
        path.prepare (rateHz, 480);
        juce::AudioBuffer<float> buffer (2, 480);

        for (int i = 0; i < 4; ++i)
        {
            buffer.clear();
            path.process (buffer);
        }

        buffer.clear();
        buffer.setSample (0, 100, 1.0f);
        path.process (buffer);

        for (int frame = 0; frame < 480; ++frame)
            expectEquals (buffer.getSample (0, frame), frame == 100 ? 1.0f : 0.0f);

        beginTest ("A plugin that produces NaN is silenced and counted");
        CountingProcessor broken;
        broken.producesNan = true;
        { SignalPath::ScopedEdit edit (path, [] { return false; }); path.chainForEditing().setEffects ({ &broken }); }
        path.process (buffer);
        expectEquals (buffer.getMagnitude (0, 480), 0.0f);
        expectEquals (path.invalidBlocks(), 1);
        path.resetInvalidBlocks();
        expectEquals (path.invalidBlocks(), 0);
    }

    void testBridge()
    {
        beginTest ("Equal clocks: no dropouts, transparent, constant latency");
        {
            const auto run = simulateBridge (20.0, 48000.0, 0.0, 480, 480, 1000.0);
            expectEquals (run.stats.underruns + run.stats.overruns, 0);
            expectLessThan (residualDb (run.output, 48000 * 10, 24000, 1000.0 / 48000.0), -90.0);
            expectLessThan (std::abs (run.stats.correctionPpm), 20.0);
            logMessage ("  latency " + juce::String (run.stats.latencySeconds * 1000.0, 2) + " ms, residual "
                        + juce::String (residualDb (run.output, 48000 * 10, 24000, 1000.0 / 48000.0), 1) + " dB");
        }

        beginTest ("Clock drift is corrected without dropouts or growing latency");
        for (const auto drift : { -300.0, -50.0, 50.0, 300.0 })
        {
            const auto jittery = simulateBridge (200.0, 48000.0, drift, 480, 480, 1000.0, 0.001);
            expectEquals (jittery.stats.underruns + jittery.stats.overruns, 0, "with 1 ms of jitter");
            const auto run = simulateBridge (200.0, 48000.0, drift, 480, 480, 1000.0);
            const auto cycles = 1000.0 / 48000.0 * (1.0 + drift * 1.0e-6);
            const auto residual = residualDb (run.output, run.output.size() - 30000, 4800, cycles);
            expectEquals (run.stats.underruns + run.stats.overruns, 0, juce::String (drift));
            expectWithinAbsoluteError (run.stats.correctionPpm, drift, 5.0);
            expectLessThan (run.stats.latencySeconds, 0.026);
            expectLessThan (residual, -85.0);
            logMessage ("  drift " + juce::String (drift, 0) + " ppm: correction " + juce::String (run.stats.correctionPpm, 1)
                        + " ppm, latency " + juce::String (run.stats.latencySeconds * 1000.0, 2) + " ms, residual "
                        + juce::String (residual, 1) + " dB");
        }

        beginTest ("Different block sizes and a 44.1 kHz monitor");
        for (const auto& [readerRate, writerBlock, readerBlock] :
             { std::tuple (48000.0, 960, 480), std::tuple (48000.0, 128, 480), std::tuple (44100.0, 480, 441) })
        {
            const auto run = simulateBridge (100.0, readerRate, 80.0, writerBlock, readerBlock, 1000.0);
            expectEquals (run.stats.underruns + run.stats.overruns, 0);
            const auto cycles = 1000.0 / readerRate * (1.0 + 80.0e-6);
            expectLessThan (residualDb (run.output, run.output.size() - 30000, 4800, cycles), -85.0);
        }

        beginTest ("Every buffer size runs steadily on packets of 10 ms");
        for (const auto size : bufferSizesFor ({ 48000.0, 2, 480, 480, 480, 480 }))
        {
            const auto run = simulateBridge (8.0, 48000.0, 80.0, size, 480, 1000.0, 0.001, 480);
            const auto expected = (largestBurst (480, size) + 480) / 48000.0;
            expectEquals (run.stats.underruns + run.stats.overruns, 0, juce::String (size));
            expectLessThan (run.stats.latencySeconds, expected + 0.006, juce::String (size));
        }

        beginTest ("A stalled reader loses audio but the latency returns to normal");
        {
            ClockBridge bridge;
            bridge.prepare (rateHz, rateHz, 480, 480);
            juce::AudioBuffer<float> buffer (2, 480);
            buffer.clear();

            for (int i = 0; i < 200; ++i)
            {
                bridge.push (buffer.getArrayOfReadPointers(), 480, i * 0.01);

                if (i < 50 || i > 100)
                    bridge.pull (buffer.getArrayOfWritePointers(), 480, i * 0.01 + 0.002);
            }

            expect (bridge.stats().overruns > 0);
            expectEquals (bridge.stats().underruns, 0);
            expectLessThan (bridge.stats().latencySeconds, 0.030);
            const auto latency = bridge.stats().latencySeconds;
            bridge.resetDropouts();
            expectEquals (bridge.stats().overruns + bridge.stats().underruns, 0);
            expect (bridge.stats().latencySeconds == latency);
        }
    }

    void testFeed()
    {
        beginTest ("Mute silences what is already queued; the level only affects its own output");
        OutputFeed main, monitor;
        main.prepare (rateHz, 480, { rateHz, 2, 480, 480, ChannelChoice::both });
        monitor.prepare (rateHz, 480, { rateHz, 1, 480, 480, ChannelChoice::both });
        monitor.setLevel (0.125f);
        juce::AudioBuffer<float> voice (2, 480);
        std::vector<float> mainOut (960), monitorOut (480);
        auto time = 0.0;
        const auto step = [&] (bool push)
        {
            for (int channel = 0; channel < 2; ++channel)
                juce::FloatVectorOperations::fill (voice.getWritePointer (channel), 0.5f, 480);

            if (push)
            {
                main.push (voice, time);
                monitor.push (voice, time);
            }

            main.render (mainOut.data(), 480, time + 0.002);
            monitor.render (monitorOut.data(), 480, time + 0.002);
            time += 0.01;
        };

        for (int i = 0; i < 20; ++i)
            step (true);

        expectWithinAbsoluteError (mainOut[900], 0.5f, 1.0e-3f);
        expectWithinAbsoluteError (monitorOut[450], 0.0625f, 1.0e-3f, "folding must not double the level");

        main.setMuted (true);
        monitor.setMuted (true);
        step (true);
        step (true);
        step (true); // the ramp has ended

        expectEquals (juce::FloatVectorOperations::findMaximum (mainOut.data(), 960), 0.0f);
        expectEquals (juce::FloatVectorOperations::findMaximum (monitorOut.data(), 480), 0.0f);

        beginTest ("Direct monitoring copies mono, stereo and silent Windows packets into the headphone feed");
        MonitorInput input (monitor);
        input.prepare (960);
        monitor.setMuted (false);
        monitor.prepare (rateHz, 480, { rateHz, 2, 480, 480, ChannelChoice::both });
        std::vector<float> mic (960, 0.5f), phones (960);
        const auto listen = [&] (const float* samples, int channels)
        {
            for (int i = 0; i < 20; ++i)
            {
                input.captured (samples, 480, channels, false, time);
                monitor.render (phones.data(), 480, time + 0.002);
                time += 0.01;
            }
        };
        listen (mic.data(), 1);
        expectWithinAbsoluteError (phones[900], 0.0625f, 1.0e-3f);
        expectEquals (phones[901], phones[900]);
        for (size_t i = 1; i < mic.size(); i += 2)
            mic[i] = -0.5f;
        listen (mic.data(), 2);
        expectWithinAbsoluteError (phones[901], -0.0625f, 1.0e-3f);
        listen (nullptr, 2);
        expectEquals (juce::FloatVectorOperations::findMaximum (phones.data(), 960), 0.0f);
    }

    void testBypass()
    {
        beginTest ("A bypassed effect leaves the sine untouched, an active one changes it");
        CountingProcessor half, loud;
        half.gain = 0.5f;
        loud.gain = 4.0f;
        SignalPath path;
        path.prepare (rateHz, 480);
        juce::AudioBuffer<float> sine (2, 480), buffer (2, 480);
        std::int64_t frame = 0;

        // Returns the largest difference from the sine times the expected gain.
        const auto run = [&] (std::vector<juce::AudioProcessor*> active, float expectedGain)
        {
            { SignalPath::ScopedEdit edit (path, [] { return false; }); path.chainForEditing().setEffects (std::move (active)); }
            auto difference = 0.0f;

            for (int block = 0; block < 20; ++block)
            {
                for (int i = 0; i < 480; ++i, ++frame)
                    for (int channel = 0; channel < 2; ++channel)
                        sine.setSample (channel, i, static_cast<float> (0.2 * std::sin (2.0 * std::numbers::pi * 997.0 * static_cast<double> (frame) / rateHz)));

                buffer.makeCopyOf (sine);
                path.process (buffer);

                if (block >= 4) // the fade after an edit has ended
                    for (int i = 0; i < 480; ++i)
                        for (int channel = 0; channel < 2; ++channel)
                            difference = juce::jmax (difference, std::abs (buffer.getSample (channel, i) - expectedGain * sine.getSample (channel, i)));
            }

            return difference;
        };

        expectLessThan (run ({ &half, &loud }, 2.0f), 1.0e-6f);
        const auto callsOfLoud = loud.calls.load();
        expectLessThan (run ({ &half }, 0.5f), 1.0e-6f);
        expectEquals (loud.calls.load(), callsOfLoud, "a bypassed effect costs nothing");
        expectEquals (run ({}, 1.0f), 0.0f, "bypassing everything is exact");
    }

    void testListening()
    {
        beginTest ("Listening does not change the main output or the number of plugin calls");
        // The same steps as AudioEngine::processBlock(), with simulated clocks instead of devices.
        const auto run = [] (bool listens, int& calls)
        {
            CountingProcessor effect;
            SignalPath path;
            path.prepare (rateHz, 480);
            { SignalPath::ScopedEdit edit (path, [] { return false; }); path.chainForEditing().setEffects ({ &effect }); }
            OutputFeed main, monitor;
            main.prepare (rateHz, 480, { rateHz, 2, 480, 480, ChannelChoice::both });
            monitor.prepare (rateHz, 480, { 44100.0, 2, 441, 441, ChannelChoice::both });
            juce::AudioBuffer<float> buffer (2, 480);
            std::vector<float> block (960), headphones (882), output;

            for (int i = 0; i < 400; ++i)
            {
                for (int frame = 0; frame < 480; ++frame)
                    for (int channel = 0; channel < 2; ++channel)
                        buffer.setSample (channel, frame, static_cast<float> (0.3 * std::sin (0.05 * (i * 480 + frame))));

                const auto now = i * 0.01;
                path.process (buffer);
                main.push (buffer, now);

                if (listens && i >= 100 && i < 300)
                {
                    monitor.push (buffer, now);

                    if (i < 200) // then the headphones stall
                        monitor.render (headphones.data(), 441, now + 0.004);
                }

                main.render (block.data(), 480, now + 0.002);
                output.insert (output.end(), block.begin(), block.end());
            }

            calls = effect.calls;
            return output;
        };

        int callsAlone = 0, callsListening = 0;
        const auto alone = run (false, callsAlone);
        const auto listening = run (true, callsListening);
        expect (alone == listening, "identical samples");
        expectEquals (callsListening, callsAlone);
        expectEquals (callsAlone, 400);
        expect (juce::FloatVectorOperations::findMaximum (alone.data() + 96000, 9600) > 0.29f, "there is a signal to compare");
    }

    void testEditing()
    {
        beginTest ("The chain is never edited while the audio thread uses it");
        SignalPath path;
        path.prepare (rateHz, 480);
        CountingProcessor a, b;
        std::atomic<bool> running { true };
        std::atomic<int> leaks { 0 };

        std::thread audio ([&]
        {
            juce::AudioBuffer<float> buffer (2, 480);

            while (running)
            {
                for (int channel = 0; channel < 2; ++channel)
                    juce::FloatVectorOperations::fill (buffer.getWritePointer (channel), 1.0f, 480);

                path.process (buffer);
                juce::Thread::yield();
            }
        });

        auto safe = true;

        for (int i = 0; i < 500; ++i)
        {
            const SignalPath::ScopedEdit edit (path, [] { return true; });
            safe = safe && edit.isSafe();

            if (a.busy || b.busy)
                ++leaks;

            path.chainForEditing().setEffects (i % 2 == 0 ? std::vector<juce::AudioProcessor*> { &a, &b }
                                                          : std::vector<juce::AudioProcessor*> { &b });
        }

        running = false;
        audio.join();
        expect (safe);
        expectEquals (leaks.load(), 0);

        beginTest ("A plugin that hangs refuses the edit and the chain survives");
        {
            CountingProcessor stuck;
            stuck.blockMs = 2600;
            SignalPath hanging;
            hanging.prepare (rateHz, 480);
            { SignalPath::ScopedEdit setup (hanging, [] { return false; }); hanging.chainForEditing().setEffects ({ &stuck }); }
            std::atomic<bool> isRunning { true };
            std::thread device ([&]
            {
                juce::AudioBuffer<float> block (2, 480);
                block.clear();
                hanging.process (block);
                stuck.blockMs = 0;

                while (isRunning)
                {
                    hanging.process (block);
                    juce::Thread::sleep (1);
                }
            });

            while (! stuck.busy)
                juce::Thread::yield();

            { const SignalPath::ScopedEdit edit (hanging, [] { return true; }); expect (! edit.isSafe()); }
            { const SignalPath::ScopedEdit edit (hanging, [] { return true; }); expect (edit.isSafe(), "it works again once the plugin returns"); }
            isRunning = false;
            device.join();
        }

        beginTest ("An edit fades to silence instead of leaking the raw microphone");
        juce::AudioBuffer<float> buffer (2, 480);
        SignalPath quiet;
        quiet.prepare (rateHz, 480);
        const auto fill = [&] { for (int c = 0; c < 2; ++c) juce::FloatVectorOperations::fill (buffer.getWritePointer (c), 1.0f, 480); };
        for (int i = 0; i < 3; ++i) { fill(); quiet.process (buffer); }
        {
            const SignalPath::ScopedEdit edit (quiet, [&] { fill(); quiet.process (buffer); return true; });
            expect (edit.isSafe());
            fill();
            quiet.process (buffer);
            expectEquals (buffer.getMagnitude (0, 480), 0.0f);
        }
        fill();
        quiet.process (buffer);
        expectLessThan (buffer.getSample (0, 0), 0.05f);
        expectEquals (buffer.getSample (0, 479), 1.0f);
    }

    void testVoiceSpeed()
    {
        beginTest ("Voice speed stretches only speech, preserves stereo and runs out of delay in a pause");
        VoiceSpeed voice;
        voice.prepare (rateHz);
        juce::AudioBuffer<float> block (2, 480);
        int frame = 0;
        bool stereo = true;
        const auto feed = [&] (int packets, float level)
        {
            std::vector<float> out;
            for (int n = 0; n < packets; ++n)
            {
                for (int i = 0; i < 480; ++i, ++frame)
                {
                    const auto value = level * static_cast<float> (std::sin (frame * (2 * std::numbers::pi * 200 / rateHz)));
                    block.setSample (0, i, value);
                    block.setSample (1, i, -value);
                }
                voice.process (block);
                for (int i = 0; i < 480; ++i)
                {
                    stereo &= block.getSample (0, i) == -block.getSample (1, i);
                    out.push_back (block.getSample (0, i));
                }
            }
            return out;
        };
        const auto audible = [] (float x) { return std::abs (x) > 0.02f; };
        const auto silent = [&] (const auto& samples) { return std::none_of (samples.begin(), samples.end(), audible); };
        const auto frequency = [] (const auto& samples, int fromMs)
        {
            int crossings = 0;
            for (int i = fromMs * 48; i < (fromMs + 500) * 48; ++i)
                if (samples[i - 1] <= 0 && samples[i] > 0)
                    ++crossings;
            return crossings * 2;
        };
        const auto dry = feed (10, 0.25f);
        frame = 0;
        voice.configure ({ 100, 10, 0, true });
        expect (dry == feed (10, 0.25f) && voice.status().delayMs == 0, "Unity is transparent");
        expect (! voice.hasQueue(), "An unchanged microphone does not reserve a queue");
        voice.configure ({ 80, 10, 0, true });
        expect (voice.hasQueue());
        feed (50, 0.0005f);
        expect (! voice.status().speech && voice.status().delayMs <= 31, "Background stays at normal speed");
        auto slow = feed (400, 0.25f);
        expectWithinAbsoluteError (frequency (slow, 200), 160, 2);
        expect (voice.status().speech && voice.status().delayMs >= 780 && voice.status().delayMs < 820,
                "At four seconds the listener has heard about 3.2 seconds of the original");
        const auto tail = feed (160, 0.0f);
        slow.insert (slow.end(), tail.begin(), tail.end());
        const auto start = std::find_if (slow.begin(), slow.end(), audible);
        const auto end = std::find_if (slow.rbegin(), slow.rend(), audible).base();
        expectWithinAbsoluteError (static_cast<int> (end - start), 5 * 48000, 1200, "Four seconds at 0.8x");
        expect (! voice.status().speech && voice.status().delayMs == 0, "No word is skipped to catch up");

        beginTest ("Steady background above the initial threshold does not grow the queue");
        voice.reset();
        feed (150, 0.012f);
        expect (! voice.status().speech && voice.status().delayMs == 0);
        feed (50, 0.25f);
        expect (voice.status().speech && voice.status().delayMs > 70);
        feed (80, 0.012f);
        expect (! voice.status().speech && voice.status().delayMs == 0);
        voice.configure ({ 80, 10, 18, true });
        feed (50, 0.012f);
        expect (voice.status().speech, "Manual sensitivity can admit quiet signals");

        beginTest ("Fast speech starts before the end, uses a finite reserve and releases short phrases early");
        voice.reset();
        voice.configure ({ 125, 10, 0, true });
        expect (silent (feed (190, 0.25f)) && voice.status().buffering);
        const auto fast = feed (810, 0.25f);
        expectWithinAbsoluteError (frequency (fast, 300), 250, 2);
        expectWithinAbsoluteError (frequency (fast, 7450), 250, 2);
        expect (! silent (feed (80, 0.25f)) && voice.status().limited, "No underrun in a longer sentence");
        feed (80, 0.0f);
        expect (silent (feed (30, 0.25f)));
        expect (! silent (feed (45, 0.0f)), "A short phrase need not wait for two seconds");
        expect (stereo);

        beginTest ("A cap, bypass, discard and mute never replay old words");
        voice.reset();
        voice.configure ({ 75, 1, 0, true });
        feed (650, 0.25f);
        expect (voice.status().limited && voice.status().delayMs <= 1010 && voice.status().delayMs > 940);
        voice.configure ({});
        expect (! silent (feed (50, 0)) && voice.status().draining);
        feed (120, 0);
        expect (! voice.status().draining && voice.status().delayMs == 0);
        voice.configure ({ 75, 10, 0, true });
        feed (80, 0.25f);
        voice.reset();
        expect (silent (feed (40, 0)));
        feed (80, 0.25f);
        voice.setMuted (true);
        expectEquals (voice.status().delayMs, 0);
        voice.setMuted (false);
        expect (silent (feed (40, 0)));

        beginTest ("Stopping the voice cable finishes queued words but admits no new microphone input");
        voice.prepare (rateHz, VoiceSpeed::Output::cable);
        voice.configure ({ 80, 10, 0, true });
        feed (200, 0.1f);
        voice.configure ({});
        const auto queued = feed (30, 0.9f);
        expect (! silent (queued) && voice.status().draining);
        expect (*std::max_element (queued.begin(), queued.end()) < 0.11f, "Only the original phrase is in the queue");
        feed (40, 0.9f);
        expect (! voice.status().draining && silent (feed (50, 0.9f)), "No dry voice leaks after stop");
        voice.prepare (rateHz);
        expect (! voice.hasQueue(), "A disabled route releases its queue on stream change");
        expect (! silent (feed (10, 0.9f)), "The same switch on APO leaves the ordinary microphone live");

        beginTest ("Quiet words over a steady hum, isolated keyboard clicks and a changing rate");
        for (const int hz : { 44100, 48000, 96000 })
        {
            VoiceSpeed test;
            test.configure ({ 75, 1, 0, true });
            test.prepare (hz);
            juce::AudioBuffer<float> packet (2, hz / 100);
            float previous = 0, jump = 0, quietPeak = 0;
            bool clickDetected = false;
            for (int n = 0; n < 1900; ++n)
            {
                if (n == 300)
                    test.configure ({ 125, 1, 0, true });
                if (n == 1300)
                    test.configure ({ 75, 1, 0, true });
                for (int i = 0; i < packet.getNumSamples(); ++i)
                {
                    const auto t = (n * packet.getNumSamples() + i) * (2 * std::numbers::pi / hz);
                    auto x = static_cast<float> (0.001 * (1.0 + 0.25 * std::sin (3 * t)) * std::sin (100 * t));
                    // A 1 ms click can straddle two detector intervals.
                    const auto click = n % 34 == 0 ? 0 : hz / 200 - hz / 2000;
                    if (n < 100 && n % 17 == 0 && i >= click && i < click + hz / 1000)
                        x += 0.1f;
                    if (n >= 100 && n < 1750)
                        x += static_cast<float> ((n < 160 ? 0.009 : 0.15) * std::sin (200 * t));
                    for (int c = 0; c < 2; ++c)
                        packet.setSample (c, i, x);
                }
                test.process (packet);
                if (n < 100)
                    clickDetected |= test.status().speech || test.status().delayMs != 0;
                for (int i = 0; i < packet.getNumSamples(); ++i)
                {
                    const float x = packet.getSample (0, i);
                    if (n >= 103 && n < 106)
                        quietPeak = std::max (quietPeak, std::abs (x));
                    if (n >= 105)
                        jump = std::max (jump, std::abs (x - previous));
                    previous = x;
                }
                if (n == 99)
                    expect (! clickDetected, "Clicks do not fill the queue at " + juce::String (hz) + " Hz");
                if (n == 144)
                    expect (quietPeak > 0.007f && test.status().speech && test.status().delayMs > 80, "Quiet onset");
                if (n == 1200 || n == 1749)
                    expect (test.status().limited && test.status().delayMs <= 1010);
            }
            expect (jump < 0.012f && ! test.status().speech && test.status().delayMs == 0, "Smooth rate changes");
        }

        beginTest ("Long uninterrupted speech wraps the queue and reaches the live edge without gaps");
        for (const int percent : { 75, 125 })
        {
            voice.reset();
            voice.configure ({ percent, 10, 0, true });
            bool continuous = true;
            for (int second = 0; second < 70; ++second)
            {
                const auto phrase = feed (100, 0.15f);
                if (second >= 3)
                    for (int i = 0; i < 48000; i += 480)
                        continuous &= std::any_of (phrase.begin() + i, phrase.begin() + i + 480, audible);
            }
            expect (continuous && voice.status().limited, "No missing 10 ms block across ring wraps");
            expectWithinAbsoluteError (voice.status().delayMs, percent == 75 ? 10000 : 0, 60);
            feed (1100, 0.0f);
            expectEquals (voice.status().delayMs, 0);
        }
    }

    void testProgressiveChain()
    {
        beginTest ("Startup appends across packet boundaries without rerunning the preceding effects");
        CountingProcessor first, delayed;
        first.gain = 2.0f;
        delayed.gain = 0.5f;
        delayed.setLatencySamples (175);
        EffectChain chain;
        chain.prepare (128);
        chain.setEffects ({ &first }, 2);
        juce::AudioBuffer<float> block (2, 128);
        const auto process = [&]
        {
            for (int channel = 0; channel < 2; ++channel)
                std::fill_n (block.getWritePointer (channel), 128, channel == 0 ? 0.25f : -0.25f);
            chain.process (block);
        };
        process();
        expectEquals (block.getSample (0, 0), 0.5f);
        expect (chain.append (delayed, 240));
        expect (! chain.append (first, 240), "the audio thread's storage cannot grow");
        for (int packet = 0; packet < 4; ++packet)
        {
            process();
            for (int i = 0; i < 128; ++i)
            {
                const auto wet = juce::jlimit (0.0f, 1.0f, (packet * 128 + i + 1 - 175) / 240.0f);
                const auto expected = 0.5f - wet * 0.25f;
                expectWithinAbsoluteError (block.getSample (0, i), expected, 1.0e-6f);
                expectWithinAbsoluteError (block.getSample (1, i), -expected, 1.0e-6f);
            }
        }
        expectEquals (first.calls.load(), 5);
        expectEquals (delayed.calls.load(), 4);
    }

    void testCaptureHost()
    {
        beginTest ("A capture host that stops while an effect works gives the microphone back at once, without its last reply");
        const auto prefix = "Local\\VstcTest-" + juce::Uuid().toString() + "-";
        apo::SessionPlace place;
        (prefix + captureTest::microphone).copyToUTF16 (place.name, sizeof (place.name));
        apo::CaptureSession session;
        expectEquals (session.open (place, captureTest::microphone, captureTest::format), S_OK);
        if (session.exchange() == nullptr)
            return;

        CountingProcessor slow;
        slow.blockMs = 100;
        CaptureHost host (prefix), second (prefix);
        host.editChain ([&] (EffectChain& chain) { chain.setEffects ({ &slow }); });
        host.setHeld (true);
        host.start (captureTest::microphone);
        expect (test::pumpUntil ([&] { return host.link() == CaptureHost::Link::connected; }, 5000));

        apo::CaptureBridge capture (*session.exchange(), captureTest::format, session.requestEvent());
        std::vector<float> samples (captureTest::format.maxFrames * 2);
        const auto send = [&]
        {
            std::fill (samples.begin(), samples.end(), 0.5f);
            APO_CONNECTION_PROPERTY buffer { reinterpret_cast<UINT_PTR> (samples.data()), captureTest::format.maxFrames, BUFFER_VALID, 0 };
            capture.process (buffer, buffer);
            return buffer.u32BufferFlags;
        };
        const auto answered = [&] { return session.exchange()->state.load() == apo::Exchange::State::output; };

        for (int i = 0; i < 200; ++i) // twice the patience of the client
        {
            const float expected = i == 0 ? 0.0f : 0.5f; // one packet of bridge latency
            expect (send() == (i == 0 ? BUFFER_SILENT : BUFFER_VALID));
            expect (std::all_of (samples.begin(), samples.end(), [expected] (float x) { return x == expected; }));
            expect (test::pumpUntil (answered, 5000));
        }
        expectEquals (slow.calls.load(), 0, "the microphone passes through without invoking a partially loaded chain");

        second.start (captureTest::microphone);
        test::pumpMessages (300);
        expect (second.link() == CaptureHost::Link::waiting, "one host at a time");
        expect (second.stop());

        host.setHeld (false);
        send();
        expect (test::pumpUntil ([&] { return slow.calls == 1; }, 5000));
        expect (host.stop());
        expectEquals (slow.calls.load(), 1);
        send();
        expect (samples.front() < 0.01f, "a smooth start");
        expectWithinAbsoluteError (samples.back(), 0.5f, 1.0e-4f);
        expect (session.exchange()->state.load() == apo::Exchange::State::input);
        expectEquals (static_cast<int> (session.exchange()->lost.load()), 0, "leaving is not a loss");

        beginTest ("The next host takes over a running stream and its open request");
        second.start (captureTest::microphone);
        expect (test::pumpUntil ([&] { return second.link() == CaptureHost::Link::connected; }, 5000));
        send();
        expect (test::pumpUntil ([&] { return second.processedPackets() > 0 || (answered() && (send(), false)); }, 5000));
        session.close();
        expect (test::pumpUntil ([&] { return second.link() == CaptureHost::Link::waiting; }, 5000));
    }

    void testBufferSizes()
    {
        beginTest ("Buffer sizes come from the devices");
        const EndpointFormat fixed { 48000.0, 2, 480, 480, 480, 480 };
        const EndpointFormat flexible { 48000.0, 2, 480, 32, 128, 480 };
        const auto sizes = bufferSizesFor (fixed);
        expectEquals (sizes.size(), size_t { 32 });
        expectEquals (sizes.front(), 48);
        expectEquals (sizes.back(), 2048);
        expect (bufferSizesFor ({}).empty());
        const auto at44k = bufferSizesFor ({ 44100.0, 2, 441, 441, 441, 441 });
        expect (std::find (at44k.begin(), at44k.end(), 441) != at44k.end());

        beginTest ("The device period follows the buffer size as far as the device allows");
        expectEquals (capturePeriodFor (fixed, 48), 480);
        expectEquals (capturePeriodFor (fixed, 2048), 480);
        expectEquals (capturePeriodFor (flexible, 48), 128);
        expectEquals (capturePeriodFor (flexible, 256), 256);
        expectEquals (capturePeriodFor (flexible, 960), 480);
        expectEquals (capturePeriodFor (flexible, 2048), 256);
        expectEquals (capturePeriodFor ({}, 480), 0);
        expectEquals (largestBurst (480, 480), 480);
        expectEquals (largestBurst (480, 48), 480);
        expectEquals (largestBurst (480, 512), 960);

        beginTest ("The playback period stays short");
        expectEquals (playbackPeriodFor (fixed, 480), 480);
        expectEquals (playbackPeriodFor (flexible, 480), 256);
        expectEquals (playbackPeriodFor (flexible, 128), 128);
        expectEquals (playbackPeriodFor ({ 48000.0, 2, 480, 1, 48, 480 }, 1920), 240);

        beginTest ("A missing device is an error, never a different device");
        AudioEngine engine;
        const auto result = engine.open ({ "missing input", "missing output", ChannelChoice::both, ChannelChoice::both, 480 });
        expect (result.failed());
        expect (! engine.isOpen());
        logMessage ("  " + result.getErrorMessage());
    }
};

SignalTests signalTests;

} // namespace
