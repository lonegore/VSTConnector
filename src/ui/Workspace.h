#pragma once

#include "ui/Widgets.h"

#include <array>
#include <optional>

/** A page's panels in up to three columns. A panel is moved by its title.

    While it follows the mouse, the others already slide to where they would be after dropping it.
    A column that does not fit into the window scrolls on its own.
*/
class Workspace final : public juce::Component, private juce::ScrollBar::Listener
{
public:
    struct Item
    {
        GroupPanel* panel;
        const char* name;  // in the stored arrangement
        int width;         // 0: takes what the other columns leave
        int minimumHeight;
        bool growsInHeight;
    };

    static constexpr int maxColumns = 3;

    /** The panels of each column from top to bottom, as indices of the items. */
    using Columns = std::vector<std::vector<int>>;

    Workspace (std::vector<Item> panels, const juce::String& standardArrangement, int columnLimit = maxColumns);
    ~Workspace() override;

    /** The user has arranged the panels differently. */
    std::function<void()> onArranged;

    /** The columns separated by "|", the panels by ",". Anything incomplete gives the standard one. */
    void setArrangement (const juce::String& text);
    juce::String arrangement() const { return toText (columns); }
    void restoreStandard();
    void setPanelHeight (GroupPanel&, int);

    /** Puts the panel that is being dragged back. False if there is none. */
    bool cancelDrag();

    void resized() override;
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& event) override;
    void mouseDrag (const juce::MouseEvent& event) override;
    void mouseUp (const juce::MouseEvent& event) override;
    void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override;

    static constexpr int scrollBarSpace = 12; // to the right of the last column

private:
    struct Geometry
    {
        std::vector<juce::Rectangle<int>> slots;
        std::vector<juce::Rectangle<int>> columns;
        std::vector<int> contentHeights;
    };

    struct Drag
    {
        int item = 0;
        juce::Point<int> grabbedAt; // relative to the panel
        bool hasStarted = false;
        Columns before;
    };

    std::optional<Columns> parse (const juce::String& text) const;
    juce::String toText (const Columns& arrangement) const;
    Geometry arrange (const Columns& arrangement, const std::array<int, maxColumns>& offsets) const;

    std::vector<Columns> possibilities (int item) const;
    double distanceTo (const Columns& arrangement, int item) const;
    void moveDragged (juce::Point<int> pointer);
    void endDrag();
    void use (Columns arrangement);

    void updateSlots();
    void startSliding();
    void slide (double seconds);
    void setScroll (int column, int offset);
    void scrollBarMoved (juce::ScrollBar* bar, double start) override;

    std::vector<Item> items;
    const size_t columnLimit;
    const Columns standard;
    Columns columns;
    Geometry geometry;
    std::array<int, maxColumns> scroll {};
    std::array<PanelScrollBar, maxColumns> scrollBars;
    std::array<std::optional<WheelScroll>, maxColumns> wheels;
    std::vector<juce::Rectangle<float>> shown; // where each panel is now, on its way to its slot
    std::optional<Drag> drag;

    juce::VBlankAttachment frames;
    bool isSliding = false;
    double lastFrame = 0.0;

    JUCE_DECLARE_NON_COPYABLE (Workspace)
};
