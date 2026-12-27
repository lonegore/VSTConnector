#include "ui/StatusBar.h"

#include "app/Strings.h"
#include "app/DirectRoutes.h"
#include "app/AsioRoute.h"

namespace
{

/** Plain text that acts as a button. */
class LanguageLook final : public juce::LookAndFeel_V4
{
    void drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour&, bool, bool) override
    {
        if (button.hasKeyboardFocus (false))
        {
            g.setColour (theme::accent);
            g.drawRect (button.getLocalBounds());
        }
    }

    void drawButtonText (juce::Graphics& g, juce::TextButton& button, bool isOver, bool) override
    {
        g.setFont (theme::font (13.0f));
        g.setColour (button.getToggleState() || isOver ? theme::text : theme::disabledText.brighter (0.2f));
        g.drawText (button.getButtonText(), button.getLocalBounds(), juce::Justification::centred, false);
    }
};

LanguageLook& languageLook()
{
    static LanguageLook look;
    return look;
}

} // namespace

StatusBar::StatusBar (AppController& appController) : controller (appController)
{
    for (auto* button : { &russianButton, &englishButton })
    {
        addAndMakeVisible (button);
        button->setMouseClickGrabsKeyboardFocus (false);
        button->setLookAndFeel (&languageLook());
    }

    russianButton.setButtonText ("RU");
    russianButton.setTitle (juce::String::fromUTF8 ("Русский"));
    russianButton.onClick = [this] { controller.setLanguage (Language::russian); };
    englishButton.setButtonText ("EN");
    englishButton.setTitle ("English");
    englishButton.onClick = [this] { controller.setLanguage (Language::english); };
    setWantsKeyboardFocus (false);
}

void StatusBar::refresh (bool showDirect, bool asio, bool voice)
{
    setTooltip (tr (asio ? Text::asioReport : Text::audioDetails));
    russianButton.setToggleState (currentLanguage() == Language::russian, juce::dontSendNotification);
    englishButton.setToggleState (currentLanguage() == Language::english, juce::dontSendNotification);

    const auto display = [this] (std::vector<Item> next)
    {
        if (next != items)
        {
            items = std::move (next);
            repaint();
        }
    };
    if (asio)
    {
        const auto& guitar = controller.asioRoute();
        const auto& stream = guitar.audio();
        const auto format = stream.isOpen() ? stream.actual : guitar.format();
        const auto ms = [&] (int samples)
        {
            return stream.isOpen() && samples >= 0 ? tr (Text::milliseconds, { formatNumber (1000.0 * samples / format.rate, 1) })
                                                    : juce::String ("-");
        };
        const auto xruns = stream.xruns();
        display ({ { {}, "ASIO" }, { {}, format.rate > 0 ? formatRate (format.rate) + " / " + juce::String (format.frames) : "-" },
                   { tr (Text::input), ms (stream.inputLatency) }, { tr (Text::output), ms (stream.outputLatency) },
                   { "VST", ms (guitar.chain().latencySamples()) }, { tr (Text::asioTotal), ms (stream.estimatedLatency()) },
                   { tr (Text::dropouts), xruns >= 0 ? juce::String (xruns) : "-", xruns > 0 } });
        return;
    }
    if (showDirect)
    {
        const auto summary = controller.directRoutes().summary();
        display ({
            { {}, "Windows APO" },
            { tr (Text::directEnabled), juce::String (summary.enabled) },
            { tr (Text::directConnected), juce::String (summary.inputs + summary.outputs) },
            { tr (Text::dropouts), juce::String (summary.lost), summary.lost > 0 },
        });
        return;
    }

    const auto& engine = voice ? controller.voiceCable() : controller.audioEngine();
    const auto isRunning = engine.isRunning();
    const auto rate = isRunning ? engine.sampleRateHz() : voice ? 0.0 : controller.audioState().route().input.sampleRateHz;
    const auto frames = isRunning ? engine.blockFrames() : controller.appSettings().bufferFrames;
    const auto dash = juce::String::charToString (0x2014);
    const auto milliseconds = [&dash, rate] (int count)
    { return rate > 0.0 ? tr (Text::milliseconds, { formatNumber (1000.0 * count / rate, 1) }) : dash; };
    const auto dropouts = isRunning ? engine.counters().dropouts : 0;

    display ({
        { {}, "WASAPI Shared" },
        { {}, rate > 0.0 ? formatRate (rate) : dash },
        { tr (Text::buffer), milliseconds (frames) },
        { tr (voice ? Text::output : Text::pluginLatency), voice ? (isRunning ? formatRate (engine.outputFormat().sampleRateHz) : dash)
                                                                     : milliseconds (controller.chain().latencySamples()) },
        { tr (Text::dropouts), juce::String (dropouts), dropouts > 0 },
    });
}

void StatusBar::resized()
{
    auto area = getLocalBounds().withTrimmedRight (8);
    englishButton.setBounds (area.removeFromRight (30).withSizeKeepingCentre (30, 24));
    area.removeFromRight (10);
    russianButton.setBounds (area.removeFromRight (30).withSizeKeepingCentre (30, 24));
}

void StatusBar::paint (juce::Graphics& g)
{
    const auto font = theme::font (13.0f);
    g.setFont (font);
    auto x = 15;
    const auto write = [this, &g, &font, &x] (const juce::String& text, juce::Colour colour)
    {
        const auto width = juce::GlyphArrangement::getStringWidthInt (font, text) + 2;
        g.setColour (colour);
        g.drawText (text, x, 0, width, getHeight(), juce::Justification::centredLeft, false);
        x += width;
    };

    for (size_t index = 0; index < items.size(); ++index)
    {
        const auto& item = items[index];

        if (index > 0)
        {
            g.setColour (theme::border);
            g.fillRect (x + 14, getHeight() / 2 - 7, 1, 14);
            x += 29;
        }

        if (item.label.isNotEmpty())
        {
            write (item.label, theme::secondaryText);
            x += 12;
        }

        write (item.value, item.isWarning ? theme::warning : index == 1 ? theme::secondaryText : theme::text);
    }

    itemsRight = x;
    g.setColour (theme::disabledText);
    g.drawText ("/", russianButton.getRight(), 0, englishButton.getX() - russianButton.getRight(), getHeight(), juce::Justification::centred, false);
}

void StatusBar::mouseUp (const juce::MouseEvent& event)
{
    if (event.x < itemsRight && getLocalBounds().contains (event.getPosition()) && onDetails)
        onDetails();
}
