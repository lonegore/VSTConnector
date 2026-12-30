#include "plugins/BuiltinEffect.h"
#include "app/Strings.h"
#include "ui/DropDown.h"
#include "ui/SmallSheets.h"
#include "state/BuiltinPresets.h"
#include <juce_dsp/juce_dsp.h>

namespace
{
using FX = BuiltinEffect;
using Settings = FX::Settings;

struct Preset { Text title; Settings values; };

std::array<Preset, 3> presetsFor (FX::Kind kind)
{
    const Preset normal { Text::cableReset, FX::defaults (kind) };
    if (kind == FX::compressor)
        return {{ normal, { Text::gentle, { kind, 30, 1 } }, { Text::strong, { kind, 80, 1 } } }};
    if (kind == FX::equalizer)
        return {{ normal, { Text::clearVoice, { kind, -4, 3, 2 } }, { Text::warm, { kind, 4, 0, -2 } } }};
    return {{ normal, { Text::peakGuard, { kind, -1 } }, { Text::night, { kind, -12 } } }};
}

constexpr int points = 151; // five seconds of history at 30 Hz
using Plot = std::array<float, points>;

struct Analyzer
{
    static constexpr int size = FX::fftSize;
    juce::dsp::FFT fft { 11 };
    juce::dsp::WindowingFunction<float> window { size, juce::dsp::WindowingFunction<float>::hann };
    FX::SpectrumFrame frame;
    std::array<float, 2 * size> work;

    static double frequency (int i) { return 20.0 * std::pow (1000.0, double (i) / (points - 1)); }

    void measure (FX& fx, Plot& levels)
    {
        if (! fx.readSpectrum (frame)) return;
        const auto scale = size / fx.rate();
        for (auto& channel : frame)
        {
            std::copy (channel.begin(), channel.end(), work.begin());
            window.multiplyWithWindowingTable (work.data(), size);
            fft.performFrequencyOnlyForwardTransform (work.data(), true);
            for (int i = 0; i < points; ++i)
            {
                const int start = std::max (1, juce::roundToInt (frequency (i) * scale));
                const int end = std::min (size / 2, juce::roundToInt (frequency (i + 1) * scale));
                for (int bin = start; bin <= end; ++bin)
                    levels[i] = std::max (levels[i], 1 + juce::Decibels::gainToDecibels (work[bin] * (2.0f / size), -72.0f) / 72);
            }
        }
    }

    static void response (Settings p, double hz, Plot& curve)
    {
        curve.fill (0.5f);
        const int db[] { p.first, p.second, p.third, 0, 0 };
        for (int band = 0; band < 5; ++band)
        {
            if (! p.enabled (band) || (band < 3 && ! db[band])) continue;
            juce::dsp::IIR::Coefficients<double> filter (FX::coefficients (hz, band, db[band], p.hz[band]));
            for (int i = 0; i < points; ++i)
                curve[i] += float (juce::Decibels::gainToDecibels (filter.getMagnitudeForFrequency (
                    std::min (frequency (i), hz * 0.5), hz)) / 36.0);
        }
    }
};

class EffectToggle final : public juce::ToggleButton
{
public:
    void place (const juce::String& title, int x, int y)
    {
        setMouseClickGrabsKeyboardFocus (false);
        setButtonText (title);
        // Centre the visible letters, including descenders, in the row.
        juce::GlyphArrangement glyphs;
        glyphs.addLineOfText (theme::font(), title, 22, 0);
        juce::Path outline;
        glyphs.createPath (outline);
        const auto bounds = outline.getBounds();
        baseline = juce::roundToInt (theme::controlHeight * 0.5f - bounds.getCentreY());
        label = bounds.translated (0, float (baseline)).getSmallestIntegerContainer();
        setBounds (x, y, label.getRight() + 1, theme::controlHeight);
    }

