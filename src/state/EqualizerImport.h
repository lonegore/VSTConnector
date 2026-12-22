#pragma once

#include "plugins/PluginCatalog.h"
#include "state/DirectDrafts.h"

/** Preview only. Never opens a DLL, follows Includes or writes the source. */
struct EqualizerImport
{
    static EqualizerImport read (const juce::File&, const PluginCatalog&, const std::vector<Endpoint>&);
    std::vector<DirectDraft> drafts;
    juce::StringArray missing;
    int groups = 0, enabled = 0, skipped = 0;
};
