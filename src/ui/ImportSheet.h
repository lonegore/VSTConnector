#pragma once

#include "app/AppController.h"
#include "state/LightHostImport.h"
#include "ui/Sheet.h"

/** Choose a file, look at the preview, create a new profile. Nothing is loaded before that. */
class ImportSheet final : public Sheet, private juce::TableListBoxModel
{
public:
    explicit ImportSheet (AppController& controller, AppController::ProfileUse use = AppController::ProfileUse::cable);

    void refresh() override;
    void resized() override;

    /** Reads the file and shows the preview. */
    void open (const juce::File& file);

private:
    struct Item
    {
        lighthost::Effect effect;
        lighthost::Match match;
        int chosen = -1; // index in match.candidates
    };

    int getNumRows() override { return static_cast<int> (items.size()); }
    void paintRowBackground (juce::Graphics& g, int row, int width, int height, bool isSelected) override;
    void paintCell (juce::Graphics& g, int row, int column, int width, int height, bool isSelected) override;
    juce::Component* refreshComponentForCell (int row, int column, bool isSelected, juce::Component* existing) override;
    juce::String getCellTooltip (int row, int column) override;

    void chooseFile();
    void rematch();
    void createProfile();
    juce::String matchText (const Item& item) const;

    AppController& controller;
    const AppController::ProfileUse use;
    juce::String sourceText;
    juce::String error;
    std::vector<Item> items;
    size_t matchedCatalogSize = 0;

    TextLabel introLabel { theme::secondaryText, juce::Justification::topLeft }, statusLabel { theme::warning, juce::Justification::topLeft };
    TextLabel nameLabel { theme::secondaryText };
    juce::TextEditor nameEditor;
    juce::TableListBox table { {}, this };
    PushButton fileButton { theme::Icon::folder }, createButton, cancelButton;
    std::unique_ptr<juce::FileChooser> chooser;
};
