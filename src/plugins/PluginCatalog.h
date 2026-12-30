#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <vector>

/** A file or bundle that may contain plugins, before it has been checked. */
struct PluginCandidate
{
    juce::String path;
    juce::String formatName;

    /** Changes when the module is replaced. */
    juce::String stamp;
};

enum class ScanOutcome
{
    ok,
    notAPlugin,
    wrongArchitecture,
    crashed,
    timedOut,
    invalidAnswer
};

/** The result of checking one candidate. A module can contain several plugins, or none. */
struct ScannedModule
{
    PluginCandidate file;
    ScanOutcome outcome = ScanOutcome::ok;
    std::vector<juce::PluginDescription> plugins;
};

/** What the last scans found. Reading it never loads a plugin. */
class PluginCatalog
{
public:
    struct Vendor
    {
        juce::String name; // empty: unknown
        std::vector<juce::PluginDescription> plugins;
    };

    const std::vector<ScannedModule>& modules() const noexcept { return scanned; }
    bool isEmpty() const noexcept { return scanned.empty(); }

    const ScannedModule* find (const juce::String& path) const;
    const juce::PluginDescription* resolve (const juce::PluginDescription&) const;

    /** Adds the module or replaces the entry with the same path. */
    void put (ScannedModule module);

    /** Forgets every module whose path is not in the list. */
    void keepOnly (const std::vector<PluginCandidate>& present);

    /** Vendors and plugins in alphabetical order. The search text matches either name. */
    std::vector<Vendor> vendors (const juce::String& searchText = {}) const;

    /** Files the user may want to know about: crashed, hung or 32-bit. */
    std::vector<ScannedModule> problems() const;

    juce::Result save (const juce::File& file) const;

    /** An unreadable file gives an empty catalogue: it is only a cache. */
    static PluginCatalog load (const juce::File& file);

private:
    std::vector<ScannedModule> scanned;
};

/** The name shown in the chain. */
juce::String displayName (const juce::PluginDescription& plugin);

/** The name shown below its vendor, without repeating the vendor. */
juce::String shortName (const juce::PluginDescription& plugin);
