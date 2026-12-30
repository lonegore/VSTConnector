#pragma once

#include "audio/CableEngine.h"
#include "audio/CableBlock.h"
#include "audio/SarHandle.h"
#include "apo/CaptureBridge.h"

// Only the service touches SAR. No pointer, path to an executable, driver offset
// or audio buffer length from the interactive user enters a driver call.
namespace cableService
{
constexpr auto name = L"VstConnectorCables";
constexpr auto command = "--cable-engine";
constexpr auto agent = "--cable-agent";
constexpr auto processor = "--cable-profile";
int runProfile (const juce::StringArray&);
bool installed();
juce::String build();
juce::String applicationBuild();
bool maintain (bool remove);
DWORD process();
bool pauseCables (bool pause);
int dispatch (const juce::String& sid);
int monitor (DWORD parent);
void ensureAgent();
DWORD currentHost();
bool sync (const CableStore::List&, CableOptions);

struct Snapshot
{
    CableEngine::Timing timing;
    CableEngine::Diagnostics stats;
    float input = 0, output = 0, left = 0, right = 0;
    int clipped = 0, instance = 0;
    bool playback = false, recording = false, failed = false;
};

struct Shared
{
    using Tick = std::atomic<ULONGLONG>;
    static_assert (Tick::is_always_lock_free);
    Tick clock { 0 }, checked { 0 }, host { 0 }, processed { 0 };
    std::atomic<unsigned> gate { 0 }, version { 0 }, rate { 48000 }, native { 0 };
    std::atomic<int> listening { -1 };
    std::atomic<bool> listenFailed { false }, nameMismatch { false }, retry { false }, reset { false }, resetClock { false };
    std::atomic<bool> closed { false }, strict { false };
    std::atomic<DWORD> writing { 0 };
    std::atomic<unsigned> frames { 480 };
    std::atomic<int> drift { 1000 };
    std::atomic<float> load { 0 }, maxLoad { 0 };
    Tick hostStarted { 0 };
    Snapshot snapshot;
    apo::Exchange exchange;
    sar::CableBlock profile;

    bool allows (ULONGLONG now) const noexcept
    {
        const auto last = checked.load();
        return last && now < last + 1500 && gate.load() == static_cast<unsigned> (CableEngine::State::ready);
    }
    bool lock (DWORD now) noexcept
    {
        auto old = writing.load();
        return (! old || static_cast<LONG> (now - old) > 2000) && writing.compare_exchange_strong (old, now ? now : 1);
    }
};

struct Link
{
    static std::shared_ptr<Link> open (const VirtualCable&, DWORD pid, const juce::String& createFor = {});
    ~Link();
    sar::Handle mapping, event, profileEvent;
    Shared* data = nullptr;
    bool producer = false;
};
}
