// Checks an enabled microphone on this computer. Records nothing and never looks at the voice.
//
//   vstc_capture_live <endpoint id> [seconds] [restart | mute | listen]
//
// The tool is the host of the microphone and at the same time a program that listens to it. Its "effect" replaces
// the voice with a test tone, so what arrives tells whether the whole path through Windows Audio works. The first
// seconds and, with "restart", a gap in the middle run without a host. Close VST Connector first: only one host at a
// time can serve a microphone. The microphone has to be enabled in the program. "mute" mutes, ends the host while
// muted, starts it again and returns the sound. With "listen" the tool is no host and only reports every second what
// arrives, for example while another copy of it is killed.

#include "TestSupport.h"
#include "apo/CaptureHost.h"
#include "apo/CaptureSession.h"
#include "audio/WasapiStream.h"
#include "effects/PlainEffect.h"

#include <iostream>

namespace
{

constexpr auto level = 0.1;

/** The phase tells the listener when a sample left the effect. */
class Tone final : public PlainEffect
{
public:
    void prepareToPlay (double rate, int) override { step = juce::MathConstants<double>::twoPi * 500.0 / rate; }

    void processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override
    {
        for (int i = 0; i < buffer.getNumSamples(); ++i, phase += step)
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                buffer.setSample (channel, i, static_cast<float> (level * std::sin (phase)));
    }

private:
    double step = 0.0, phase = 0.0;
};

/** A sine continues in only one way: any gap, repeat or foreign sample breaks the recurrence. */
class Listener final : public WasapiStream::Client
{
public:
    void captured (const float* data, int frames, int channels, bool discontinuity, double) noexcept override
    {
        packets += 1;
        reported += discontinuity ? 1 : 0;
        for (int i = 0; i < frames; ++i)
        {
            const auto sample = data != nullptr ? static_cast<double> (data[i * channels]) : 0.0; // no data means silence
            const auto isTone = std::abs (sample - (2.0 * std::cos (step) * last - beforeLast)) < 1.0e-5 && std::abs (sample) + std::abs (last) > 1.0e-4;
            if (isTone)
                ++run;
            else if (run > 0)
            {
                breaks += run > 4800 ? 1 : 0;
                run = 0;
            }
            tone += isTone ? 1 : 0;
            audible += sample != 0.0 ? 1 : 0;
            total += 1;
            beforeLast = last;
            last = sample;
        }
    }

    double step = 0.0;
    std::atomic<int> packets { 0 }, reported { 0 }, breaks { 0 };
    std::atomic<juce::int64> tone { 0 }, audible { 0 }, total { 0 };
    std::atomic<int> run { 0 };

private:
    double last = 0.0, beforeLast = 0.0;
};

} // namespace

int main (int argc, char* argv[])
{
    const juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const juce::StringArray arguments (argv + 1, argc - 1);
    const auto id = arguments[0];
    const auto seconds = juce::jlimit (5, 86400, arguments.size() < 2 ? 10 : arguments[1].getIntValue());

    Listener listener;
    WasapiStream stream (EndpointDirection::capture, listener);
    if (const auto opened = stream.open (id, 0); opened.failed())
    {
        std::cout << opened.getErrorMessage() << std::endl;
        return 1;
    }
    listener.step = juce::MathConstants<double>::twoPi * 500.0 / stream.format().sampleRateHz;

    Tone tone;
    CaptureHost host (apo::systemPrefix);
    host.editChain ([&] (EffectChain& chain) { chain.setEffects ({ &tone }); });
    host.onPrepare = [&tone] (double rate, int frames) { tone.prepareToPlay (rate, frames); };
    if (const auto started = stream.start(); started.failed())
    {
        std::cout << started.getErrorMessage() << std::endl;
        return 1;
    }

    const auto report = [&] (const char* when)
    {
        const auto percent = [&listener] (juce::int64 samples)
        { return juce::String (100.0 * static_cast<double> (samples) / juce::jmax (1.0, static_cast<double> (listener.total.load())), 2) + " %"; };
        std::cout << when << ": packets " << listener.packets << ", test tone " << percent (listener.tone) << ", not silent " << percent (listener.audible)
                  << ", breaks " << listener.breaks << ", reported by Windows "
                  << listener.reported << ", lost by the effect " << host.lostPackets() << ", host "
                  << (host.link() == CaptureHost::Link::connected ? "connected" : "not connected") << std::endl;
        listener.packets = listener.breaks = listener.reported = 0;
        listener.tone = listener.audible = listener.total = 0;
    };

    if (arguments[2] == "listen")
    {
        for (int second = 0; second < seconds; ++second)
        {
            test::pumpMessages (1000);
            report ("listening");
        }
        stream.close();
        return 0;
    }

    test::pumpMessages (1500);
    report ("without a host");

    const auto serve = [&] (int forSeconds)
    {
        const auto before = juce::Time::getMillisecondCounterHiRes();
        host.start (id);
        const auto heard = test::pumpUntil ([&] { return listener.run > 480; }, 5000);
        std::cout << (heard ? "test tone after ms " + juce::String (juce::Time::getMillisecondCounterHiRes() - before, 0) : juce::String ("no test tone")) << std::endl;
        report ("while connecting");
        test::pumpMessages (forSeconds * 1000);
        report ("with a host");
    };

    serve (seconds);
    if (arguments[2] == "restart")
    {
        host.stop();
        test::pumpMessages (1500);
        report ("host stopped");
        serve (seconds);
    }

    if (arguments[2] == "mute")
    {
        const auto settled = [&]
        {
            test::pumpMessages (300);
            listener.packets = 0;
            listener.tone = listener.audible = listener.total = 0;
            test::pumpMessages (3000);
        };
        host.setMuted (true);
        settled();
        report ("muted");
        host.stop();
        settled();
        report ("host stopped while muted");
        host.start (id);
        settled();
        report ("host back, still muted");
        host.setMuted (false);
        settled();
        report ("sound returned");
    }

    stream.close();
    test::pumpMessages (300);
    std::cout << "stream closed: host " << (host.link() == CaptureHost::Link::waiting ? "waits" : "still connected") << std::endl;
    host.stop();
    return 0;
}
