#include "ui/Widgets.h"

#include "app/Strings.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <cmath>

void RowMotion::paint (juce::Graphics& g, juce::Rectangle<int> bounds, bool selected, bool draggable)
{
    const auto header = bounds.withHeight (height);
    g.fillAll (theme::panel);
    if (selected)
    {
        g.setColour (theme::selectedRow);
        g.fillRect (header);
        g.setColour (theme::accent);
        g.fillRect (header.withWidth (2));
    }
    if (draggable)
        theme::drawIcon (g, theme::Icon::dragHandle, { 3.0f, height * 0.5f - 8.0f, 16.0f, 16.0f }, theme::secondaryText);
    g.setColour (theme::separator);
    g.fillRect (bounds.removeFromBottom (1));
}

int RowMotion::visibleTop (int top, int rowHeight, int contentHeight, int viewportHeight)
{
    return juce::jlimit (0, juce::jmax (0, juce::jmin (contentHeight, viewportHeight) - rowHeight), top);
}

bool RowMotion::scroll (juce::Viewport& viewport, int pointer, double seconds)
{
    constexpr int zone = 32;
    constexpr auto rowsPerSecond = 12.0;
    const auto beyond = pointer < zone ? pointer - zone : juce::jmax (0, pointer - (viewport.getHeight() - zone));
    if (! beyond || ! viewport.getVerticalScrollBar().isVisible())
        return false;
    const auto speed = juce::jlimit (-1.0, 1.0, static_cast<double> (beyond) / zone) * rowsPerSecond * height;
    const auto before = viewport.getViewPositionY();
    viewport.setViewPosition (0, before + juce::roundToInt (speed * seconds));
    return viewport.getViewPositionY() != before;
}

bool RowMotion::approach (double& position, double target, double share)
{
    const auto distance = target - position;
    if (std::abs (distance) < 0.5 || share >= 1.0)
    {
        position = target;
        return false;
    }
    position += distance * share;
    return true;
}

RowMotion::RowMotion (juce::Component& component, std::function<bool (double, double)> step)
    : owner (component), advance (std::move (step)) {}

void RowMotion::start (bool dragging)
{
    if (! owner.isShowing() || (! dragging && ! theme::animationsAreEnabled()))
    {
        if (std::exchange (sliding, false))
            triggerAsyncUpdate();
        advance (0.0, 1.0);
        return;
    }
    if (sliding)
        return;
    sliding = true;
    frames = juce::VBlankAttachment (&owner, [this, last = 0.0] (double now) mutable
    {
        if (! sliding)
            return;
        const auto seconds = last > 0.0 ? juce::jlimit (0.0, 0.05, now - last) : 0.0;
        last = now;
        constexpr auto slideSeconds = 0.065;
        if (! advance (seconds, theme::animationsAreEnabled() ? 1.0 - std::exp (-seconds / slideSeconds) : 1.0))
        {
            sliding = false;
            triggerAsyncUpdate(); // detach after returning from the frame callback
        }
    });
}

void RowMotion::handleAsyncUpdate()
{
    if (! sliding)
        frames = {};
}

TrackSlider::TrackSlider() : Slider (LinearHorizontal, NoTextBox)
{
}

void TrackSlider::mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    if (! isEnabled() || wheel.deltaY == 0)
        return Component::mouseWheelMove (event, wheel);
    if (! wheel.isInertial && ! event.mods.isAnyMouseButtonDown())
        setValue (getValue() + (wheel.deltaY > 0 ? getInterval() : -getInterval()), juce::sendNotificationSync);
}

void TrackSlider::valueChanged()
{
    if (! painted || dragging || ! isShowing() || ! getPeer())
    {
        progress = 1;
        return;
    }
    from = displayed;
    target = getValue();
    progress = 0;
    motion.start (false);
}

void TrackSlider::mouseDrag (const juce::MouseEvent& event)
{
    const juce::ScopedValueSetter<bool> followPointer (dragging, true);
    progress = 1;
    Slider::mouseDrag (event);
    repaint();
}

bool TrackSlider::advance (double seconds, double share)
{
    progress = share >= 1 || ! isShowing() ? 1 : std::min (1.0, progress + seconds / theme::unrollSeconds);
    repaint();
    return progress < 1;
}

