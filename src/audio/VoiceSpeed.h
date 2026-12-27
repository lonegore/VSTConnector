#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

/** Post-VST varispeed. Both channels follow the same fractional playhead. */
class VoiceSpeed
{
public:
    struct Options
    {
        int percent = 90, limitSeconds = 10, sensitivityDb = 0;
        bool enabled = false;
        bool operator== (const Options&) const = default;
        int pack() const noexcept;
        static Options unpack (int value) noexcept;
    };

    struct Status
    {
        int delayMs = 0;
        bool speech = false, buffering = false, limited = false, draining = false;
        int pack() const noexcept;
        static Status unpack (int value) noexcept;
    };

    enum class Output { microphone, cable };
    void prepare (double sampleRate, Output destination = Output::microphone);
    // Message thread. Publish the speed only after the queue is available.
    void configure (Options value);
    bool hasQueue() const noexcept { return ring != nullptr; }
    Options options() const noexcept { return Options::unpack (control.load()); }
    Status status() const noexcept { return Status::unpack (report.load()); }
    void reset() noexcept { discard.store (true); report.store (0); }
    void setMuted (bool muted) noexcept
    {
        silent.store (muted);
        if (muted)
            reset();
    }
    void process (juce::AudioBuffer<float>& stereo) noexcept;

private:
    using Index = std::int64_t;
    struct Frame { float left, right; };
    void clear() noexcept;
    void classify (int sensitivity) noexcept;
    bool voiced (Index position) const noexcept;
    void adjust (Options settings) noexcept;
    Frame interpolate (double position) const noexcept;
    const Frame& at (Index position) const noexcept;

    std::atomic<int> control { Options().pack() }, report { 0 };
    std::atomic<bool> discard { false }, silent { false };
    std::unique_ptr<Frame[]> ring;
    std::unique_ptr<bool[]> speech;
    Output output = Output::microphone;
    double rate = 0, head = 0, speed = 1, target = 1;
    int step = 0, slots = 0, capacity = 0, fade = 0;
    Index written = 0, lastVoice = -1, waitingAt = -1;
    float energy = 0, noise = 0, gain = 0;
    float lowest = 1, highest = 0;
    Frame previous {}, from {};
    bool active = false, speaking = false, inPhrase = false, limited = false;
    unsigned char onsetBlocks = 0;
};
