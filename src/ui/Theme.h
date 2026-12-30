#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

/** Colours, fonts, icons and the drawing of standard controls. */
namespace theme
{

inline const juce::Colour background { 0xff0c0c0c };
inline const juce::Colour workArea { 0xff101010 };
inline const juce::Colour panel { 0xff151515 };
inline const juce::Colour border { 0xff303030 };
inline const juce::Colour popupBorder { 0xff454545 }; // anything that lies above the window's content
inline const juce::Colour separator { 0xff242424 };
inline const juce::Colour fieldTop { 0xff232323 };
inline const juce::Colour fieldBottom { 0xff191919 };
inline const juce::Colour buttonTop { 0xff222222 };
inline const juce::Colour buttonBottom { 0xff1e1e1e };
inline const juce::Colour hoverTop { 0xff272727 };
inline const juce::Colour hoverBottom { 0xff232323 };
inline const juce::Colour text { 0xffd4d4d4 };
inline const juce::Colour secondaryText { 0xffacacac };
inline const juce::Colour disabledText { 0xff6e6e6e };
inline const juce::Colour accent { 0xffa9cb38 };
inline const juce::Colour accentDark { 0xff6f8f12 };
inline const juce::Colour selectedRow { 0xff20231a };
inline const juce::Colour warning { 0xffe0a53a };
inline const juce::Colour danger { 0xffe0564a };

constexpr int gap = 16;
constexpr int controlHeight = 31;

/** Segoe UI at the given size in logical pixels. */
juce::Font font (float pixels = 14.0f, bool bold = false);

enum class Icon
{
    none,
    search,
    sliders,
    folder,
    save,
    refresh,
    headphones,
    microphoneOff,
    cableOff,
    power,
    plus,
    dots,
    chevronRight,
    chevronDown,
    arrowDown,
    dragHandle,
    minimise,
    maximise,
    restore,
    close
};

void drawIcon (juce::Graphics& g, Icon icon, juce::Rectangle<float> area, juce::Colour colour);

/** False if the user has switched off animations in Windows. */
bool animationsAreEnabled();

/** How lists open: fast at first, then gently coming to rest. */
constexpr double unrollSeconds = 0.15;
inline double easedOut (double progress) { return 1.0 - std::pow (1.0 - progress, 3.0); }

/** A vertical gradient with a thin border, used by buttons and fields. */
void drawControl (juce::Graphics& g, juce::Rectangle<int> area, juce::Colour top, juce::Colour bottom, juce::Colour outline);

/** The small filled square that marks something as switched on. */
void drawSquare (juce::Graphics& g, juce::Rectangle<float> area, bool isOn, juce::Colour colour = accent);
void drawToggleSquare (juce::Graphics&, juce::Rectangle<int> bounds, bool isOn);
void drawToggle (juce::Graphics&, juce::ToggleButton&, juce::Rectangle<int> bounds, bool isOver, bool isDown);

/** Shortens the middle of a long name: device names often differ at the end. */
juce::String shortenedInMiddle (const juce::String& name, const juce::Font& font, int width);

/** Split a long line of measurements between complete values. */
juce::String wrapMetrics (const juce::String& metrics, const juce::Font& font, int width);

/** Below the explained element and in line with its left edge; above it where there is no room. */
juce::Rectangle<int> tooltipBounds (juce::Rectangle<int> element, int width, int height, juce::Rectangle<int> window);

class LookAndFeel final : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();

    juce::Font getTextButtonFont (juce::TextButton&, int) override { return font(); }
    juce::Font getComboBoxFont (juce::ComboBox&) override { return font(); }
    juce::Font getPopupMenuFont() override { return font(); }
    juce::Font getLabelFont (juce::Label& label) override { return label.getFont(); }

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool isOver, bool isDown) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool isOver, bool isDown) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool isOver, bool isDown) override;
    void drawComboBox (juce::Graphics&, int width, int height, bool isDown, int, int, int, int, juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    void drawLabel (juce::Graphics&, juce::Label&) override;
    void drawProgressBar (juce::Graphics&, juce::ProgressBar&, int, int, double, const juce::String&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height, float position, float, float,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    int getSliderThumbRadius (juce::Slider&) override { return 5; }
    void fillTextEditorBackground (juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawScrollbar (juce::Graphics&, juce::ScrollBar&, int x, int y, int width, int height, bool isVertical,
                        int thumbStart, int thumbSize, bool isOver, bool isDown) override;
    int getDefaultScrollbarWidth() override { return 8; }
    void drawPopupMenuBackgroundWithOptions (juce::Graphics&, int width, int height, const juce::PopupMenu::Options&) override;
    void drawPopupMenuItem (juce::Graphics&, const juce::Rectangle<int>& area, bool isSeparator, bool isActive,
                            bool isHighlighted, bool isTicked, bool hasSubMenu, const juce::String& text,
                            const juce::String& shortcut, const juce::Drawable*, const juce::Colour*) override;
    void preparePopupMenuWindow (juce::Component& window) override;
    void getIdealPopupMenuItemSize (const juce::String&, bool isSeparator, int, int& width, int& height) override;
    void drawTooltip (juce::Graphics&, const juce::String&, int width, int height) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String&, juce::Point<int> position, juce::Rectangle<int> screen) override;
    juce::Button* createDocumentWindowButton (int) override;
    void positionDocumentWindowButtons (juce::DocumentWindow&, int, int, int, int,
                                        juce::Button*, juce::Button*, juce::Button*, bool) override;
    void drawDocumentWindowTitleBar (juce::DocumentWindow&, juce::Graphics&, int, int, int, int,
                                     const juce::Image*, bool) override;
};

} // namespace theme
