#include "ui/Theme.h"
#include "ui/Widgets.h"
#include "app/Strings.h"

#include <windows.h>

namespace theme
{

juce::Button* LookAndFeel::createDocumentWindowButton (int type)
{
    const bool close = type == juce::DocumentWindow::closeButton;
    if (! close && type != juce::DocumentWindow::minimiseButton)
        return nullptr;
    auto* button = new IconButton (close ? Icon::close : Icon::minimise);
    if (close)
        button->hoverBackground = juce::Colour (0xffa83232);
    button->setTitle (close ? tr (Text::close) : currentLanguage() == Language::russian ? "Свернуть" : "Minimise");
    button->setTooltip (button->getTitle());
    return button;
}

void LookAndFeel::positionDocumentWindowButtons (juce::DocumentWindow&, int x, int y, int w, int h,
                                                 juce::Button* minimise, juce::Button*, juce::Button* close, bool)
{
    juce::Rectangle<int> bar (x, y, w, h);
    const int width = juce::jmin (41, w / 3);
    for (auto* button : { close, minimise })
        if (button)
        {
            button->setVisible (h > 0);
            button->setBounds (bar.removeFromRight (width));
        }
}

void LookAndFeel::drawDocumentWindowTitleBar (juce::DocumentWindow& window, juce::Graphics& g, int w, int h,
                                              int, int, const juce::Image*, bool)
{
    if (h <= 0) return;
    g.fillAll (background);
    g.setColour (separator);
    g.fillRect (0, h - 1, w, 1);
    const auto area = juce::Rectangle<int> (0, 0, w - 2 * juce::jmin (41, w / 3), h).reduced (9, 0);
    const auto face = font (14.0f, true);
    g.setFont (face);
    g.setColour (window.isActiveWindow() ? juce::Colours::white : secondaryText);
    if (area.getWidth() > 0)
        g.drawText (shortenedInMiddle (window.getName(), face, area.getWidth()), area, juce::Justification::centredLeft);
}

namespace
{

constexpr auto tooltipWidth = 360.0f;

juce::TextLayout layoutTooltip (const juce::String& tip)
{
    juce::AttributedString string;
    string.append (tip, font (13.0f), theme::text);
    string.setWordWrap (juce::AttributedString::WordWrap::byWord);
    juce::TextLayout layout;
    layout.createLayout (string, tooltipWidth);
    return layout;
}

/** Icons are designed on a 16 x 16 grid. */
juce::Path iconOutline (Icon icon)
{
    juce::Path path;
    const auto line = [&path] (float x1, float y1, float x2, float y2)
    {
        path.startNewSubPath (x1, y1);
        path.lineTo (x2, y2);
    };

    switch (icon)
    {
        case Icon::search:
            path.addEllipse (2.0f, 2.0f, 9.0f, 9.0f);
            line (9.7f, 9.7f, 14.0f, 14.0f);
            break;

        case Icon::sliders:
            for (const auto& [y, knob] : { std::pair (4.0f, 10.5f), std::pair (8.0f, 5.0f), std::pair (12.0f, 9.0f) })
            {
                line (1.5f, y, knob - 1.5f, y);
                line (knob + 1.5f, y, 14.5f, y);
                path.addEllipse (knob - 1.5f, y - 1.5f, 3.0f, 3.0f);
            }
            break;

        case Icon::folder:
            path.startNewSubPath (1.5f, 12.8f);
            path.lineTo (1.5f, 3.2f);
            path.lineTo (6.0f, 3.2f);
            path.lineTo (7.6f, 5.0f);
            path.lineTo (14.5f, 5.0f);
            path.lineTo (14.5f, 12.8f);
            path.closeSubPath();
            break;

        case Icon::save:
            path.startNewSubPath (2, 2);
            path.lineTo (11, 2);
            path.lineTo (14, 5);
            path.lineTo (14, 14);
            path.lineTo (2, 14);
            path.closeSubPath();
            path.addRectangle (5.0f, 2.0f, 5.0f, 4.0f);
            path.addRectangle (5.0f, 9.0f, 6.0f, 5.0f);
            break;

        case Icon::refresh:
            path.addCentredArc (8.0f, 8.0f, 5.6f, 5.6f, 0.0f, -1.2f, 1.2f, true);
            path.addCentredArc (8.0f, 8.0f, 5.6f, 5.6f, 0.0f, 1.94f, 4.34f, true);
            line (13.6f, 2.6f, 13.3f, 6.1f);
            line (13.3f, 6.1f, 9.9f, 5.7f);
            line (2.4f, 13.4f, 2.7f, 9.9f);
            line (2.7f, 9.9f, 6.1f, 10.3f);
            break;

        case Icon::headphones:
            path.addCentredArc (8.0f, 8.5f, 6.0f, 6.0f, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
            path.addRoundedRectangle (2.0f, 8.6f, 3.0f, 5.2f, 1.0f);
            path.addRoundedRectangle (11.0f, 8.6f, 3.0f, 5.2f, 1.0f);
            break;

        case Icon::microphoneOff:
            path.addRoundedRectangle (6.0f, 1.5f, 4.0f, 7.5f, 2.0f);
            path.addCentredArc (8.0f, 7.0f, 4.7f, 4.7f, 0.0f, juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi * 3.0f, true);
            line (8.0f, 11.8f, 8.0f, 14.5f);
            line (5.5f, 14.5f, 10.5f, 14.5f);
            line (2.2f, 1.8f, 13.8f, 14.0f);
            break;

        case Icon::cableOff:
            line (11.5f, 1.0f, 11.5f, 4.5f);
            path.addRoundedRectangle (9.5f, 4.5f, 4.0f, 4.5f, 0.8f);
            path.startNewSubPath (11.5f, 9.0f);
            path.lineTo (11.5f, 10.4f);
            path.cubicTo (11.5f, 16.0f, 3.0f, 16.0f, 3.0f, 10.4f);
            path.lineTo (3.0f, 7.5f);
            line (1.8f, 1.8f, 14.0f, 14.0f);
            break;

        case Icon::power:
            path.addCentredArc (8.0f, 8.5f, 6.6f, 6.6f, 0.0f, 0.62f, juce::MathConstants<float>::twoPi - 0.62f, true);
            line (8.0f, 0.5f, 8.0f, 7.5f);
            break;

        case Icon::plus:
            line (8.0f, 3.0f, 8.0f, 13.0f);
            line (3.0f, 8.0f, 13.0f, 8.0f);
            break;

        case Icon::chevronRight:
            path.startNewSubPath (6.0f, 4.0f);
            path.lineTo (10.0f, 8.0f);
            path.lineTo (6.0f, 12.0f);
            break;

        case Icon::chevronDown:
            path.startNewSubPath (4.0f, 6.0f);
            path.lineTo (8.0f, 10.0f);
            path.lineTo (12.0f, 6.0f);
            break;

        case Icon::arrowDown:
            line (8.0f, 2.5f, 8.0f, 13.0f);
            path.startNewSubPath (5.0f, 10.0f);
            path.lineTo (8.0f, 13.2f);
            path.lineTo (11.0f, 10.0f);
            break;

        case Icon::minimise:
            line (3.5f, 8.0f, 12.5f, 8.0f);
            break;

        case Icon::maximise:
            path.addRectangle (3.5f, 3.5f, 9.0f, 9.0f);
            break;

        case Icon::restore:
            path.addRectangle (3.0f, 5.5f, 7.5f, 7.5f);
            path.startNewSubPath (5.5f, 5.5f);
            path.lineTo (5.5f, 3.0f);
            path.lineTo (13.0f, 3.0f);
            path.lineTo (13.0f, 10.5f);
            path.lineTo (10.5f, 10.5f);
            break;

        case Icon::close:
            line (3.8f, 3.8f, 12.2f, 12.2f);
            line (12.2f, 3.8f, 3.8f, 12.2f);
            break;

        case Icon::none:
        case Icon::dots:
        case Icon::dragHandle:
            break;
    }

    return path;
}

} // namespace

juce::Font font (float pixels, bool bold)
{
    return juce::Font (juce::FontOptions ("Segoe UI", bold ? "Bold" : "Regular", pixels).withPointHeight (pixels));
}

void drawIcon (juce::Graphics& g, Icon icon, juce::Rectangle<float> area, juce::Colour colour)
{
    g.setColour (colour);
    const auto scale = juce::jmin (area.getWidth(), area.getHeight()) / 16.0f;
    const auto transform = juce::AffineTransform::scale (scale).translated (area.getCentreX() - 8.0f * scale, area.getCentreY() - 8.0f * scale);

    if (icon == Icon::dots || icon == Icon::dragHandle)
    {
        juce::Path dots;

        if (icon == Icon::dots)
            for (const auto x : { 2.6f, 8.0f, 13.4f })
                dots.addEllipse (x - 1.4f, 6.6f, 2.8f, 2.8f);
        else
            for (const auto y : { 2.5f, 6.2f, 9.9f, 13.6f })
                for (const auto x : { 5.5f, 10.0f })
                    dots.addRectangle (x - 0.9f, y - 0.9f, 1.8f, 1.8f);

        g.fillPath (dots, transform);
        return;
    }

    const auto thickness = icon == Icon::power ? 1.7f : 1.25f;
    g.strokePath (iconOutline (icon), juce::PathStrokeType (thickness, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), transform);
}

void drawControl (juce::Graphics& g, juce::Rectangle<int> area, juce::Colour top, juce::Colour bottom, juce::Colour outline)
{
    g.setGradientFill (juce::ColourGradient::vertical (top, static_cast<float> (area.getY()), bottom, static_cast<float> (area.getBottom())));
    g.fillRect (area);
    g.setColour (outline);
    g.drawRect (area, 1);
}

static void fillSquare (juce::Graphics& g, juce::Rectangle<float> area, bool isOn, juce::Colour colour)
{
    const auto top = isOn ? colour : juce::Colour (0xff4a4a4a);
    const auto bottom = isOn ? colour.darker (0.45f) : juce::Colour (0xff353535);
    g.setGradientFill (juce::ColourGradient::vertical (top, area.getY(), bottom, area.getBottom()));
    g.fillRect (area);
}

void drawSquare (juce::Graphics& g, juce::Rectangle<float> area, bool isOn, juce::Colour colour)
{
    fillSquare (g, area, isOn, colour);
    g.setColour (juce::Colours::black.withAlpha (0.8f));
    g.drawRect (area.expanded (1.0f), 1.0f);
}

juce::String shortenedInMiddle (const juce::String& name, const juce::Font& usedFont, int width)
{
    const auto fits = [&usedFont, width] (const juce::String& candidate)
    { return juce::GlyphArrangement::getStringWidthInt (usedFont, candidate) <= width; };

    if (fits (name))
        return name;

    const auto ellipsis = juce::String::charToString (0x2026);

    for (auto kept = name.length() - 1; kept > 2; --kept)
    {
        const auto tail = kept / 2;
        const auto candidate = name.substring (0, kept - tail).trimEnd() + ellipsis + name.getLastCharacters (tail).trimStart();

        if (fits (candidate))
            return candidate;
    }

    return ellipsis;
}

juce::String wrapMetrics (const juce::String& metrics, const juce::Font& usedFont, int width)
{
    const auto fits = [&] (const juce::String& line) { return juce::GlyphArrangement::getStringWidthInt (usedFont, line) <= width; };
    if (metrics.isEmpty() || fits (metrics))
        return metrics;

    const auto divider = juce::String::fromUTF8 (" · ");
    for (auto split = metrics.lastIndexOf (divider); split > 0; split = metrics.substring (0, split).lastIndexOf (divider))
        if (fits (metrics.substring (0, split)))
            return metrics.substring (0, split) + "\n" + metrics.substring (split + divider.length());
    return metrics;
}

bool animationsAreEnabled()
{
    BOOL enabled = TRUE;
    SystemParametersInfoW (SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0);
    return enabled != FALSE;
}

LookAndFeel::LookAndFeel()
{
    setDefaultSansSerifTypefaceName ("Segoe UI");
    setColour (juce::ResizableWindow::backgroundColourId, workArea);
    setColour (juce::Label::textColourId, text);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, accent);
    setColour (juce::ToggleButton::textColourId, text);
    setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::highlightColourId, accentDark);
    setColour (juce::TextEditor::highlightedTextColourId, juce::Colours::white);
    setColour (juce::CaretComponent::caretColourId, accent);
    setColour (juce::PopupMenu::backgroundColourId, panel);
    setColour (juce::PopupMenu::textColourId, text);
}

void LookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour&, bool isOver, bool isDown)
{
    const auto isActive = button.isEnabled() && (isOver || isDown);
    drawControl (g, button.getLocalBounds(), isDown ? buttonBottom.darker (0.2f) : (isActive ? hoverTop : buttonTop),
                 isActive ? hoverBottom : buttonBottom, button.hasKeyboardFocus (false) ? accent : border);
}

void LookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& button, bool, bool)
{
    g.setFont (font());
    g.setColour (! button.isEnabled() ? disabledText : button.getToggleState() ? accent : text);
    g.drawText (button.getButtonText(), button.getLocalBounds().reduced (4, 0), juce::Justification::centred);
}

void LookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& button, bool isOver, bool isDown)
{
    drawToggle (g, button, button.getLocalBounds(), isOver, isDown);
}

void drawToggleSquare (juce::Graphics& g, juce::Rectangle<int> bounds, bool isOn)
{
    const auto square = juce::Rectangle<int> (bounds.getX() + 1, bounds.getY() + (bounds.getHeight() - 11) / 2, 11, 11);
    fillSquare (g, square.toFloat(), isOn, accent);
}

void drawToggle (juce::Graphics& g, juce::ToggleButton& button, juce::Rectangle<int> bounds, bool isOver, bool isDown)
{
    drawToggleSquare (g, bounds, button.getToggleState());
    g.setFont (font());
    g.setColour (! button.isEnabled() ? disabledText : button.hasKeyboardFocus (false) || isDown ? accent
                                      : isOver ? juce::Colours::white : text);
    bounds.removeFromLeft (22);
    g.drawText (shortenedInMiddle (button.getButtonText(), g.getCurrentFont(), bounds.getWidth()),
                bounds, juce::Justification::centredLeft, false);
}

void LookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto isOver = box.isEnabled() && box.isMouseOver (true);
    drawControl (g, { width, height }, isOver ? hoverTop : fieldTop, isOver ? hoverBottom : fieldBottom,
                 box.hasKeyboardFocus (true) ? accent : border);

    juce::Path arrow;
    const auto x = static_cast<float> (width) - 14.0f, y = static_cast<float> (height) * 0.5f;
    const auto tip = box.isPopupActive() ? -2.5f : 2.5f; // points at the list
    arrow.addTriangle (x - 4.5f, y - tip, x + 4.5f, y - tip, x, y + tip);
    g.setColour (box.isEnabled() ? secondaryText : disabledText);
    g.fillPath (arrow);
}

void LookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    // Hover belongs to the whole field, including the text.
    label.setInterceptsMouseClicks (box.isTextEditable(), false);
    label.setBounds (box.getLocalBounds().withTrimmedLeft (4).withTrimmedRight (24));
    label.setFont (font());
}

void LookAndFeel::drawLabel (juce::Graphics& g, juce::Label& label)
{
    if (label.isBeingEdited())
        return;

    const auto area = getLabelBorderSize (label).subtractedFrom (label.getLocalBounds());
    const auto usedFont = label.getFont();
    g.setFont (usedFont);
    g.setColour (label.isEnabled() ? label.findColour (juce::Label::textColourId) : disabledText);

    if (dynamic_cast<juce::ComboBox*> (label.getParentComponent()) != nullptr)
        g.drawText (shortenedInMiddle (label.getText(), usedFont, area.getWidth()), area, label.getJustificationType(), false);
    else
        g.drawFittedText (label.getText(), area, label.getJustificationType(),
                          juce::jmax (1, static_cast<int> (static_cast<float> (area.getHeight()) / usedFont.getHeight())), 1.0f);
}

