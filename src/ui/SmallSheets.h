#pragma once

#include "app/AppController.h"
#include "app/Strings.h"
#include "ui/Sheet.h"
#include "ui/DropDown.h"

/** Asks for the name of a profile. */
class NameSheet final : public Sheet
{
public:
    NameSheet (Text heading, Text confirmation, const juce::String& initialName, std::function<void (const juce::String&)> accept,
               Text prompt = Text::profileName);

    void refresh() override;
    void resized() override;

private:
    void accept();

    Text headingText, confirmText, promptText;
    std::function<void (const juce::String&)> onAccept;
    TextLabel label { theme::secondaryText };
    juce::TextEditor editor;
    PushButton confirmButton, cancelButton;
};

/** A question with one confirming button. */
class QuestionSheet final : public Sheet
{
public:
    QuestionSheet (Text heading, juce::String question, Text confirmation, std::function<void()> accept);

    void refresh() override;
    void resized() override;

private:
    Text headingText, confirmText;
    juce::String question;
    TextLabel label;
    PushButton confirmButton, cancelButton;
};

/** After an interrupted run: load nothing, leave out one effect, or load everything. */
class SafeStartSheet final : public Sheet
{
public:
    explicit SafeStartSheet (AppController& controller);

    void refresh() override;
    void resized() override;
    bool canBeDismissed() const override { return false; }

private:
    AppController& controller;
    TextLabel label;
    PushButton withoutButton, disableButton, normalButton;
};

/** The numbers behind the status bar. The line under the mouse is explained below them. */
class DetailsSheet final : public Sheet, private juce::Timer
{
public:
    explicit DetailsSheet (AppController& controller, AppController::Page page = AppController::Page::cable);

    void refresh() override;
    void resized() override;
    void paint (juce::Graphics& g) override;

    void mouseMove (const juce::MouseEvent& event) override { pointAt (event.getPosition()); }
    void mouseExit (const juce::MouseEvent&) override { pointAt ({ -1, -1 }); }

private:
    struct Line
    {
        Text name, hint;
        juce::String value;
    };

    void timerCallback() override { refresh(); }
    std::vector<Line> cableLines() const;
    std::vector<Line> directLines() const;
    std::vector<Line> virtualLines();
    DropDown scope;
    juce::Rectangle<int> lineArea (int index) const;
    void pointAt (juce::Point<int> position);

    AppController& controller;
    const bool direct, voice, virtualCable;
    std::vector<Line> lines;
    int pointedLine = -1;
    TextLabel hint { theme::secondaryText, juce::Justification::topLeft };
    FadeIn hintFade { hint };
    PushButton resetButton, checkButton, closeButton;
};