    bool hitTest (int x, int y) override { return square.contains (x, y) || label.contains (x, y); }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        theme::drawToggleSquare (g, getLocalBounds().translated (0, squareOffset), getToggleState());
        if (hasKeyboardFocus (false))
        {
            g.setColour (theme::accent);
            g.drawRect (square.expanded (1));
        }
        const auto colour = getToggleState() ? theme::accent : theme::text;
        g.setColour (over || down ? colour.interpolatedWith (juce::Colours::white, 0.5f) : colour);
        g.setFont (theme::font());
        g.drawSingleLineText (getButtonText(), 22, baseline);
    }

private:
    static constexpr int squareOffset = -1;
    const juce::Rectangle<int> square { 1, (theme::controlHeight - 11) / 2 + squareOffset, 11, 11 };
    juce::Rectangle<int> label;
    int baseline = 0;
};

class Details final : public juce::Component
{
public:
    const bool eq;
    int rows() const { return eq ? 5 : 6; }
    int height() const { return rows() * 33 + 7; }
    std::function<void()> onChange;
    FadeIn fade { *this };

    explicit Details (bool equalizer) : eq (equalizer)
    {
        juce::NormalisableRange<double> range (20, 20000,
            [] (double, double, double x) { return 20 * std::pow (1000.0, x); },
            [] (double, double, double hz) { return std::log10 (hz / 20) / 3; });
        range.interval = 1;
        const Text titles[] { Text::bass, Text::mids, Text::treble, Text::lowCut, Text::highCut };
        const Text comp[] { Text::threshold, Text::ratio, Text::attack, Text::release, Text::makeupGain, Text::detectorCut };
        const auto defaults = FX::defaults (FX::compressor).compression();
        for (int i = 0; i < rows(); ++i)
        {
            const auto title = tr (eq ? titles[i] : comp[i]);
            const int y = i * 33 + (i >= (eq ? 3 : 5) ? 7 : 0);
            if (i < (eq ? 3 : 5))
            {
                names[i].setText (title, juce::dontSendNotification);
                names[i].setBounds (22, y, 110, 31);
                addAndMakeVisible (names[i]);
            }
            else
            {
                auto& cut = cuts[eq ? i - 3 : 0];
                cut.place (title, 0, y);
                if (! eq) cut.setTooltip (tr (Text::detectorHint));
                cut.onClick = [this] { onChange(); };
                addAndMakeVisible (cut);
            }
            auto& slider = sliders[i];
            slider.setName (title);
            if (eq) slider.setNormalisableRange (range);
            else
            {
                constexpr double low[] { -60, 1, 0.1, 1, -24, 20 };
                constexpr double high[] { 0, 20, 200, 2000, 24, 2000 };
                slider.setRange (low[i], high[i], 1.0 / scale (i));
                if (i == 2 || i == 3 || i == 5) slider.setSkewFactorFromMidPoint (i == 2 ? 10 : 200);
            }
            slider.setDoubleClickReturnValue (true, eq ? FX::defaults (FX::equalizer).hz[i]
                                                       : i == 5 ? 220.0 : defaults[i] / scale (i));
            slider.setBounds (132, y, 240, 31);
            slider.onValueChange = [this] { onChange(); };
            addAndMakeVisible (slider);
            auto& value = values[i];
            value.setName (title);
            value.setInterceptsMouseClicks (true, true);
            value.setEditable (true);
            value.setJustificationType (juce::Justification::centredRight);
            value.setColour (juce::Label::textColourId, theme::accent);
            value.setBounds (374, y, 82, 31);
            value.onEditorShow = [this, i]
            {
                auto* editor = values[i].getCurrentTextEditor();
                editor->setInputRestrictions (8, "-0123456789.,");
                editor->setText (number (i), false);
                editor->selectAll();
            };
            value.onTextChange = [this, i]
            {
                const auto text = values[i].getText().replaceCharacter (',', '.');
                const auto digits = text.trimCharactersAtStart ("-");
                const auto n = text.getDoubleValue();
                if (digits.removeCharacters (".").isNotEmpty() && ! digits.containsChar ('-')
                    && text.lastIndexOfChar ('-') <= 0 && digits.indexOfChar ('.') == digits.lastIndexOfChar ('.')
                    && n >= sliders[i].getMinimum() && n <= sliders[i].getMaximum())
                    sliders[i].setValue (n, juce::sendNotificationSync);
                showValue (i);
            };
            addAndMakeVisible (value);
        }
    }

