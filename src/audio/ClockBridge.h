#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <vector>

/** Carries stereo audio between two devices that run on independent clocks.

    Two devices set to 48 kHz differ by tens of parts per million, so a plain queue slowly
    fills up (growing latency) or runs dry (clicks). The bridge keeps its fill level constant
    by resampling with a ratio that it corrects by at most maxCorrection.

    One thread calls push() and one calls pull(). Neither allocates, locks or waits.
    prepare() must not overlap either of them.
*/
class ClockBridge
{
public:
    static constexpr int numChannels = 2;
    static constexpr double maxCorrection = 0.003;

    struct Stats
    {
        int underruns = 0;           // the reader ran out of audio
        int overruns = 0;            // audio was dropped to bound the latency
        double correctionPpm = 0.0;  // current speed correction
        double latencySeconds = 0.0; // average time a frame spends in the bridge
    };

    void prepare (double writerRateHz, double readerRateHz, int maxWriterBlockFrames, int maxReaderBlockFrames);

    /** nowSeconds is any monotonic clock shared by both threads. */
    void push (const float* const* source, int frames, double nowSeconds) noexcept;

    /** Always fills the destination, with silence if there is not enough audio. */
    void pull (float* const* destination, int frames, double nowSeconds) noexcept;

    Stats stats() const noexcept;
    void resetDropouts() noexcept;
    void discard() noexcept;

private:
    static constexpr int kernelTaps = 32;
    static constexpr int kernelPhases = 512;

    struct WriterPosition
    {
        std::uint64_t frames = 0;
        double seconds = 0.0;
    };

    void buildKernel (double cutoff);
    void publish (WriterPosition position) noexcept;
    bool readWriterPosition (WriterPosition& position) const noexcept;
    double estimateFill (double nowSeconds) noexcept;
    void restart() noexcept;
    std::array<float, numChannels> interpolate() const noexcept;

    std::vector<float> kernel; // (kernelPhases + 1) rows of kernelTaps
    std::array<std::vector<float>, numChannels> ring;
    std::uint64_t ringMask = 0;

    double writerRateHz = 48000.0;
    double nominalRatio = 1.0; // writer frames consumed per reader frame
    int maxWriterBlock = 0;
    int maxReaderBlock = 0;

    // Writer side.
    std::uint64_t written = 0;

    // A sequence lock: the reader needs the position and its timestamp as one value.
    std::atomic<std::uint32_t> positionSequence { 0 };
    std::atomic<std::uint64_t> publishedFrames { 0 };
    std::atomic<double> publishedSeconds { 0.0 };

    // Reader side.
    std::atomic<std::uint64_t> readFrame { 0 }; // first frame the reader still needs
    double readFraction = 0.0;
    WriterPosition lastWriterPosition;
    bool primed = false;
    double targetFill = 0.0;
    double safetyFrames = 0.0;
    double smoothedError = 0.0;
    double integral = 0.0;

    std::atomic<int> underrunCount { 0 };
    std::atomic<int> overrunCount { 0 };
    std::atomic<double> correction { 0.0 };
    std::atomic<double> averageFill { 0.0 };

    static_assert (std::atomic<double>::is_always_lock_free && std::atomic<std::uint64_t>::is_always_lock_free);
};
