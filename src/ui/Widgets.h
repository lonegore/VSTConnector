#pragma once

#include "ui/Theme.h"

#include <functional>
#include <optional>

/** Shared geometry, drawing and frame clock for sortable rows. */
class RowMotion final : private juce::AsyncUpdater
{
public:
    static constexpr int height = 43;
    static constexpr int dragThreshold = 4;
    static void paint (juce::Graphics&, juce::Rectangle<int> bounds, bool selected, bool draggable = true);
    static int visibleTop (int top, int rowHeight, int contentHeight, int viewportHeight);
    static bool scroll (juce::Viewport&, int pointer, double seconds);
    static bool approach (double& position, double target, double share);

    RowMotion (juce::Component& owner, std::function<bool (double seconds, double share)> advance);
    void start (bool dragging);
    bool active() const { return sliding; }

private:
    void handleAsyncUpdate() override;
    juce::Component& owner;
    std::function<bool (double, double)> advance;
    bool sliding = false;
    juce::VBlankAttachment frames;
};

/** Animate only the displayed position. Audio controls receive the requested value immediately. */
class TrackSlider final : public juce::Slider
{
public:
    TrackSlider();
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void paint (juce::Graphics&) override;
    void mouseDrag (const juce::MouseEvent&) override;

private:
    void valueChanged() override;
    bool advance (double seconds, double share);
    RowMotion motion { *this, [this] (double seconds, double share) { return advance (seconds, share); } };
    double displayed = 0, from = 0, target = 0, progress = 1;
    bool painted = false, dragging = false;
};

// The parent handles wheel animation. Leave dragging and clicks to JUCE.
class PanelScrollBar final : public juce::ScrollBar
{
public:
    PanelScrollBar() : ScrollBar (true) {}
    void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
    {
        juce::Component::mouseWheelMove (event, wheel);
    }
};

/** Accumulate wheel steps while the viewport catches up. Dragging the scrollbar takes priority. */
class WheelScroll final
{
public:
    explicit WheelScroll (juce::Viewport& view)
        : WheelScroll (view, view.getVerticalScrollBar(), [&view] (int y) { view.setViewPosition (view.getViewPositionX(), y); }) {}
    WheelScroll (juce::Component& owner, juce::ScrollBar& vertical, std::function<void (int)> scroll)
        : bar (vertical), setPosition (std::move (scroll)), motion (owner, [this] (double, double share) { return advance (share); }) {}
    bool move (const juce::MouseEvent&, const juce::MouseWheelDetails&);
    void cancel() { target = juce::roundToInt (position = bar.getCurrentRangeStart()); }

private:
    bool advance (double share);
    juce::ScrollBar& bar;
    std::function<void (int)> setPosition;
    double position = 0.0;
    int target = 0;
    RowMotion motion;
};

// Intercept wheel events before ListBox's private viewport. JUCE still handles selection and drag.
struct WheelRow : juce::Component
{
    explicit WheelRow (WheelScroll& motion) : scroll (motion) {}
    void mouseDown (const juce::MouseEvent& e) override { getParentComponent()->mouseDown (e); }
    void mouseUp (const juce::MouseEvent& e) override { getParentComponent()->mouseUp (e); }
    void mouseDrag (const juce::MouseEvent& e) override { getParentComponent()->mouseDrag (e); }
    void mouseDoubleClick (const juce::MouseEvent& e) override { getParentComponent()->mouseDoubleClick (e); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (! scroll.move (e, wheel)) juce::Component::mouseWheelMove (e, wheel);
    }
private:
    WheelScroll& scroll;
};

struct SmoothViewport final : juce::Viewport
{
    SmoothViewport()
    {
        recreateScrollbars();
        scroll.emplace (*this);
    }
    juce::ScrollBar* createScrollBarComponent (bool vertical) override
    {
        if (vertical) return new PanelScrollBar();
        return new juce::ScrollBar (false);
    }
    std::optional<WheelScroll> scroll;
    void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
    {
        if (event.eventComponent == this && ! scroll->move (event, wheel))
            juce::Viewport::mouseWheelMove (event, wheel);
    }
};

/** A snapshot shared by both sortable lists. The shadow sits outside the selection stripe. */
class LiftedRow final : public juce::Component
{
public:
    explicit LiftedRow (juce::Component& row);
    void moveTo (int x, int y) { setTopLeftPosition (x - margin, y - margin); }
    void paint (juce::Graphics& g) override;

private:
    static constexpr int margin = 10;
    juce::Image picture;
};

/** A frame whose title sits in a gap of its upper edge. Children are placed in contentArea(). */
class GroupPanel : public juce::Component
{
public:
    GroupPanel();

    void setTitle (const juce::String& text);
    void paint (juce::Graphics& g) override;

    /** The strip with the title, by which the panel can be moved. */
    bool isOnTitle (juce::Point<int> position) const { return getLocalBounds().contains (position) && position.y < titleOverhang * 2; }
    juce::MouseCursor getMouseCursor() override;

    /** Shown while the panel follows the mouse. */
    void setLifted (bool shouldBeLifted);

