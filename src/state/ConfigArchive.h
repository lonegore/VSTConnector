#pragma once

#include "app/AppPaths.h"

// Keep the checked contents through confirmation; never reopen a user-selected ZIP on exit.
class ConfigArchive
{
public:
    static bool save (const AppPaths&, const juce::File&);
    static std::unique_ptr<ConfigArchive> read (const juce::File&);
    bool restore (const AppPaths&) const;
    int profileCount = 0;

private:
    struct Item { juce::String name, text; };
    std::vector<Item> items;
};
