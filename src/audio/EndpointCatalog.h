#pragma once

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <vector>

enum class EndpointDirection
{
    capture,
    render
};

/** An audio device as Windows sees it. The id is stable, the name is what the user reads. */
struct Endpoint
{
    juce::String id;
    juce::String name;
    EndpointDirection direction = EndpointDirection::render;
    bool isDefault = false;
    juce::String sarId;
    unsigned speakerMask = 0;

    bool operator== (const Endpoint&) const = default;
};

/** The shared-mode format of a device and the engine periods it accepts at that format. */
struct EndpointFormat
{
    double sampleRateHz = 0.0;
    int channels = 0;
    int defaultPeriodFrames = 0;
    int fundamentalPeriodFrames = 0;
    int minPeriodFrames = 0;
    int maxPeriodFrames = 0;

    bool supportsPeriod (int frames) const noexcept;
};

/** Lists active devices and reports changes. Message thread only.

    There is deliberately no "fall back to the default device" here: a voice must never be
    sent to a device the user did not choose.
*/
class EndpointCatalog
{
public:
    struct Source
    {
        virtual ~Source() = default;
        virtual std::vector<Endpoint> list() const = 0;
        virtual juce::Result format (const juce::String&, EndpointFormat&) const = 0;
    };

    explicit EndpointCatalog (Source* source = nullptr);
    ~EndpointCatalog();

    /** Called on the message thread after devices appeared, disappeared or were renamed. */
    std::function<void()> onChange;

    void refresh();
    const std::vector<Endpoint>& endpoints() const noexcept { return known; }
    const Endpoint* find (const juce::String& id, EndpointDirection direction) const noexcept;
    const Endpoint* replacementOutput (const juce::String& saved, const juce::String& identity) const;
    static juce::String savedOutputIdentity (const juce::String& id, bool capture = false);
    using Connection = std::pair<juce::String, juce::String>;
    bool wouldFeedBack (const juce::String& input, const juce::String& output, std::initializer_list<Connection> running) const;
    juce::Result format (const juce::String& id, EndpointFormat& result) const { return source.format (id, result); }

    /** Asks the driver without opening a stream. */
    static juce::Result queryFormat (const juce::String& id, EndpointFormat& format);

private:
    class Watcher;

    std::vector<Endpoint> known;
    std::unique_ptr<Watcher> watcher;
    Source& source;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (EndpointCatalog)
};