    void sync (Settings p)
    {
        const auto d = p.compression();
        for (int i = 0; i < rows(); ++i)
        {
            const bool enabled = eq ? p.enabled (i) : i != 5 || d[5] != 0;
            if (i >= (eq ? 3 : 5)) cuts[eq ? i - 3 : 0].setToggleState (enabled, juce::dontSendNotification);
            sliders[i].setEnabled (enabled);
            values[i].setEnabled (enabled);
            if (eq || enabled) sliders[i].setValue (eq ? p.hz[i] : d[i] / scale (i), juce::sendNotificationSync);
            else if (! initialised) sliders[i].setValue (220, juce::dontSendNotification);
            showValue (i);
        }
        initialised = true;
    }

    void read (Settings& p) const
    {
        if (! eq)
        {
            for (int i = 0; i < rows(); ++i) p.dynamics[i] = int16_t (std::lround (sliders[i].getValue() * scale (i)));
            if (! cuts[0].getToggleState()) p.dynamics[5] = 0;
            return;
        }
        for (int i = 0; i < 5; ++i) p.hz[i] = uint16_t (sliders[i].getValue());
        p.cuts = uint8_t (cuts[0].getToggleState() + 2 * cuts[1].getToggleState());
    }

private:
    bool initialised = false;
    double scale (int i) const { return eq || i == 3 || i == 5 ? 1.0 : i == 2 ? 10.0 : 100.0; }
    juce::String number (int i) const
    {
        return formatNumber (sliders[i].getValue(), eq || i == 3 || i == 5 ? 0 : i == 2 ? 1 : 2);
    }
    void showValue (int i)
    {
        const auto n = number (i);
        const auto text = eq || i == 5 ? tr (Text::hertz, { n }) : i == 1 ? n + ":1"
                        : i == 2 || i == 3 ? tr (Text::milliseconds, { n }) : n + " dB";
        values[i].setText (text, juce::dontSendNotification);
    }
    TextLabel names[5], values[6];
    TrackSlider sliders[6];
    EffectToggle cuts[2];
};

class BuiltinEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit BuiltinEditor (FX& instance)
        : AudioProcessorEditor (instance), fx (instance), presets (presetsFor (fx.kind))
    {
        setWantsKeyboardFocus (true);
        preset.setTitle (tr (Text::enginePreset));
        preset.refresh = [this] { reload(); };
        preset.onChange = preset.onReselect = [this] { select (preset.getSelectedId()); };
        manage.setTitle (tr (Text::effectPresets));
        manage.setTooltip (manage.getTitle());
        manage.actions = [this] { return actions(); };
        backdrop.onClick = [this] { closeSheet(); };
        reset.setButtonText (tr (Text::resetCounters));
        reset.onClick = [this] { select (1); };
        addAndMakeVisible (preset);
        addAndMakeVisible (manage);
        addAndMakeVisible (reset);
        addAndMakeVisible (input);
        addAndMakeVisible (output);
        if (fx.kind == FX::equalizer) analyzer = std::make_unique<Analyzer>();
        if (fx.kind != FX::limiter)
        {
            details = std::make_unique<Details> (fx.kind == FX::equalizer);
            details->onChange = [this] { if (! syncing) edited (true); };
            addChildComponent (*details);
            expand.onClick = [this]
            {
                expanded = ! expanded;
                details->setVisible (expanded);
                setSize (488, compactHeight() + (expanded ? details->height() : 0));
                if (auto* window = findParentComponentOfClass<juce::DocumentWindow>())
                    if (auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect (window->getBounds()))
                        window->setTopLeftPosition (window->getBounds().constrainedWithin (display->userBounds.toNearestInt()).getPosition());
                if (expanded) details->fade.start();
                sync (fx.settings());
            };
            addAndMakeVisible (expand);
        }
        if (fx.kind == FX::compressor)
        {
            makeup.place (tr (Text::autoMakeup), 106, 259);
            makeup.onClick = [this] { edited(); };
            addAndMakeVisible (makeup);
            simple.setButtonText (tr (Text::simpleCompression));
            simple.onClick = [this]
            {
                auto p = fx.settings();
                p.dynamics = {};
                fx.choose (p, { manual() });
                sync (p);
            };
            addChildComponent (simple);
        }
        for (int i = 0; i < controls(); ++i)
        {
            auto& slider = sliders[i];
            slider.setName (tr (label (i)));
            slider.setRange (analyzer ? -12 : fx.kind == FX::limiter ? -30 : 0,
                             analyzer ? 12 : fx.kind == FX::limiter ? 0 : 100, 1);
            slider.setDoubleClickReturnValue (true, presets[0].values.first);
            slider.onValueChange = [this] { if (! syncing) edited(); };
            addAndMakeVisible (slider);
        }
        addChildComponent (backdrop);
        reload();
        sync (fx.settings());
        setSize (488, compactHeight());
        juce::MessageManager::callAsync ([editor = SafePointer<BuiltinEditor> (this)]
        {
            if (editor) editor->fade.start();
        });
        fx.monitor (true);
        startTimerHz (30);
    }

    ~BuiltinEditor() override
    {
        stopTimer();
        fx.monitor (false);
        fx.editorBeingDeleted (this);
    }

    void resized() override
    {
        preset.setBounds (106, 16, 202, theme::controlHeight);
        manage.setBounds (316, 16, 34, theme::controlHeight);
        reset.setBounds (362, 16, 110, theme::controlHeight);
        for (int i = 0; i < controls(); ++i)
            sliders[i].setBounds (106, 221 + i * 38, 296, theme::controlHeight);
        simple.setBounds (106, 259, 296, 31);
        if (details)
        {
            const int y = compactHeight() - 121;
            expand.setBounds (16, y, 456, 31);
            details->setBounds (16, y + 37, 456, details->height());
        }
        input.setBounds (86, getHeight() - 70, 386, 24);
        output.setBounds (86, getHeight() - 42, 386, 24);
        backdrop.setBounds (getLocalBounds());
        if (sheet) sheet->placeIn (getLocalBounds());
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (theme::panel);
        g.setFont (theme::font());
        g.setColour (theme::text);
        g.drawText (tr (Text::enginePreset), 16, 16, 90, 31, juce::Justification::centredLeft);
        for (int i = 0; i < controls(); ++i)
        {
            const auto v = int (sliders[i].getValue());
            g.setColour (theme::text);
            g.drawText (tr (label (i)), 16, sliders[i].getY(), 90, 31, juce::Justification::centredLeft);
            g.setColour (theme::accent);
            if (shown.detailed())
            {
                const auto& d = shown.dynamics;
                const auto summary = formatNumber (d[0] / 100.0, 2) + " dB    " + formatNumber (d[1] / 100.0, 2) + ":1    "
                                   + tr (Text::milliseconds, { formatNumber (d[2] / 10.0, 1) }) + " / "
                                   + tr (Text::milliseconds, { juce::String (d[3]) });
                g.drawText (summary, 106, 221, 366, 31, juce::Justification::centredLeft);
                continue;
            }
            const auto text = juce::String (v > 0 && analyzer ? "+" : "") + juce::String (v)
                            + (fx.kind == FX::compressor ? " %" : " dB");
            g.drawText (text, 402, sliders[i].getY(), 70, 31, juce::Justification::centredRight);
        }
        g.setColour (theme::border);
        g.drawHorizontalLine (getHeight() - 80, 16, 472);
        g.setColour (theme::secondaryText);
        g.drawText (tr (Text::input), 16, input.getY(), 70, 24, juce::Justification::centredLeft);
        g.drawText (tr (Text::output), 16, output.getY(), 70, 24, juce::Justification::centredLeft);
        if (g.clipRegionIntersects (graph)) drawGraph (g);
    }

