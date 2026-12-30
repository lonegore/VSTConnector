#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

class BuiltinEffect final : public juce::AudioPluginInstance
{
public:
    enum Kind : int8_t { compressor = 1, equalizer, limiter };
    static constexpr auto format = "VSTConnector";
    static const std::array<juce::PluginDescription, 3>& list();
    static const juce::PluginDescription* resolve (const juce::PluginDescription&);
    static juce::String name (Kind);
    static bool validState (const juce::PluginDescription&, const juce::MemoryBlock&);

    // dB and ratio in hundredths, attack in tenths of a ms, release in ms, cut in Hz.
    using Compression = std::array<int16_t, 6>;
    static Compression simpleCompression (int amount, bool compensate);
    struct Settings
    {
        Kind kind;
        int8_t first, second = 0, third = 0;
        std::array<uint16_t, 5> hz { 180, 1200, 5000, 80, 12000 };
        uint8_t cuts = 0;
        Compression dynamics {};
        bool detailed() const { return dynamics[1] != 0; }
        Compression compression() const { return detailed() ? dynamics : simpleCompression (first, second != 0); }
        bool enabled (int band) const { return band < 3 || (cuts & (1 << (band - 3))) != 0; }
        bool operator== (const Settings&) const = default;
    };
    static Settings defaults (Kind);
    explicit BuiltinEffect (Kind);
    const Kind kind;
    Settings settings() const;
    void change (Settings);
    // Preset metadata belongs to the chain, never to the audio callback.
    struct Selection
    {
        Settings manual {};
        juce::Uuid id = juce::Uuid::null();
        bool operator== (const Selection&) const = default;
    };
    Selection selection;
    void choose (Settings, Selection);
    static juce::MemoryBlock encodeSettings (Settings);
    static bool decodeSettings (const juce::MemoryBlock&, Settings&);

    struct Peaks { float input, output, reduction; };
    Peaks takePeaks();
    static constexpr int fftSize = 2048;
    using SpectrumFrame = std::array<std::array<float, fftSize>, 2>;
    bool readSpectrum (SpectrumFrame&);
    void monitor (bool);
    double rate() const { return sampleRateHz.load(); }
    static std::array<double, 6> coefficients (double rate, int band, double db, double hz);

    const juce::String getName() const override { return name (kind); }
    void fillInPluginDescription (juce::PluginDescription& d) const override { d = list()[kind - 1]; }
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    void reset() override;
    using AudioPluginInstance::processBlock;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

private:
    void processEq (juce::AudioBuffer<float>&, Settings);
    float processDynamics (juce::AudioBuffer<float>&, Settings);
    void store (const Settings&);
    struct Levels { int8_t first, second, third; uint8_t cuts; };
    static_assert (std::atomic<Levels>::is_always_lock_free && std::atomic<uint16_t>::is_always_lock_free);
    std::atomic<Levels> levels;
    std::array<std::atomic<uint16_t>, 5> frequencies;
    std::array<std::atomic<int16_t>, 6> dynamics;
    float detectorLow[8] {};
    std::atomic<double> sampleRateHz { 48000 };
    float gain = 1, attack = 0, release = 0, makeup = 1;
    struct Band
    {
        struct Delay { double x1, x2, y1, y2; };
        Delay delay[8] {};
        double db = 0, hz = 0, mix = 0;
        std::array<double, 6> filter {};
    };
    Band bands[5];
    bool firstBlock = true;
    std::atomic<bool> watching { false };
    std::atomic<float> inputPeak {}, outputPeak {}, reductionPeak {};
    juce::AbstractFifo fifo { 3 };
    std::unique_ptr<SpectrumFrame[]> spectrum;
    int written = 0;
};