void TrackSlider::paint (juce::Graphics& g)
{
    // Silent updates (e.g. selecting a different microphone) replace the current animation.
    if (getValue() != target)
        progress = 1;
    painted = true;
    displayed = progress < 1 ? std::lerp (from, target, theme::easedOut (progress)) : getValue();
    auto& look = getLookAndFeel();
    const auto area = look.getSliderLayout (*this).sliderBounds;
    look.drawLinearSlider (g, area.getX(), area.getY(), area.getWidth(), area.getHeight(),
                           getPositionOfValue (displayed), 0, 0, LinearHorizontal, *this);
}

bool WheelScroll::move (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    if (! bar.isVisible() || juce::approximatelyEqual (wheel.deltaY, 0.0f)
        || event.mods.isAltDown() || event.mods.isCommandDown() || event.mods.isCtrlDown())
        return false;

    const auto current = juce::roundToInt (bar.getCurrentRangeStart());
    if (! motion.active() || current != juce::roundToInt (position))
        position = target = current;

    // Match JUCE's wheel distance, including the list's own row height.
    const auto pixels = wheel.deltaY * 14.0 * bar.getSingleStepSize();
    const auto distance = juce::roundToInt (std::copysign (juce::jmax (1.0, std::abs (pixels)), pixels));
    const auto bottom = juce::roundToInt (bar.getMaximumRangeLimit() - bar.getCurrentRangeSize());
    if ((target > current && distance > 0) || (target < current && distance < 0))
        target = current;
    target = juce::jlimit (0, bottom, target - distance);
    if (target != current || motion.active())
        motion.start (false);
    return true;
}

bool WheelScroll::advance (double share)
{
    if (! bar.isVisible() || juce::roundToInt (bar.getCurrentRangeStart()) != juce::roundToInt (position))
        return false;
    const auto moving = RowMotion::approach (position, target, share);
    if (juce::roundToInt (position) != juce::roundToInt (bar.getCurrentRangeStart()))
        setPosition (juce::roundToInt (position));
    return moving;
}

LiftedRow::LiftedRow (juce::Component& row)
{
    const auto scale = juce::Component::getApproximateScaleFactorForComponent (&row)
                     * static_cast<float> (row.getPeer() != nullptr ? row.getPeer()->getPlatformScaleFactor() : 1.0);
    picture = row.createComponentSnapshot (row.getLocalBounds(), true, scale);
    setSize (row.getWidth() + 2 * margin, row.getHeight() + 2 * margin);
    setInterceptsMouseClicks (false, false);
    setBufferedToImage (true);
}

void LiftedRow::paint (juce::Graphics& g)
{
    const auto card = getLocalBounds().reduced (margin);
    juce::DropShadow (juce::Colours::black.withAlpha (0.7f), margin, { 0, 2 }).drawForRectangle (g, card);
    g.setOpacity (1.0f);
    g.drawImage (picture, card.toFloat());
}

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
    if (getButtonText().isEmpty())
    {
        theme::drawIcon (g, icon, getLocalBounds().toFloat().withSizeKeepingCentre (iconSize, iconSize), colour);
        return;
    }
    const auto textWidth = juce::jmin (juce::GlyphArrangement::getStringWidthInt (theme::font(), getButtonText()) + 2,
                                       getWidth() - iconSize - spacing - 12);
    auto area = getLocalBounds().withSizeKeepingCentre (iconSize + spacing + textWidth, getHeight());
    theme::drawIcon (g, icon, area.removeFromLeft (iconSize).toFloat(), colour);
    area.removeFromLeft (spacing);
    g.setColour (colour);
    g.setFont (theme::font());
    g.drawText (getButtonText(), area, juce::Justification::centredLeft);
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
    if (icon == theme::Icon::power)
        theme::drawControl (g, getLocalBounds(), isOver ? theme::hoverTop : theme::fieldTop,
                            isDown ? theme::workArea : theme::fieldBottom, theme::border);
    else if (isOver || isDown)
        g.fillAll (hoverBackground);

    if (hasKeyboardFocus (false))
    {
        g.setColour (theme::accent);
        g.drawRect (getLocalBounds());
    }

    const auto ink = icon == theme::Icon::power && getToggleState() ? theme::accent : colour;
    theme::drawIcon (g, icon, getLocalBounds().toFloat().withSizeKeepingCentre (iconSize, iconSize),
                     ! isEnabled() ? theme::disabledText : isOver ? ink.brighter (0.3f) : ink);
}

namespace
{

constexpr auto segmentPitch = 4, segmentWidth = 3;

} // namespace

LevelMeter::LevelMeter (Layout placement) : layout (placement)
{
    setMouseCursor (juce::MouseCursor::NormalCursor);
    updateText();
}

