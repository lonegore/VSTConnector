#include "ui/NoticeBox.h"

#include "app/Strings.h"

NoticeBox::NoticeBox (AppController& appController) : controller (appController)
{
    addAndMakeVisible (actionButton);
    addAndMakeVisible (closeButton);
    actionButton.onClick = [this] { controller.runNoticeAction(); };
    closeButton.onClick = [this] { controller.dismissNotice(); };
    closeButton.iconSize = 13.0f;
}

void NoticeBox::refresh()
{
    const auto& notice = controller.notice();
    setVisible (notice.has_value());

    if (! notice.has_value())
        return;

    text = notice->text;
    colour = notice->isError ? theme::danger : notice->isConfirmation ? theme::accent : theme::warning;
    setTooltip (text);
    closeButton.setTitle (tr (Text::dismiss));
    closeButton.setTooltip (tr (Text::dismiss));

    switch (notice->action)
    {
        case AppController::NoticeAction::none:              actionButton.setButtonText ({}); break;
        case AppController::NoticeAction::start:             actionButton.setButtonText (tr (Text::start)); break;
        case AppController::NoticeAction::startAnyway:       actionButton.setButtonText (tr (Text::startAnyway)); break;
        case AppController::NoticeAction::loadPlugins:       actionButton.setButtonText (tr (Text::retryEffect)); break;
        case AppController::NoticeAction::repairMicrophones: actionButton.setButtonText (tr (Text::captureRepair)); break;
    }

    actionButton.setVisible (notice->action != AppController::NoticeAction::none);
    resized();
    repaint();
}

int NoticeBox::heightFor (int width) const
{
    juce::TextLayout layout;
    layout.createLayout (attributedText(), static_cast<float> (textArea (width, 1000).getWidth()));
    return juce::jlimit (44, 120, static_cast<int> (std::ceil (layout.getHeight())) + 18);
}

void NoticeBox::resized()
{
    auto area = getLocalBounds().reduced (8, 0);
    closeButton.setBounds (area.removeFromRight (24).withSizeKeepingCentre (24, 24));
    actionButton.setBounds (area.removeFromRight (buttonWidth()).withSizeKeepingCentre (buttonWidth(), 27).translated (-6, 0));
}

void NoticeBox::paint (juce::Graphics& g)
{
    theme::drawControl (g, getLocalBounds(), theme::fieldBottom, theme::fieldBottom, theme::border);
    g.setColour (colour);
    g.fillRect (0, 0, 3, getHeight());
    const auto area = textArea (getWidth(), getHeight()).toFloat();
    juce::TextLayout layout;
    layout.createLayout (attributedText(), area.getWidth());
    layout.draw (g, area.withTrimmedTop (juce::jmax (0.0f, (area.getHeight() - layout.getHeight()) * 0.5f)));
}

int NoticeBox::buttonWidth() const
{
    return actionButton.isVisible() ? juce::GlyphArrangement::getStringWidthInt (theme::font(), actionButton.getButtonText()) + 26 : 0;
}

juce::Rectangle<int> NoticeBox::textArea (int width, int height) const
{
    return juce::Rectangle<int> (width, height).withTrimmedLeft (14).withTrimmedRight (46 + buttonWidth()).reduced (0, 6);
}

juce::AttributedString NoticeBox::attributedText() const
{
    juce::AttributedString result;
    result.append (text, theme::font (13.0f), theme::text);
    return result;
}