static void drawTrack (juce::Graphics& g, juce::Rectangle<float> track, float position)
{
    g.setGradientFill (juce::ColourGradient::vertical (juce::Colour (0xff343434), track.getY(), juce::Colour (0xff444444), track.getBottom()));
    g.fillRect (track);
    g.setGradientFill (juce::ColourGradient::vertical (accent, track.getY(), accentDark, track.getBottom()));
    g.fillRect (track.withRight (position));
    g.setColour (juce::Colours::black.withAlpha (0.8f));
    g.drawRect (track, 1.0f);
}

void LookAndFeel::drawProgressBar (juce::Graphics& g, juce::ProgressBar&, int width, int height, double progress, const juce::String&)
{
    drawTrack (g, juce::Rectangle<int> (width, height).toFloat(), static_cast<float> (width * progress));
}

void LookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float position, float, float,
                                    juce::Slider::SliderStyle, juce::Slider& slider)
{
    const auto track = juce::Rectangle<int> (x, y + height / 2 - 4, width, 8).toFloat();
    drawTrack (g, track, position);
    g.setColour (slider.hasKeyboardFocus (false) ? accent : text);
    g.fillRect (juce::Rectangle<float> (position - 2.0f, track.getCentreY() - 7.0f, 4.0f, 14.0f));
}

void LookAndFeel::fillTextEditorBackground (juce::Graphics& g, int width, int height, juce::TextEditor&)
{
    drawControl (g, { width, height }, workArea, workArea, border);
}

