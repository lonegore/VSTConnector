#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

/** One-way guitar audio from the ASIO process to a single microphone host.
    The recording device's own audio never enters this mapping. */
class MicrophoneMix
{
    struct Shared;
    struct Reader;
    struct Unmap { void operator() (Shared*) const noexcept; };
    using View = std::unique_ptr<Shared, Unmap>;

public:
    class Send
    {
    public:
        ~Send() { close(); }
        bool open (const juce::String& token, double rate, int frames);
        void close();
        void setLevel (float gain) noexcept { target.store (gain); }
        void setMuted (bool);
        void push (const juce::AudioBuffer<float>&, double now) noexcept;
        int drops() const;

    private:
        View view;
        uint64_t format = 0;
        std::atomic<float> target { 1.0f };
        juce::LinearSmoothedValue<float> level { 1.0f };
    };

    MicrophoneMix();
    ~MicrophoneMix();
    void open();
    void close();
    const juce::String& token() const { return name; }
    uint64_t sourceFormat() const noexcept;
    void prepare (double micRate, int maxFrames);
    // Return the peak before the sum is limited to the microphone's output range.
    float mix (juce::AudioBuffer<float>&, bool enabled, bool mono) noexcept;

private:
    juce::String name;
    void* handle = nullptr;
    View view;
    juce::SpinLock lock;
    std::unique_ptr<Reader> reader;
};
