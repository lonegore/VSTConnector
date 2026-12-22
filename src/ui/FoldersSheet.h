#pragma once

#include "app/AppController.h"
#include "ui/Sheet.h"

/** The plugin folders and the files that could not be checked. */
class FoldersSheet final : public Sheet, private juce::ListBoxModel
{
public:
    explicit FoldersSheet (AppController& controller);

    void refresh() override;
    void resized() override;

private:
    /** The second list. The first one is this class itself. */
    class ReportModel final : public juce::ListBoxModel
    {
    public:
        explicit ReportModel (FoldersSheet& owner) : sheet (owner) {}
        int getNumRows() override { return static_cast<int> (sheet.problems.size()); }
        void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isSelected) override;
        void selectedRowsChanged (int) override { sheet.updateButtons(); }
        juce::String getTooltipForRow (int row) override;
        juce::String getNameForRow (int row) override { return getTooltipForRow (row); }

    private:
        FoldersSheet& sheet;
    };

    int getNumRows() override { return static_cast<int> (folders().size()); }
    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isSelected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent& event) override;
    void returnKeyPressed (int row) override { toggle (row); }
    void deleteKeyPressed (int) override { removeSelected(); }
    void selectedRowsChanged (int) override { updateButtons(); }
    juce::String getTooltipForRow (int row) override;
    juce::String getNameForRow (int row) override { return getTooltipForRow (row); }

    const std::vector<PluginFolder>& folders() const { return controller.appSettings().folders; }
    void toggle (int row);
    void removeSelected();
    void addFolder();
    void updateButtons();

    AppController& controller;
    ReportModel reportModel { *this };
    std::vector<ScannedModule> problems;
    TextLabel warningLabel { theme::secondaryText, juce::Justification::topLeft }, reportHeading, emptyLabel { theme::secondaryText };
    juce::ListBox folderList { {}, this };
    juce::ListBox reportList { {}, &reportModel };
    PushButton addButton, removeButton, restoreButton, retryButton, fullScanButton, closeButton;
    std::unique_ptr<juce::FileChooser> chooser;
};
