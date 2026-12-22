#include "ui/Widgets.h"

#include "app/Strings.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>

GroupPanel::GroupPanel()
{
    setFocusContainerType (FocusContainerType::focusContainer);
}

void GroupPanel::setTitle (const juce::String& text)
{
    if (title != text)
    {
        title = text;
        juce::Component::setTitle (text);
        repaint();
    }
}

juce::MouseCursor GroupPanel::getMouseCursor()
{
    return isOnTitle (getMouseXYRelative()) ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor;
}

void GroupPanel::setLifted (bool shouldBeLifted)
{
    isLifted = shouldBeLifted;
    setBufferedToImage (isLifted); // it only moves
    repaint();
}

void GroupPanel::paint (juce::Graphics& g)
{
    const auto frame = frameArea();
    const auto titleFont = theme::font (14.0f, true);
    const auto titleWidth = juce::GlyphArrangement::getStringWidthInt (titleFont, title);
    g.setColour (theme::panel);
    g.fillRect (frame);
    g.setColour (isLifted ? theme::accent : theme::border);
    g.drawRect (frame);

    const auto gap = juce::Rectangle<int> (frame.getX() + theme::gap - 6, frame.getY(), titleWidth + 12, 1);
    g.setColour (theme::panel);
    g.fillRect (gap);
    g.setColour (theme::text);
    g.setFont (titleFont);
    g.drawText (title, gap.getX() + 6, 0, titleWidth + 4, titleOverhang * 2, juce::Justification::centredLeft, false);
}

PushButton::PushButton (theme::Icon buttonIcon) : icon (buttonIcon)
{
    setMouseClickGrabsKeyboardFocus (false);
}

void PushButton::paintButton (juce::Graphics& g, bool isOver, bool isDown)
{
    if (icon == theme::Icon::none)
    {
        TextButton::paintButton (g, isOver, isDown);
        return;
    }

    getLookAndFeel().drawButtonBackground (g, *this, {}, isOver, isDown);
    constexpr auto iconSize = 16, spacing = 7;
    const auto colour = ! isEnabled() ? theme::disabledText : getToggleState() ? theme::accent : theme::text;
    const auto textWidth = juce::jmin (juce::GlyphArrangement::getStringWidthInt (theme::font(), getButtonText()) + 2,
                                       getWidth() - iconSize - spacing - 12);
    auto area = getLocalBounds().withSizeKeepingCentre (iconSize + spacing + textWidth, getHeight());
    theme::drawIcon (g, icon, area.removeFromLeft (iconSize).toFloat(), colour);
    area.removeFromLeft (spacing);
    g.setColour (colour);
    g.setFont (theme::font());
    g.drawFittedText (getButtonText(), area, juce::Justification::centredLeft, 1, 0.8f);
}

IconButton::IconButton (theme::Icon buttonIcon, juce::Colour normalColour) : Button ({}), icon (buttonIcon), colour (normalColour)
{
    setMouseClickGrabsKeyboardFocus (false);
}

void IconButton::setIcon (theme::Icon newIcon)
{
    if (icon != newIcon)
    {
        icon = newIcon;
        repaint();
    }
}

void IconButton::paintButton (juce::Graphics& g, bool isOver, bool isDown)
{
    if (isOver || isDown)
        g.fillAll (hoverBackground);

    if (hasKeyboardFocus (false))
    {
        g.setColour (theme::accent);
        g.drawRect (getLocalBounds());
    }

    theme::drawIcon (g, icon, getLocalBounds().toFloat().withSizeKeepingCentre (iconSize, iconSize),
                     ! isEnabled() ? theme::disabledText : isOver ? colour.brighter (0.3f) : colour);
}

namespace
{

constexpr auto segmentPitch = 4, segmentWidth = 3;

} // namespace

LevelMeter::LevelMeter()
{
    setMouseCursor (juce::MouseCursor::NormalCursor);
    updateText();
}

