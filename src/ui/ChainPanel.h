#pragma once

#include "app/AppController.h"
#include "ui/NoticeBox.h"

#include <map>
#include <optional>

/** The effects from top to bottom and the current notice below them.

    A row follows the mouse while the others slide out of its way. The chain itself changes once,
    when the row is dropped. Every other change of the order slides as well.
*/
class ChainPanel final : public GroupPanel,
                         public juce::DragAndDropTarget, // public: JUCE finds it with a dynamic_cast
                         private juce::ListBoxModel
{
public:
    explicit ChainPanel (AppController& controller);
    ChainPanel (AppController&, ChainController&, AppController::Page);
    explicit ChainPanel (ChainController& draft);
    ~ChainPanel() override;

    void refresh();
    void clearSelection();
    void selectEffect (const juce::String& id);
    juce::MouseCursor getMouseCursor() override;
    void resized() override;
    void paint (juce::Graphics& g) override;

    /** What a dragged catalogue entry carries: the plugin description as XML. */
    static juce::var describePlugin (const juce::PluginDescription& plugin);

    /** For catalogue entries only; the rows of the chain are moved without JUCE's drag and drop. */
    bool isInterestedInDragSource (const SourceDetails& details) override;
    void itemDragMove (const SourceDetails& details) override;
    void itemDragExit (const SourceDetails& details) override;
    void itemDropped (const SourceDetails& details) override;

    static constexpr int rowHeight = RowMotion::height;
    static constexpr int embeddedHeader = 36;

private:
    class Row;
    class List;

    int getNumRows() override { return controller.chain().size(); }
    void paintListBoxItem (int, juce::Graphics&, int, int, bool) override {}
    juce::Component* refreshComponentForRow (int row, bool isSelected, juce::Component* existing) override;
    juce::String getNameForRow (int row) override;
    void returnKeyPressed (int row) override;
    void deleteKeyPressed (int row) override;
    void selectedRowsChanged (int) override { placeRows(); }
    void listWasScrolled() override { placeRows(); }
    void paintOverChildren (juce::Graphics& g) override;

    int insertionIndexAt (juce::Point<int> position) const;
    void setInsertionIndex (int index);
    void showMenu (int row);
    void moveSelected (int distance);

    void beginDrag (Row& row, int grabbedAt);
    void dragTo (int pointerInList);
    void endDrag (bool move);
    int dropIndex() const;

    double restingPosition (int row) const;
    void updatePositions();
    void placeRows();
    bool slide (double seconds, double share);
    void startSliding();

    ChainController& controller;
    TextLabel countLabel { theme::secondaryText };
    juce::ToggleButton bypassAllButton;
    TextLabel emptyLabel { theme::secondaryText, juce::Justification::centred };
    std::unique_ptr<List> list;
    std::unique_ptr<NoticeBox> noticeBox;
    int insertionIndex = -1;

    struct Drag
    {
        juce::String id;
        int grabbedAt = 0; // distance of the pointer from the top of the row
        int pointer = 0;   // relative to the list
        double top = 0.0;  // of the row, relative to the scrolled content
    };

    std::optional<Drag> drag;
    std::unique_ptr<LiftedRow> liftedRow;
    std::map<juce::String, double> positions; // where each effect is shown now
    RowMotion motion { *this, [this] (double seconds, double share) { return slide (seconds, share); } };

    juce::Rectangle<int> footer;
};