void LookAndFeel::drawTextEditorOutline (juce::Graphics& g, int width, int height, juce::TextEditor& editor)
{
    g.setColour (editor.hasKeyboardFocus (true) ? accent : border);
    g.drawRect (0, 0, width, height);
}

void LookAndFeel::drawScrollbar (juce::Graphics& g, juce::ScrollBar&, int x, int y, int width, int height, bool isVertical,
                                 int thumbStart, int thumbSize, bool isOver, bool isDown)
{
    const auto thumb = isVertical ? juce::Rectangle<int> (x + 2, thumbStart, width - 4, thumbSize)
                                  : juce::Rectangle<int> (thumbStart, y + 2, thumbSize, height - 4);
    g.setColour (juce::Colour (isDown || isOver ? 0xff6a6a6a : 0xff444444));
    g.fillRect (thumb);
}

void LookAndFeel::drawPopupMenuBackgroundWithOptions (juce::Graphics& g, int width, int height, const juce::PopupMenu::Options&)
{
    g.fillAll (panel);
    g.setColour (border);
    g.drawRect (0, 0, width, height);
}

void LookAndFeel::drawPopupMenuItem (juce::Graphics& g, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                                     bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& itemText,
                                     const juce::String& shortcut, const juce::Drawable*, const juce::Colour* colour)
{
    if (isSeparator)
    {
        g.setColour (border);
        g.fillRect (area.reduced (8, 0).withSizeKeepingCentre (area.getWidth() - 16, 1));
        return;
    }

    if (isHighlighted && isActive)
    {
        g.setColour (hoverTop);
        g.fillRect (area.reduced (1, 0));
    }

    auto row = area.reduced (10, 0);
    const auto mark = row.removeFromLeft (18).toFloat();

    if (isTicked)
        drawSquare (g, mark.withSizeKeepingCentre (9.0f, 9.0f).withX (mark.getX()), true);

    if (hasSubMenu)
        drawIcon (g, Icon::chevronRight, row.removeFromRight (14).toFloat(), secondaryText);

    g.setFont (font());
    g.setColour (! isActive ? disabledText : colour != nullptr ? *colour : text);
    g.drawText (itemText, row, juce::Justification::centredLeft);

    if (shortcut.isNotEmpty())
    {
        g.setColour (secondaryText);
        g.setFont (font (12.0f));
        g.drawText (shortcut, row, juce::Justification::centredRight);
    }
}

void LookAndFeel::preparePopupMenuWindow (juce::Component& window)
{
    constexpr auto fadeInMs = 110;

    if (animationsAreEnabled())
        juce::Desktop::getInstance().getAnimator().fadeIn (&window, fadeInMs);
}

void LookAndFeel::getIdealPopupMenuItemSize (const juce::String& itemText, bool isSeparator, int, int& width, int& height)
{
    height = isSeparator ? 9 : 27;
    width = isSeparator ? 50 : juce::jmin (460, juce::GlyphArrangement::getStringWidthInt (font(), itemText) + 62);
}

void LookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& tip, int width, int height)
{
    g.fillAll (panel);
    g.setColour (border);
    g.drawRect (0, 0, width, height);
    layoutTooltip (tip).draw (g, juce::Rectangle<int> (width, height).reduced (8, 5).toFloat());
}

juce::Rectangle<int> LookAndFeel::getTooltipBounds (const juce::String& tip, juce::Point<int> position, juce::Rectangle<int> screen)
{
    const auto layout = layoutTooltip (tip);
    const auto width = static_cast<int> (std::ceil (layout.getWidth())) + 18;
    const auto height = static_cast<int> (std::ceil (layout.getHeight())) + 11;
    const auto mouse = juce::Desktop::getInstance().getMainMouseSource();

    // JUCE only passes the mouse position, relative to the window. The element is found through it.
    if (const auto* element = mouse.getComponentUnderMouse())
        return tooltipBounds (element->getScreenBounds() + (position - mouse.getScreenPosition().roundToInt()), width, height, screen);

    return tooltipBounds (juce::Rectangle<int> (position.x, position.y, 1, 16), width, height, screen);
}

juce::Rectangle<int> tooltipBounds (juce::Rectangle<int> element, int width, int height, juce::Rectangle<int> window)
{
    constexpr auto distance = 4;
    const auto fitsBelow = element.getBottom() + distance + height <= window.getBottom();
    return juce::Rectangle<int> (element.getX(), fitsBelow ? element.getBottom() + distance : element.getY() - distance - height, width, height)
        .constrainedWithin (window);
}

} // namespace theme
