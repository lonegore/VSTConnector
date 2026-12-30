#pragma once

#include "TestSupport.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace test
{
/** Render and check a component. Save a PNG if VSTC_SNAPSHOTS is set. */
inline bool snapshotNow (juce::Component& component, const juce::String& title, float scale = 1.0f)
{
    const auto image = component.createComponentSnapshot (component.getLocalBounds(), true, scale);
    if (! image.isValid())
        return false;
    const auto folder = juce::SystemStats::getEnvironmentVariable ("VSTC_SNAPSHOTS", {});
    if (juce::File::isAbsolutePath (folder))
    {
        const auto file = juce::File (folder).getChildFile (title + ".png");
        juce::MemoryOutputStream png;
        if (! juce::PNGImageFormat().writeImageToStream (image, png) || ! file.replaceWithData (png.getData(), png.getDataSize()))
            return false;
    }
    const auto first = image.getPixelAt (0, 0);
    for (int y = 0; y < image.getHeight(); y += 7)
        for (int x = 0; x < image.getWidth(); x += 7)
            if (image.getPixelAt (x, y) != first)
                return true;
    return false;
}

inline bool snapshot (juce::Component& component, const juce::String& title, float scale = 1.0f)
{
    pumpMessages (30);
    return snapshotNow (component, title, scale);
}
}
