#pragma once

#include "app/AppController.h"

namespace test
{

/** Connected demonstration devices backed by a temporary copy of the audio registry. */
struct Studio final : EndpointCatalog::Source
{
    Studio (const juce::String& inputId, const juce::String& outputId)
        : mic { inputId, "Studio USB Microphone", EndpointDirection::capture }, phones { outputId, "Studio Headphones" } {}

    const Endpoint mic, phones;
    const Endpoint cable { "studio-line", "Line 1 (Virtual Audio Cable)" };
    std::function<bool (int packets)> speak;

    std::vector<Endpoint> list() const override { return { mic, cable, phones }; }

    juce::Result format (const juce::String& id, EndpointFormat& result) const override
    {
        if (id != mic.id && id != cable.id && id != phones.id)
            return juce::Result::fail ("Unknown device");
        result = { 48000.0, 2, 480, 48, 96, 480 };
        return juce::Result::ok();
    }

    static void run (const juce::File&, const std::function<void (const Studio&, const AppController::Options&)>&);
};

} // namespace test