    static constexpr int titleOverhang = 10; // the part of the title above the frame

protected:
    juce::Rectangle<int> frameArea() const { return getLocalBounds().withTrimmedTop (titleOverhang); }
    juce::Rectangle<int> contentArea() const { return frameArea().reduced (theme::gap, 0); }

private:
    juce::String title;
    bool isLifted = false;
};

/** A standard button with an optional icon. Clicking it does not move the keyboard focus. */
class PushButton : public juce::TextButton
{
public:
    explicit PushButton (theme::Icon buttonIcon = theme::Icon::none);
    void paintButton (juce::Graphics& g, bool isOver, bool isDown) override;

private:
    theme::Icon icon;
};

/** A compact icon button, framed for the per-device power switch. */
class IconButton : public juce::Button
{
public:
    explicit IconButton (theme::Icon buttonIcon, juce::Colour normalColour = theme::secondaryText);
    void setIcon (theme::Icon newIcon);
    void paintButton (juce::Graphics& g, bool isOver, bool isDown) override;

    juce::Colour hoverBackground = theme::hoverTop;
    float iconSize = 16.0f;

private:
    theme::Icon icon;
    juce::Colour colour;
};

/** A segmented peak meter with its value in dBFS. Click to dismiss a recent overload early.

    The display glides to a new peak and holds it for a moment, so that the number can be read.
    Clipping is reported at once. The number reaches further down than the segments: otherwise a
    quiet room would flicker between its noise level and silence.
*/
class LevelMeter final : public juce::Component, public juce::SettableTooltipClient
{
public:
    enum class Layout { standard, deviceHeader, barOnly };
    explicit LevelMeter (Layout layout = Layout::standard);
    static constexpr int deviceLabelWidth = 65;
    static constexpr int deviceBarHeight = 3, deviceBarSpace = 2 + deviceBarHeight;
    void setHeaderLabelWidth (int width) { labelWidth = width; resized(); }

    /** The highest sample since the last call. Call at a steady rate. */
    void setPeak (float peak, double secondsSinceLastCall, bool clippedBeforePacking = false);
    void visibilityChanged() override;
    void reset();

    float levelDb() const noexcept { return shownDb; }
    float heldPeakDb() const noexcept { return peakDb; }
    const juce::String& valueText() const noexcept { return shownText; }

    bool hitTest (int x, int y) override
    {
        if (layout == Layout::deviceHeader && (x >= labelWidth || y >= getHeight() - deviceBarSpace))
            return false;
        // Cable rows handle ordinary clicks; the red reading can still be dismissed.
        return clipSeconds > 0 || Component::hitTest (x, y);
    }
    void paint (juce::Graphics& g) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    juce::String getTooltip() override;

    static constexpr float silence = -90.0f;

private:
    static constexpr float lowestSegment = -60.0f;
    const Layout layout;
    int labelWidth = deviceLabelWidth;

    juce::Rectangle<int> barArea() const;
    float litSegments (float db) const;
    void updateText();

    float peakDb = silence; // held, then falling
    float textPeak = silence;
    float shownDb = silence;
    double holdSeconds = 0.0;
    double secondsSinceText = 0.0;
    float shownSegments = 0.0f;
    int peakSegment = 0;
    juce::String shownText;
    double clipSeconds = 0.0;
};

/** The format of a plugin in a thin frame. */
void drawFormatBadge (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& format);

/** Animates a section of a scrolling list. The real controls move only once. */
class GroupAnimation final : public juce::Component
{
public:
    explicit GroupAnimation (juce::Colour background);
    void toggle (juce::Viewport& viewport, int headerY, int headerHeight, int bodyHeight, bool expand,
                 const std::function<void()>& change);
    void finish();
    void paint (juce::Graphics& g) override;

private:
    struct View
    {
        juce::Image picture;
        juce::Rectangle<int> area;
        int top = 0;
    };

    View open, closed;
    juce::Colour fill;
    bool opens = false;
    int titleY = 0, splitAt = 0, fullHeight = 0;
    double firstFrame = 0.0, progress = 0.0;
    juce::VBlankAttachment frames;
};

/** Lets a component appear smoothly wherever it is shown anew. */
class FadeIn final
{
public:
    explicit FadeIn (juce::Component& componentToShow) : component (componentToShow) {}
    void start();

private:
    juce::Component& component;
    juce::VBlankAttachment frames;
    double firstFrame = 0.0;
    bool isRunning = false;

    JUCE_DECLARE_WEAK_REFERENCEABLE (FadeIn)
};

/** Shows the tooltips of a window right below what they explain, wherever the mouse is. */
class Tooltips final : public juce::TooltipWindow
{
public:
    explicit Tooltips (juce::Component& window) : TooltipWindow (&window, 600) {}

    void visibilityChanged() override { appear(); }
    void moved() override { appear(); }

private:
    void appear()
    {
        if (isVisible())
            fade.start();
    }

    FadeIn fade { *this };
};

/** Plain text in the standard font. */
class TextLabel final : public juce::Label
{
public:
    explicit TextLabel (juce::Colour colour = theme::text, juce::Justification justification = juce::Justification::centredLeft);
};