void LevelMeter::reset()
{
    peakDb = textPeak = shownDb = silence;
    holdSeconds = 0;
    shownSegments = 0;
    peakSegment = 0;
    clipSeconds = 0.0;
    updateText();
    repaint();
}

void LevelMeter::visibilityChanged()
{
    if (! isShowing())
        clipSeconds = 0.0;
}

void LevelMeter::setPeak (float peak, double seconds, bool clippedBeforePacking)
{
    constexpr auto peakHoldSeconds = 0.4;
    const auto compact = layout == Layout::deviceHeader;
    const auto riseSeconds = compact ? 0.09 : 0.07;
    const auto fallDbPerSecond = compact ? 34.0f : 48.0f;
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

    shownDb = current > shownDb ? shownDb + (current - shownDb) * static_cast<float> (1.0 - std::exp (-seconds / riseSeconds))
                                : juce::jmax (current, shownDb - fallDbPerSecond * static_cast<float> (seconds));
    // Device readouts follow the bar. The peak marker and clip warning still use the raw peak.
    if (layout != Layout::barOnly)
    {
        textPeak = compact ? shownDb : juce::jmax (textPeak, current);
        secondsSinceText += seconds;
        if (secondsSinceText >= (compact ? 0.14 : 0.11))
            updateText();
    }

    const auto segments = litSegments (shownDb);
    const auto marker = juce::roundToInt (litSegments (peakDb));
    if (segments != shownSegments || marker != peakSegment)
    {
        shownSegments = segments;
        peakSegment = marker;
        repaint();
    }

    // A full-scale sample is valid. PCM packing can also hide a genuine overshoot.
    const auto wasClipped = clipSeconds > 0;
    clipSeconds = peak > 1.0f || clippedBeforePacking ? 2.0 : juce::jmax (0.0, clipSeconds - seconds);
    if (wasClipped != (clipSeconds > 0))
        repaint();
}

void LevelMeter::updateText()
{
    if (layout == Layout::barOnly)
        return;
    const auto minus = juce::String::charToString (0x2212);
    const auto text = (textPeak <= silence ? minus + juce::String::charToString (0x221e) : juce::String (textPeak, 1).replace ("-", minus))
                    + (layout == Layout::deviceHeader ? " dB" : " dBFS");
    textPeak = silence;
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
    shownSegments = litSegments (shownDb);
    peakSegment = juce::roundToInt (litSegments (peakDb));
}

void LevelMeter::mouseDown (const juce::MouseEvent&)
{
    clipSeconds = 0.0;
    repaint();
}

juce::String LevelMeter::getTooltip()
{
    if (clipSeconds > 0)
        return tr (Text::clipping);
    const auto hint = juce::SettableTooltipClient::getTooltip();
    if (layout == Layout::deviceHeader)
        return tr (Text::devicePeak) + (hint.isEmpty() ? juce::String() : "\n" + hint);
    return hint;
}

juce::Rectangle<int> LevelMeter::barArea() const
{
    if (layout == Layout::deviceHeader)
        return getLocalBounds().withTrimmedLeft (labelWidth).removeFromBottom (deviceBarHeight);
    const auto valueWidth = layout == Layout::barOnly ? 0 : 88;
    const auto area = getLocalBounds().withTrimmedRight (valueWidth);
    return area.withSizeKeepingCentre (area.getWidth(), 10);
}

float LevelMeter::litSegments (float db) const
{
    const auto count = static_cast<float> (barArea().getWidth() / segmentPitch);
    const auto segments = count * juce::jlimit (0.0f, 1.0f, 1.0f - db / lowestSegment);
    // Fade the leading segment in small steps without repainting for inaudible fluctuations.
    const auto steps = layout == Layout::deviceHeader ? 16.0f : 1.0f;
    return std::round (segments * steps) / steps;
}