void LevelMeter::setPeak (float peak, double seconds)
{
    constexpr auto peakHoldSeconds = 0.4, riseSeconds = 0.07, textSeconds = 0.11;
    constexpr auto fallDbPerSecond = 24.0f;
    const auto current = juce::Decibels::gainToDecibels (peak, silence);
    holdSeconds -= seconds;

    if (current >= peakDb)
    {
        peakDb = current;
        holdSeconds = peakHoldSeconds;
    }
    else if (holdSeconds <= 0.0)
    {
        peakDb = juce::jmax (current, peakDb - fallDbPerSecond * static_cast<float> (seconds));
    }

    shownDb = juce::jmin (peakDb, shownDb + (peakDb - shownDb) * static_cast<float> (1.0 - std::exp (-seconds / riseSeconds)));
    secondsSinceText += seconds;

    if (secondsSinceText >= textSeconds)
        updateText();

    if (const auto segments = litSegments(); segments != shownSegments)
    {
        shownSegments = segments;
        repaint();
    }

    if (peak >= 1.0f && ! hasClipped)
    {
        hasClipped = true;
        setTooltip (tr (Text::clipping));
        repaint();
    }
}

void LevelMeter::updateText()
{
    const auto minus = juce::String::charToString (0x2212);
    const auto text = (shownDb < silence + 0.5f ? minus + juce::String::charToString (0x221e) : juce::String (shownDb, 1).replace ("-", minus)) + " dB";
    secondsSinceText = 0.0;

    // Only what a user can see is worth a repaint.
    if (text != shownText)
    {
        shownText = text;
        repaint();
    }
}

void LevelMeter::resized()
{
    shownSegments = litSegments();
}

void LevelMeter::mouseDown (const juce::MouseEvent&)
{
    hasClipped = false;
    setTooltip ({});
    repaint();
}

juce::Rectangle<int> LevelMeter::barArea() const
{
    constexpr auto valueWidth = 70;
    const auto area = getLocalBounds().withTrimmedRight (valueWidth);
    return area.withSizeKeepingCentre (area.getWidth(), 10);
}

int LevelMeter::litSegments() const
{
    const auto count = static_cast<float> (barArea().getWidth() / segmentPitch);
    return juce::roundToInt (count * juce::jmax (0.0f, 1.0f - shownDb / lowestSegment));
}

void LevelMeter::paint (juce::Graphics& g)
{
    const auto bars = barArea();
    const auto count = bars.getWidth() / segmentPitch;

    for (int index = 0; index < count; ++index)
    {
        const auto level = lowestSegment * (1.0f - (static_cast<float> (index) + 1.0f) / static_cast<float> (count));
        const auto colour = level > -1.0f ? theme::danger : level > -6.0f ? theme::warning : theme::accent.darker (0.25f);
        g.setColour (index < shownSegments ? colour : juce::Colour (0xff2a2a2a));
        g.fillRect (bars.getX() + index * segmentPitch, bars.getY(), segmentWidth, bars.getHeight());
    }

    g.setColour (hasClipped ? theme::danger : theme::secondaryText);
    g.setFont (theme::font (13.0f, hasClipped));
    g.drawText ((hasClipped ? "! " : "") + shownText, getLocalBounds().withLeft (bars.getRight()), juce::Justification::centredRight, false);
}

void drawFormatBadge (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& format)
{
    g.setColour (theme::workArea);
    g.fillRect (area);
    g.setColour (juce::Colour (0xff3a3a3a));
    g.drawRect (area);
    g.setColour (theme::secondaryText);
    g.setFont (theme::font (11.0f));
    g.drawText (format, area, juce::Justification::centred, false);
}

TextLabel::TextLabel (juce::Colour colour, juce::Justification justification)
{
    setFont (theme::font());
    setColour (textColourId, colour);
    setJustificationType (justification);
    setBorderSize ({});
    setInterceptsMouseClicks (false, false);
}

void FadeIn::start()
{
    if (! component.isShowing() || ! theme::animationsAreEnabled())
    {
        component.setAlpha (1.0f);
        return;
    }

    component.setAlpha (0.0f);
    firstFrame = 0.0;
    isRunning = true;
    frames = juce::VBlankAttachment (&component, [this] (double now)
    {
        if (! isRunning)
            return;

        if (firstFrame <= 0.0)
            firstFrame = now;

        constexpr auto fadeSeconds = 0.15;
        const auto progress = juce::jmin (1.0, (now - firstFrame) / fadeSeconds);
        component.setAlpha (static_cast<float> (progress));

        if (progress >= 1.0)
        {
            // The attachment is calling this function, so it is released afterwards.
            isRunning = false;
            juce::MessageManager::callAsync ([self = juce::WeakReference<FadeIn> (this)]
            {
                if (self != nullptr && ! self->isRunning)
                    self->frames = {};
            });
        }
    });
}
