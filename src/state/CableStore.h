#pragma once

#include "audio/SarEndpoints.h"
#include "audio/CableFormat.h"
#include "audio/CableMix.h"

#include <juce_core/juce_core.h>

#include <vector>

struct CableOptions
{
    int priority = 0, interval = 1, timerUs = 1000, workers = 1, logLevel = 0;
    bool valid() const noexcept
    {
        return priority >= 0 && priority <= 2 && interval >= 1 && interval <= 4
            && (timerUs == 0 || timerUs == 1000 || timerUs == 500 || timerUs == 250)
            && (workers == 1 || workers == 2 || workers == 4) && logLevel >= 0 && logLevel <= 2;
    }
    bool operator== (const CableOptions&) const = default;
};

struct VirtualCable
{
    juce::String name;
    juce::String id = juce::Uuid().toString();
    // Missing in older files: leave the Windows Listen checkbox alone.
    std::optional<bool> listen;
    sar::FormatRange range;
    bool enabled = true;
    std::optional<sar::Format> processing;
    sar::Mix mix;
    int ppm = 0;
    bool requireEffects = false;
    juce::String destination; // Empty preserves the Windows preference; "*" explicitly follows the default.
    int bufferMs = 0;
    bool downmix = false;
    std::array<int, 8> channels { 1, 2, 3, 4, 5, 6, 7, 8 };
    bool autoClock = false;
    juce::String isolatedProfile;
    using Matrix = std::array<std::array<int, 8>, 8>;
    std::optional<Matrix> matrix;
    juce::var options() const;
    bool readOptions (const juce::var&);

    std::optional<sar::Endpoints> endpoints() const;
    juce::var formatValues() const;
    bool readFormat (const juce::var&);
    juce::var processingValues() const;
    bool readProcessing (const juce::var&);
    juce::var mixValues() const;
    bool readMix (const juce::var&);
    bool samePair (const VirtualCable& other) const
    {
        return id == other.id && name == other.name && range.selected() == other.range.selected();
    }
    bool listenRequested (const VirtualCable& previous, const juce::String& retry) const
    {
        return listen != previous.listen || destination != previous.destination || (listen.has_value() && retry == id);
    }
    bool operator== (const VirtualCable&) const = default;
    // Gain, balance and mute leave the connection and Windows Listen state intact.
    bool acceptsReading (const VirtualCable& source) const
    {
        if (id != source.id || mix.mode != source.mix.mode)
            return false;
        if (mix == source.mix)
            return *this == source;
        auto adjusted = source;
        adjusted.mix = mix;
        return *this == adjusted;
    }
};

/** Global device definitions. Loading the list never publishes Windows audio devices. */
struct CableStore
{
    // Bound the number of driver handles a corrupt configuration can open at startup.
    static constexpr size_t limit = 64;
    enum class Status { missing, loaded, recovered, unreadable, unsupported };
    using List = std::vector<VirtualCable>;
    // Kept outside VirtualCable: changing an app preference must not invalidate live audio readings.
    struct Binding
    {
        juce::String path, id, previousId;
        bool capture = false;
        bool operator== (const Binding&) const = default;
    };
    using Bindings = std::vector<Binding>;
    static juce::String lockName (const juce::File& file)
    {
        return "VstConnector-outputs-" + juce::String::toHexString (file.hashCode64());
    }

    static bool valid (const List&);
    static juce::String encode (const List&, CableOptions, const Bindings& = {});
    static Status decode (const juce::String&, List&, CableOptions*, Bindings* = nullptr);
    static Status load (const juce::File&, List&, CableOptions* = nullptr, Bindings* = nullptr);
    static std::optional<Status> loadWhenIdle (const juce::File&, List&, CableOptions*, Bindings* = nullptr);
    static juce::Result save (const juce::File&, const List&, CableOptions = {}, const Bindings& = {});
};