void LevelMeter::paint (juce::Graphics& g)
{
    const bool hasClipped = clipSeconds > 0;
    const auto bars = barArea();
    const auto count = bars.getWidth() / segmentPitch;
    constexpr auto gap = segmentPitch - segmentWidth;
    // Share the leftover pixels across the field so the outer insets stay equal.
    const auto width = layout == Layout::deviceHeader ? bars.getWidth() + gap : count * segmentPitch;

    for (int index = 0; index < count; ++index)
    {
        const auto level = lowestSegment * (1.0f - (static_cast<float> (index) + 1.0f) / static_cast<float> (count));
        const auto colour = level > -1.0f ? theme::danger : level > -6.0f ? theme::warning : theme::accent.darker (0.25f);
        const auto fill = shownSegments - static_cast<float> (index);
        const juce::Colour off (0xff2a2a2a);
        g.setColour (index == peakSegment - 1 ? theme::text : off.interpolatedWith (colour, fill));
        const auto x = index * width / count;
        const auto end = (index + 1) * width / count - gap;
        g.fillRect (bars.getX() + x, bars.getY(), end - x, bars.getHeight());
    }

    if (layout == Layout::barOnly)
    {
        if (hasClipped)
        {
            g.setColour (theme::danger);
            g.fillRect (bars.withTrimmedLeft (juce::jmax (0, bars.getWidth() - segmentWidth)));
        }
        return;
    }
    g.setColour (hasClipped ? theme::danger : theme::secondaryText);
    if (layout == Layout::deviceHeader)
    {
        g.setFont (theme::font (11.0f, hasClipped));
        g.drawText (shownText, getLocalBounds().withWidth (labelWidth).withTrimmedBottom (deviceBarSpace), juce::Justification::centred, false);
        return;
    }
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

GroupAnimation::GroupAnimation (juce::Colour background) : fill (background)
{
    setOpaque (true);
    setInterceptsMouseClicks (false, false);
}

void GroupAnimation::finish()
{
    setVisible (false);
    frames = {};
    open = {};
    closed = {};
}

void GroupAnimation::toggle (juce::Viewport& viewport, int headerY, int headerHeight, int bodyHeight, bool expand,
                             const std::function<void()>& change)
{
    finish();
    if (! viewport.isShowing() || viewport.getPeer() == nullptr || ! theme::animationsAreEnabled())
        return change();

    const auto scale = getApproximateScaleFactorForComponent (&viewport) * static_cast<float> (viewport.getPeer()->getPlatformScaleFactor());
    const auto snapshot = [&viewport, scale]
    {
        const juce::Rectangle<int> area (viewport.getMaximumVisibleWidth(), viewport.getHeight());
        return View { viewport.createComponentSnapshot (area, true, scale), area, viewport.getViewPositionY() };
    };

    auto before = snapshot();
    change();
    auto after = snapshot();
    if (before.picture.isNull() || after.picture.isNull())
        return;

    setBounds (getParentComponent()->getLocalArea (&viewport, after.area));
    opens = expand;
    open = opens ? after : before;
    closed = opens ? before : after;
    titleY = headerY;
    splitAt = headerY + headerHeight;
    // Animate only the visible portion, even when the list scrolls to follow the header.
    fullHeight = juce::jlimit (0, bodyHeight, juce::jmax (open.top + open.area.getHeight() - splitAt, open.top - closed.top));
    firstFrame = progress = 0.0;
    setVisible (true);
    frames = juce::VBlankAttachment (this, [this] (double now)
    {
        if (progress >= 1.0)
            return;
        if (firstFrame <= 0.0)
            firstFrame = now;
        progress = juce::jmin (1.0, (now - firstFrame) / theme::unrollSeconds);
        repaint();
        if (progress >= 1.0)
            juce::MessageManager::callAsync ([self = SafePointer<GroupAnimation> (this)]
            {
                if (self && self->progress >= 1.0)
                    self->finish();
            });
    });
}

void GroupAnimation::paint (juce::Graphics& g)
{
    const auto openShare = opens ? theme::easedOut (progress) : 1.0 - theme::easedOut (progress);
    const auto top = closed.top + juce::roundToInt ((open.top - closed.top) * openShare);
    const auto height = juce::roundToInt (fullHeight * openShare);
    const auto draw = [this, &g, top] (const View& view, int from, int to, int movedBy)
    {
        const juce::Graphics::ScopedSaveState state (g);
        if (g.reduceClipRegion (0, from + movedBy - top, getWidth(), to - from))
            g.drawImage (view.picture, view.area.translated (0, view.top + movedBy - top).toFloat());
    };

    g.fillAll (fill);
    draw (closed, 0, splitAt, 0);
    g.setOpacity (static_cast<float> (openShare));
    draw (open, titleY, splitAt, 0);
    g.setOpacity (1.0f);
    draw (open, splitAt, splitAt + height, 0);
    draw (closed, splitAt, splitAt + getHeight() + fullHeight, height);
}

void FadeIn::start()
{
    if (! component.isShowing() || component.getPeer() == nullptr || ! theme::animationsAreEnabled())
    {
        isRunning = false;
        frames = {};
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
