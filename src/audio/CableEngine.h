#pragma once

#include "state/CableStore.h"
#include "audio/ProcessorUsage.h"

class CableInsert;

/** Owned by the background process. The interface only sees these readings. */
class CableEngine
{
public:
    enum class State { starting, ready, blocked, failed, simulated, defaultOutput, defaultInput, defaultBoth };
    static bool isDefault (State state) noexcept
    {
        return state == State::defaultOutput || state == State::defaultInput || state == State::defaultBoth;
    }
    struct Timing
    {
        unsigned skipped = 0, longestUs = 0, workUs = 0, catchUps = 0;
        bool timerRequested = false;
        bool priorityFailed = false;
        unsigned workers = 0;
        unsigned servicePid = 0, startupMs = 0, recoveries = 0;
        juce::int64 uptimeMs = 0;
    };
    struct Diagnostics
    {
        juce::int64 clipped = 0, breaks = 0, busy = 0, late = 0;
        float left = 0, right = 0;
        unsigned sourceFrames = 0, sinkFrames = 0, sourceChannels = 0, sinkChannels = 0;
        bool vst = false;
        bool native = false, processed = false;
        int correction = 0;
        bool tracking = false;
        float load = 0, maxLoad = 0;
        juce::int64 ageMs = 0, hostMs = 0;
        std::array<float, 8> levels {};
        int profileStatus = 0, latency = 0;
        juce::int64 repeats = 0;
    };
    struct Reading
    {
        VirtualCable cable;
        State state = State::starting;
        int instance = 0;
        float peak = 0;
        bool playback = false, recording = false;
        int listening = -1; // -1 unknown, 0 off, 1 on
        bool listenFailed = false, nameMismatch = false;
        float inputPeak = 0;
        Diagnostics stats;
        float leftPeak = 0, rightPeak = 0;
        int clippedChannels = 0; // Bit per channel since the previous reading, before PCM saturation.
        unsigned profileAttempts = 0, retrySeconds = 0, profileRecoveries = 0;
        int lastProfileError = 0;
        ProcessorUsage profileUsage;
    };
    using Readings = std::vector<Reading>;

    static constexpr auto driverBuild = "0.14.0.433";
    static constexpr auto sarProduct = "{19ACD01F-A888-4A8E-AD4C-AB39A89CA009}";
    static bool hasSarPackage();
    static bool driverAvailable();
    static juce::String driverVersion();
    static bool testTone (const VirtualCable&);
    static double measureLatency (const VirtualCable&); // positive ms, zero if inconclusive, negative if interrupted
    // A supervised host can additionally require a live receiver. Never overrides the Windows default check.
    explicit CableEngine (std::optional<juce::String> simulationPrefix, std::function<bool()> permit = {});
    enum class Mode { service, client };
    CableEngine (Mode, const juce::String& owner);
    ~CableEngine();
    void apply (CableStore::List, const juce::String& retryListen = {}, CableOptions = {});
    using Outputs = std::vector<std::pair<juce::String, std::shared_ptr<CableInsert>>>;
    void setOutputs (Outputs);
    void bypassProfiles (bool);
    void superviseProfiles();
    Readings readings();
    Timing timing() const;
    bool healthy() const;
    unsigned skipped() const { return timing().skipped; }
    void resetCounters (const juce::String& id);
    void retryProfile (const juce::String& id);

private:
    struct Worker;
    std::unique_ptr<Worker> worker;
    struct Remote;
    std::unique_ptr<Remote> remote;
};