private:
    using Entry = BuiltinPresets::Entry;
    static constexpr int custom = 4;

    void closeSheet()
    {
        sheet.reset();
        backdrop.setVisible (false);
        if (isShowing()) grabKeyboardFocus();
    }

    void openSheet (std::unique_ptr<Sheet> next)
    {
        sheet = std::move (next);
        sheet->onClose = [this] { closeSheet(); };
        backdrop.setVisible (true);
        addAndMakeVisible (*sheet);
        sheet->placeIn (getLocalBounds());
        sheet->fadeIn();
        if (isShowing()) sheet->grabKeyboardFocus();
    }

    void report (juce::String message)
    {
        // The current sheet is still dispatching its button callback.
        juce::MessageManager::callAsync ([editor = SafePointer<BuiltinEditor> (this), message]
        {
            if (editor) editor->openSheet (std::make_unique<QuestionSheet> (Text::effectPresets, message, Text::close, [] {}));
        });
    }

    int factoryId (Settings p) const
    {
        for (int i = 0; i < 3; ++i)
            if (p == presets[i].values) return i + 1;
        return 0;
    }

    Settings manual() const
    {
        // Older profiles only store the current sound.
        if (! fx.selection.manual.kind && ! factoryId (fx.settings())
            && std::ranges::find (saved, fx.selection.id, &Entry::id) == saved.end()) return fx.settings();
        return fx.selection.manual;
    }

    void reload()
    {
        BuiltinPresets::List entries;
        if (! BuiltinPresets::load (entries)) report (tr (Text::presetError));
        std::erase_if (entries, [this] (const Entry& e) { return e.values.kind != fx.kind; });
        std::ranges::sort (entries, [] (const Entry& a, const Entry& b) { return a.name.compareNatural (b.name) < 0; });
        saved = std::move (entries);
        preset.clear (juce::dontSendNotification);
        for (int i = 0; i < 3; ++i) preset.addItem (tr (presets[i].title), i + 1);
        preset.addItem (tr (Text::presetCustom), custom);
        int id = custom;
        for (const auto& entry : saved) preset.addItem (entry.name, ++id);
        updateSelection();
    }

    void updateSelection()
    {
        const auto p = fx.settings();
        const auto lastManual = manual();
        preset.setItemEnabled (custom, lastManual.kind != 0);
        int selected = p == lastManual ? custom : factoryId (p);
        for (size_t i = 0; i < saved.size(); ++i)
            if (saved[i].id == fx.selection.id)
            {
                selected = custom + 1 + int (i);
                const auto label = saved[i].name + (saved[i].values == p ? "" : " *");
                if (preset.getItemText (selected - 1) != label) preset.changeItemText (selected, label);
            }
        preset.setSelectedId (selected, juce::dontSendNotification);
        if (! selected) preset.setTextWhenNothingSelected (tr (Text::presetCustom));
    }

    void select (int id)
    {
        auto lastManual = manual();
        if (id > 0 && id < custom) fx.choose (presets[id - 1].values, { lastManual });
        else if (id == custom && lastManual.kind) fx.choose (lastManual, { lastManual });
        else if (juce::isPositiveAndBelow (id - custom - 1, saved.size()))
        {
            const auto& entry = saved[size_t (id - custom - 1)];
            fx.choose (entry.values, { lastManual, entry.id });
        }
        sync (fx.settings());
    }

    void write (const Entry* before, const Entry* after)
    {
        if (after)
            for (int i = 0; i < custom; ++i)
                if (preset.getItemText (i).equalsIgnoreCase (after->name)) return report (tr (Text::presetDuplicate));
        const auto result = BuiltinPresets::edit (before, after);
        if (result.failed()) return report (result.getErrorMessage());
        auto next = fx.selection;
        next.manual = manual();
        next.id = after ? after->id : juce::Uuid::null();
        if (! after) next.manual = fx.settings();
        fx.choose (fx.settings(), next);
        reload();
    }

    std::vector<DropDown::Action> actions()
    {
        std::vector<DropDown::Action> items;
        const auto it = std::ranges::find (saved, fx.selection.id, &Entry::id);
        if (it != saved.end())
            items.push_back ({ tr (Text::save), [this, old = *it]
            {
                const Entry updated { old.id, old.name, fx.settings() };
                write (&old, &updated);
            } });
        items.push_back ({ tr (Text::saveProfileAs), [this]
        {
            openSheet (std::make_unique<NameSheet> (Text::saveProfileAs, Text::save, "", [this] (const juce::String& name)
            {
                const Entry entry { juce::Uuid(), name, fx.settings() };
                write (nullptr, &entry);
            }, Text::presetName));
        } });
        if (it == saved.end()) return items;
        items.push_back ({ tr (Text::renameProfile), [this, old = *it]
        {
            openSheet (std::make_unique<NameSheet> (Text::renameProfile, Text::rename, old.name, [this, old] (const juce::String& name)
            {
                const Entry updated { old.id, name, old.values };
                write (&old, &updated);
            }, Text::presetName));
        } });
        items.push_back ({ tr (Text::deleteProfile), [this, old = *it]
        {
            openSheet (std::make_unique<QuestionSheet> (Text::deleteProfile, tr (Text::presetDelete, { old.name }),
                                                         Text::remove, [this, old] { write (&old, nullptr); }));
        } });
        return items;
    }

    int compactHeight() const { return analyzer ? 458 : fx.kind == FX::compressor ? 420 : 344; }
    int controls() const { return analyzer ? 3 : 1; }
    Text label (int i) const
    {
        if (analyzer) return i == 0 ? Text::bass : i == 1 ? Text::mids : Text::treble;
        return fx.kind == FX::compressor ? Text::compression : Text::ceiling;
    }

    void edited (bool fromDetails = false)
    {
        const auto value = [this] (int i) { return int8_t (sliders[i].getValue()); };
        Settings p { fx.kind, value (0), analyzer ? value (1) : int8_t (makeup.getToggleState()), value (2) };
        if (analyzer || fromDetails) details->read (p);
        fx.change (p);
        sync (fx.settings());
    }

    void sync (Settings p)
    {
        const juce::ScopedValueSetter<bool> updating (syncing, true);
        shown = p;
        sliders[0].setValue (p.first, juce::sendNotificationSync);
        if (analyzer)
        {
            sliders[1].setValue (p.second, juce::sendNotificationSync);
            sliders[2].setValue (p.third, juce::sendNotificationSync);
            expand.setButtonText (tr (expanded ? Text::eqHideFrequencies : Text::eqFrequencies));
            rate = fx.rate();
            Analyzer::response (p, rate, targetCurve);
            curveMotion.start (false);
        }
        else makeup.setToggleState (p.second != 0, juce::dontSendNotification);
        if (details) details->sync (p);
        if (fx.kind == FX::compressor)
        {
            sliders[0].setVisible (! p.detailed());
            makeup.setVisible (! p.detailed());
            simple.setVisible (p.detailed());
            expand.setButtonText (tr (expanded ? Text::hideDetails : Text::compressorDetails));
        }
        updateSelection();
        repaint();
    }

    void timerCallback() override
    {
        if (const auto p = fx.settings(); p != shown || (analyzer && rate != fx.rate())) sync (p);
        const auto peaks = fx.takePeaks();
        const auto now = juce::Time::getMillisecondCounterHiRes();
        const auto seconds = (now - last) * 0.001;
        last = now;
        input.setPeak (peaks.input, seconds);
        output.setPeak (peaks.output, seconds);
        if (analyzer)
        {
            const auto previous = trace;
            for (auto& v : trace) v = std::max (0.0f, v - float (seconds) * 0.65f);
            analyzer->measure (fx, trace);
            if (trace != previous) repaint (graph);
        }
        else if (peaks.reduction > 0 || remaining > 0)
        {
            std::move (trace.begin() + 1, trace.end(), trace.begin());
            // A processing block may span more than one display tick.
            const auto db = peaks.reduction > 0 ? -juce::Decibels::gainToDecibels (1 - peaks.reduction) : 0;
            reduction = std::max (db, reduction - 48.0f * float (seconds));
            remaining = reduction > 0 ? points : remaining - 1;
            trace.back() = reduction / 30;
            repaint (graph);
        }
    }

    void drawGraph (juce::Graphics& g)
    {
        g.setColour (theme::background);
        g.fillRect (graph);
        g.setColour (theme::border);
        g.drawRect (graph);
        const auto area = graph.reduced (12, 0);
        g.setColour (theme::secondaryText);
        g.drawText (tr (analyzer ? Text::spectrum : Text::reduction), area.withHeight (32), juce::Justification::centredLeft);
        g.setColour (theme::accent);
        g.drawText (analyzer ? "EQ" : formatNumber (reduction, 1) + " dB", area.withHeight (32), juce::Justification::centredRight);
        const auto chart = area.withTrimmedTop (34).withTrimmedBottom (24);
        g.setFont (theme::font (12));
        for (int i = 0; i <= 3; ++i)
        {
            const int x = chart.getX() + i * chart.getWidth() / 3;
            g.setColour (theme::separator);
            g.drawVerticalLine (x, float (chart.getY()), float (chart.getBottom()));
            g.setColour (theme::secondaryText);
            const char* ticks[] { "20 Hz", "200 Hz", "2 kHz", "20 kHz" };
            const auto time = formatNumber ((i - 3) * 5.0 / 3.0, i == 0 || i == 3 ? 0 : 1)
                            + (currentLanguage() == Language::russian ? " с" : " s");
            g.drawText (analyzer ? juce::String (ticks[i]) : time, x - (i == 0 ? 0 : i == 3 ? 54 : 27),
                        chart.getBottom(), 54, 22, i == 0 ? juce::Justification::centredLeft :
                        i == 3 ? juce::Justification::centredRight : juce::Justification::centred);
        }
        g.setColour (theme::border);
        for (int i = 0; i <= 4; ++i)
            g.drawHorizontalLine (chart.getY() + chart.getHeight() * i / 4, float (chart.getX()), float (chart.getRight()));
        auto path = [&chart] (const Plot& values)
        {
            juce::Path line;
            for (int i = 0; i < points; ++i)
            {
                const auto x = chart.getX() + float (i * chart.getWidth()) / (points - 1);
                const auto y = chart.getBottom() - juce::jlimit (0.0f, 1.0f, values[i]) * chart.getHeight();
                if (i == 0) line.startNewSubPath (x, y);
                else line.lineTo (x, y);
            }
            return line;
        };
        auto fill = path (trace);
        g.setColour (theme::accent.withAlpha (analyzer ? 0.45f : 1.0f));
        g.strokePath (fill, juce::PathStrokeType (1.5f));
        fill.lineTo (chart.getBottomRight().toFloat());
        fill.lineTo (chart.getBottomLeft().toFloat());
        fill.closeSubPath();
        g.setColour (theme::accent.withAlpha (0.18f));
        g.fillPath (fill);
        if (analyzer)
        {
            g.setColour (theme::accent);
            g.strokePath (path (curve), juce::PathStrokeType (2.0f));
        }
    }

    FX& fx;
    const std::array<Preset, 3> presets;
    Settings shown {};
    struct PresetBox final : DropDown
    {
        std::function<void()> refresh;
        void showPopup() override { refresh(); DropDown::showPopup(); }
    } preset;
    BuiltinPresets::List saved;
    DropDown::ActionButton manage { theme::Icon::save };
    Backdrop backdrop;
    std::unique_ptr<Sheet> sheet;
    PushButton reset { theme::Icon::refresh };
    TrackSlider sliders[3];
    EffectToggle makeup;
    LevelMeter input, output;
    const juce::Rectangle<int> graph { 16, 61, 456, 150 };
    std::unique_ptr<Analyzer> analyzer;
    std::unique_ptr<Details> details;
    PushButton simple;
    PushButton expand { theme::Icon::sliders };
    bool expanded = false;
    Plot trace {}, curve {}, targetCurve {};
    RowMotion curveMotion { *this, [this] (double, double share)
    {
        bool moving = false;
        for (int i = 0; i < points; ++i)
        {
            const auto delta = targetCurve[i] - curve[i];
            if (share == 1 || std::abs (delta) < 0.001f) curve[i] = targetCurve[i];
            else { curve[i] += delta * float (share); moving = true; }
        }
        repaint (graph);
        return moving;
    } };
    int remaining = 0;
    float reduction = 0;
    double rate = 0, last = juce::Time::getMillisecondCounterHiRes();
    bool syncing = false;
    FadeIn fade { *this };
};
}

juce::AudioProcessorEditor* BuiltinEffect::createEditor() { return new BuiltinEditor (*this); }
