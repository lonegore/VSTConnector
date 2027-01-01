#include "ui/DirectPage.h"

#include "app/Strings.h"
#include "ui/ChainPanel.h"
#include "ui/ApplicationSheet.h"
#include "plugins/BuiltinEffect.h"
#include "state/EqualizerImport.h"

namespace
{
void layoutSource (juce::Rectangle<int> line, DropDown& source, ProfileBox& profiles)
{
    profiles.setBounds (line.removeFromRight (juce::jmin (300, line.getWidth() / 3)));
    source.setBounds (line.withTrimmedRight (76));
}

void drawProfileLabel (juce::Graphics& g, const ProfileBox& profiles)
{
    g.setColour (theme::secondaryText);
    g.drawText (profiles.getTitle(), profiles.getX() - 76, 0, 66, RowMotion::height, juce::Justification::centredRight);
}
}

class DirectPage::Row : public juce::Component
{
public:
    explicit Row (DirectPage& page) : owner (page) {}
    virtual int preferredHeight() const = 0;
    virtual void selectRow() = 0;

    juce::MouseCursor getMouseCursor() override
    {
        return onHandle (getMouseXYRelative()) ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor;
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        selectRow();
        canDrag = event.originalComponent == this && event.mods.isLeftButtonDown() && onHandle (event.getPosition());
        grabbedAt = event.y;
    }

    void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override
    {
        // Child listeners also receive wheel events already handled by the plugin list.
        if (event.eventComponent == this && ! owner.deviceScroll.move (event, wheel))
            juce::Component::mouseWheelMove (event, wheel);
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (! canDrag || (owner.dragged != this && event.getDistanceFromDragStart() <= RowMotion::dragThreshold))
            return;
        owner.dragGroup (*this, event.getEventRelativeTo (&owner.viewport).y);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        canDrag = false;
        if (owner.dragged == this)
            owner.endGroupDrag (true);
    }

    void stopDragging() { canDrag = false; }

    int dragTop (int pointer) const
    {
        return RowMotion::visibleTop (pointer - grabbedAt, getHeight(), owner.content.getHeight(), owner.viewport.getHeight());
    }

    void positionAt (int top)
    {
        position = top;
        setTopLeftPosition (0, top);
    }

    bool slideTo (int top, double share)
    {
        const auto moving = RowMotion::approach (position, top, share);
        setTopLeftPosition (0, juce::roundToInt (position));
        return moving;
    }

    void focusOfChildComponentChanged (FocusChangeType) override
    {
        if (hasKeyboardFocus (true)) selectRow();
    }

protected:
    DirectPage& owner;
private:
    bool onHandle (juce::Point<int> point) const
    {
        return point.x < 24 && point.y < RowMotion::height && owner.rows.size() > 1 && ! owner.routes.isChangingSetup();
    }
    bool canDrag = false;
    int grabbedAt = 0;
    double position = 0.0;
};

class DirectPage::Group final : public Row, public ChainController
{
public:
    Group (DirectPage& page, DirectRoute& shownRoute) : Row (page), controller (page.controller), route (shownRoute)
    {
        for (auto* child : std::initializer_list<juce::Component*> { &fold, &power, &devices, &meter, &profiles, &check, &link, &remove, &details, &enable, &panel })
        {
            addAndMakeVisible (child);
            child->addMouseListener (this, true);
        }

        fold.onClick = [this]
        {
            const auto expand = ! route.isExpanded();
            owner.unrolling.toggle (owner.viewport, getY(), headerHeight, expandedHeight() - headerHeight, expand, [this, expand]
            {
                route.setExpanded (expand);
                if (expand)
                    owner.select (this);
                updateFold();
                owner.layoutGroups();
                if (expand)
                    owner.viewport.setViewPosition (0, getY());
            });
        };
        power.onClick = [this] { route.setEffectsOn (! route.areEffectsOn()); };
        remove.onClick = [this] { owner.removeRoute (route); };
        link.onClick = [this]
        {
            if (! link.getToggleState())
                return addPeer();
            juce::PopupMenu menu;
            menu.addItem (tr (Text::linkDevice), [this] { addPeer(); });
            menu.addItem (tr (Text::unlinkDevice), [this] { route.unlink(); });
            menu.showMenuAsync (juce::PopupMenu::Options().withDeletionCheck (*this).withTargetComponent (&link));
        };
        devices.onChoose = [this] (const Endpoint& endpoint)
        {
            if (route.isEnabled())
            {
                devices.show (controller.endpoints(), route.direction, route.device());
                if (owner.onQuestion && route.checkMoveTarget (endpoint))
                    owner.onQuestion (Text::moveApo, tr (Text::moveApoQuestion, { route.device().label, endpoint.name }), Text::moveApo,
                                      [self = juce::Component::SafePointer<Group> (this), id = route.device().id, endpoint]
                                      {
                                          if (self && self->route.device().id == id)
                                              self->route.moveApo (endpoint);
                                      });
                return;
            }
            route.chooseDevice (endpoint);
            refresh (true);
        };
        check.onClick = [this]
        {
            warning.clear();
            owner.routes.refresh();
            refresh (true);
        };
        profiles.onChoose = [this] (const juce::String& id)
        {
            owner.select (this);
            owner.chooseProfile (id);
        };
        enable.onClick = [this] { askToEnable(); };
    }

    ~Group() override
    {
        for (auto* child : getChildren())
            child->removeMouseListener (this);
    }

    bool shows (const DirectRoute& other) const noexcept { return &route == &other; }
    DirectRoute& deviceRoute() const { return route; }

    void chooseProfile (const juce::String& id)
    {
        if (route.sourceProfile() == id)
            return;
        warning = route.copyProfile (id).getErrorMessage();
        if (id.isNotEmpty())
            panel.clearSelection();
        refresh (false);
        owner.layoutGroups();
    }

    void selectRow() override { owner.select (this); }

    const EffectRack& chain() const noexcept override { return route.chain(); }
    bool effectsStopped() const noexcept override { return route.effectsStopped(); }
    juce::String loadingEffect() const override { return route.loadingEffect(); }

    void addEffect (const juce::PluginDescription& plugin, int index) override
    {
        owner.select (this);
        route.setExpanded (true);
        updateFold();
        route.addEffect (plugin, index);
        chainChanged();
        panel.selectEffect (chain()[juce::jlimit (0, chain().size() - 1, index)].record.id);
    }

    void removeEffect (const juce::String& id) override
    {
        route.removeEffect (id);
        chainChanged();
    }

    void moveEffect (const juce::String& id, int index) override
    {
        route.moveEffect (id, index);
        panel.refresh();
    }

    void setBypassed (const juce::String& id, bool bypassed) override
    {
        route.setBypassed (id, bypassed);
        panel.refresh();
    }

    void setAllBypassed (bool bypassed) override
    {
        route.setAllBypassed (bypassed);
        panel.refresh();
    }

    bool hasRemoteHost() const override { return route.isEnabled(); }
    void setUnloaded (const juce::String& id, bool unloaded) override
    {
        route.setUnloaded (id, unloaded);
        panel.refresh();
    }

    void openEditor (const juce::String& id) override
    {
        const auto index = chain().indexOf (id);
        if (index >= 0 && ! chain()[index].isAvailable() && ! chain()[index].record.suspended && ! chain()[index].record.unloaded)
            reloadEffect (id);
        route.openEditor (id);
    }

    void reloadEffect (const juce::String& id) override
    {
        warning = route.loadEffect (id).getErrorMessage();
        refresh (true);
    }

    void refresh (bool recheck)
    {
        const auto& choice = route.liveDevice();
        const auto label = tr (isInput() ? Text::input : Text::output);
        const auto isBusy = owner.routes.isChangingSetup();
        const auto isEnabled = route.isEnabled();
        meter.setVisible (isEnabled);
        meter.setTooltip (isInput() ? tr (Text::meterInputHint) : juce::String());
        power.setEnabled (isEnabled && owner.routes.canToggleEffects() && owner.routes.fileState() != DirectRoutes::FileState::unreadable);
        power.setToggleState (isEnabled && route.areEffectsOn(), juce::dontSendNotification);
        power.setTitle (tr (power.getToggleState() ? Text::deviceEffectsOff : Text::deviceEffectsOn));
        power.setTooltip (power.getTitle());
        devices.setTitle (label);
        devices.show (controller.endpoints(), route.direction, route.canMoveApo() ? route.device() : choice);
        if (route.followsCable())
            devices.setTooltip (tr (Text::followingHint));
        devices.setEnabled ((! isEnabled && ! isBusy) || route.canMoveApo());
        profiles.refresh (controller, route.sourceProfile(), true);
        check.setTitle (tr (Text::directRefresh));
        check.setTooltip (check.getTitle());
        link.setTitle (tr (Text::linkDevice));
        link.setTooltip (link.getTitle());
        link.setEnabled (! isBusy && owner.routes.fileState() != DirectRoutes::FileState::unreadable);
        remove.setTitle (tr (Text::remove) + ": " + label + " " + choice.label);
        remove.setTooltip (tr (isEnabled ? Text::captureRemoveHint : Text::remove));
        remove.setEnabled (! isEnabled && ! isBusy);

        panel.refresh();

        const auto connected = controller.endpoints().find (choice.id, route.direction) != nullptr;
        enable.setVisible (route.isExpanded());
        const auto action = setupAction();
        enable.setButtonText (tr (action));
        enable.setTooltip (action == Text::manageApo ? route.setup().replaceableEqualizer.getFullPathName()
                           : action == Text::joinOutput ? route.setup().conflictingEffects
                           : route.needsRepair() ? juce::String() : tr (isEnabled ? Text::uninstallApoHint : Text::installApoHint));
        // Taking the effect out must always be possible.
        const auto canInstall = connected && (action == Text::manageApo || action == Text::joinOutput || route.setup().obstacle == CaptureSetup::Obstacle::none);
        enable.setEnabled (! isBusy && ! route.isDuplicate() && (isEnabled || canInstall));

        if (recheck || connected != check.isEnabled() || language != currentLanguage())
        {
            language = currentLanguage();
            check.setEnabled (connected);
            format = connected ? describeFormat() : juce::String();
        }

        updateDetails();
        updateFold();
        repaint();
    }

    void updateMeter (double seconds)
    {
        if (meter.isVisible())
            meter.setPeak (route.outputPeak(), seconds);
    }

    void updateDetails()
    {
        auto isProblem = warning.isNotEmpty();
        auto text = isProblem ? warning : describeState (owner.routes.isChangingSetup(), isProblem);
        const auto metrics = route.metrics();
        if (text.isEmpty())
            text = metrics.isEmpty() ? format : metrics;
        else if (metrics.isNotEmpty())
            text << "   ·   " << metrics;
        const auto active = ! route.effectsStopped() && route.link() == CaptureHost::Link::connected;
        details.setColour (juce::Label::textColourId, isProblem ? theme::warning : active ? theme::accent : theme::secondaryText);
        details.setText (text == metrics ? theme::wrapMetrics (text, details.getFont(), details.getWidth()) : text,
                         juce::dontSendNotification);
        juce::StringArray others;
        if (route.group().isNotEmpty())
            for (const auto& peer : owner.routes.all())
                if (peer.get() != &route && peer->group() == route.group())
                    others.add (peer->device().label.isNotEmpty() ? peer->device().label : tr (Text::directSelect));
        if (! others.isEmpty())
            text << "\n" << tr (Text::linkedDevices, { others.joinIntoString (", ") });
        if (const auto usage = route.hostUsage(); route.isEnabled() && usage.pid)
        {
            const auto ru = currentLanguage() == Language::russian;
            if (route.workerCpu() >= 0)
                text << juce::String::fromUTF8 (ru ? "\nCPU аудиопотока (% ядра): " : "\nAudio thread CPU (% of one core): ")
                     << juce::String (route.workerCpu(), 1);
            if (usage.residentMiB >= 0)
                text << juce::String::fromUTF8 (ru ? "\nRAM общего процесса: " : "\nShared host RAM: ")
                     << juce::String (usage.residentMiB, 1) << " MiB";
        }
        details.setTooltip (text);
        if (route.isEnabled())
            power.setTooltip (power.getTitle() + "\n" + text);
        repaint (0, 0, getWidth(), headerHeight);
        link.setToggleState (! others.isEmpty(), juce::dontSendNotification);
        link.setTooltip (others.isEmpty() ? tr (Text::linkDevice) : text);
    }

    int preferredHeight() const override { return route.isExpanded() ? expandedHeight() : headerHeight; }

    int expandedHeight() const
    {
        const auto fixed = headerHeight + detailsHeight + ChainPanel::embeddedHeader + 8;
        // Keep the neighbouring device header in view even with a long chain.
        const auto reserve = owner.rows.size() > 1 ? headerHeight : 0;
        const auto available = juce::jmax (2, (owner.viewport.getHeight() - reserve - fixed) / ChainPanel::rowHeight);
        return fixed + ChainPanel::rowHeight * juce::jlimit (1, available, chain().size());
    }

    void resized() override
    {
        auto line = getLocalBounds().removeFromTop (headerHeight).reduced (6, (headerHeight - theme::controlHeight) / 2);
        line.translate (0, -1); // Leave a gap between the selector and the meter without growing the row.
        line.removeFromLeft (18);
        fold.setBounds (line.removeFromLeft (30));
        line.removeFromLeft (8);
        power.setBounds (line.removeFromLeft (30));
        line.removeFromLeft (LevelMeter::deviceLabelWidth);
        remove.setBounds (line.removeFromRight (30));
        const auto gap = getWidth() < 610 ? 2 : 8;
        line.removeFromRight (gap);
        check.setBounds (line.removeFromRight (30));
        line.removeFromRight (gap);
        link.setBounds (line.removeFromRight (30));
        line.removeFromRight (gap);
        layoutSource (line, devices, profiles);
        meter.setBounds (power.getRight(), headerHeight / 2, devices.getRight() - power.getRight(),
                         devices.getBottom() + LevelMeter::deviceBarSpace - headerHeight / 2);

        auto row = getLocalBounds().withTrimmedTop (headerHeight).removeFromTop (detailsHeight).reduced (theme::gap, 0);
        enable.setBounds (row.removeFromRight (132).withSizeKeepingCentre (132, theme::controlHeight));
        details.setBounds (row.withTrimmedRight (8));
        updateDetails();
        if (route.isExpanded())
            panel.setBounds (getLocalBounds().withTrimmedTop (headerHeight + detailsHeight).withTrimmedBottom (8));
    }

    void paint (juce::Graphics& g) override
    {
        RowMotion::paint (g, getLocalBounds(), owner.selected == this);
        const auto header = getLocalBounds().withHeight (headerHeight);
        g.setFont (theme::font());
        g.setColour (theme::text);
        const auto label = header.withLeft (power.getRight()).withRight (devices.getX());
        if (meter.isVisible())
            g.drawText (devices.getTitle(), label.withHeight (headerHeight / 2).withTrimmedTop (devices.getY()), juce::Justification::centred);
        else
            g.drawText (devices.getTitle(), label.withTrimmedLeft (6), juce::Justification::centredLeft);
        drawProfileLabel (g, profiles);
    }

private:
    void addPeer()
    {
        auto& peer = owner.addGroup (owner.routes.linkDevice (route));
        peer.route.setExpanded (true);
        owner.select (&peer);
        owner.refresh (true);
        owner.viewport.setViewPosition (0, peer.getY());
    }

    bool isInput() const noexcept { return route.direction == EndpointDirection::capture; }

    void chainChanged()
    {
        panel.refresh();
        owner.layoutGroups();
    }

    void updateFold()
    {
        fold.setIcon (route.isExpanded() ? theme::Icon::chevronDown : theme::Icon::chevronRight);
        fold.setTitle (tr (route.isExpanded() ? Text::foldGroup : Text::unfoldGroup));
        fold.setTooltip (fold.getTitle());
        details.setVisible (route.isExpanded());
        enable.setVisible (route.isExpanded());
        panel.setVisible (route.isExpanded());
    }

    Text setupAction() const
    {
        if (route.setup().joinOutput) return Text::joinOutput;
        if (route.setup().replaceableEqualizer != juce::File())
            return Text::manageApo;
        if (route.needsRepair())
            return route.setup().installed ? Text::captureUpdate : Text::captureRestore;
        return route.isEnabled() ? Text::uninstallApo : Text::installApo;
    }

    void askToEnable()
    {
        if (! owner.onQuestion)
            return;
        using Action = CaptureSetup::Action;
        const auto action = setupAction();
        const auto isRepair = route.needsRepair();
        const auto change = action == Text::joinOutput ? *route.setup().joinOutput
                          : action == Text::manageApo ? Action::replaceEqualizer
                          : action == Text::uninstallApo ? Action::uninstall : Action::install;
        const auto name = isRepair ? owner.routes.namesToRepair().joinIntoString (", ") : route.device().label;
        const auto& file = route.setup().replaceableEqualizer;
        const auto question = action == Text::joinOutput
                            ? tr (Text::joinOutputQuestion, { name, change == Action::joinOutputWithEffects ? tr (Text::joinEnableEffects) : juce::String() })
                            : change == Action::replaceEqualizer
                            ? tr (Text::replaceApoQuestion, { file.getVersion(), file.getFullPathName(), name })
                            : tr (change == Action::uninstall ? Text::uninstallApoQuestion : Text::captureEnableQuestion, { name });
        owner.onQuestion (action, question, change == Action::replaceEqualizer ? Text::replaceApo : action,
                          [self = juce::Component::SafePointer<Group> (this), id = route.device().id, change, isRepair]
                          {
                              if (self == nullptr || self->route.device().id != id)
                                  return;
                              if (isRepair)
                                  self->owner.routes.repair();
                              else
                                  self->owner.routes.changeDevice (self->route, change);
                          });
    }

    juce::String describeFormat() const
    {
        EndpointFormat endpoint;
        const auto result = controller.endpoints().format (route.liveDevice().id, endpoint);
        if (result.failed() || endpoint.sampleRateHz <= 0)
            return result.getErrorMessage();
        return tr (Text::directFormat, { formatRate (endpoint.sampleRateHz), juce::String (endpoint.channels) })
             + "     ·     " + tr (Text::directPeriod, { formatBuffer (endpoint.defaultPeriodFrames, endpoint.sampleRateHz) });
    }

    /** Device-specific messages only. The header shows loading and processing status. */
    juce::String describeState (bool isBusy, bool& isProblem) const
    {
        using Link = CaptureHost::Link;
        const auto problem = [&isProblem] (Text text)
        {
            isProblem = true;
            return tr (text);
        };

        if (! route.device().isSet())
            return tr (Text::directSelect);
        if (isBusy)
            return tr (Text::captureChanging);
        if (route.isDuplicate())
            return problem (Text::captureDuplicate);
        if (route.needsRebind())
            return problem (Text::rebindCable);
        if (controller.endpoints().find (route.liveDevice().id, route.direction) == nullptr)
            return problem (Text::directUnavailable);

        if (route.setup().obstacle == CaptureSetup::Obstacle::unknownDevice)
            return tr (Text::captureUnavailable);
        if (const auto known = route.setupProblem(); known.isNotEmpty())
        {
            isProblem = true;
            return known;
        }
        if (! route.isEnabled())
            return {};
        if (route.link() == Link::stuck)
            return problem (Text::pluginStuck);
        if (route.link() == Link::off)
            return problem (Text::capturePaused);
        const auto& cable = isInput() ? controller.appSettings().input : controller.appSettings().output;
        if (controller.cableActive() && cable.id.equalsIgnoreCase (route.liveDevice().id))
            return problem (Text::captureTwice);
        if (route.followsCable())
            return tr (Text::followingCable) + " · " + tr (route.status() == AppController::Status::running ? Text::routeLive : Text::routeIdle);
        if (route.status() == AppController::Status::ready)
            return (format.isEmpty() ? juce::String() : format + "   ·   ") + tr (Text::routeIdle);
        return {};
    }

    static constexpr int headerHeight = RowMotion::height;
    static constexpr int detailsHeight = theme::controlHeight + 8;
    const AppController& controller;
    DirectRoute& route;
    juce::String warning, format;
    Language language = currentLanguage();
    LevelMeter meter { LevelMeter::Layout::deviceHeader };
    DeviceBox devices;
    ProfileBox profiles;
    IconButton fold { theme::Icon::chevronDown }, remove { theme::Icon::close };
    IconButton power { theme::Icon::power };
    IconButton check { theme::Icon::refresh }, link { theme::Icon::plus };
    TextLabel details { theme::secondaryText };
    PushButton enable;
    ChainPanel panel { *this };
};

// The worker owns the live processors. Only load an editor here when the user asks for it.
class DirectPage::ApplicationRow final : public Row, public ChainController, private juce::Timer
{
    using Rule = ApplicationAudio::Rule;
    using State = ApplicationAudio::State;
    static constexpr int header = RowMotion::height, infoHeight = 41;
    static constexpr auto quiet = juce::dontSendNotification;
public:
    ApplicationRow (DirectPage& page, const Rule& saved) : Row (page), rule (saved), app (page.controller)
    {
        for (auto* child : std::initializer_list<juce::Component*> { &fold, &power, &source, &meter, &profiles,
              &create, &settings, &remove, &details, &panel })
        {
            addAndMakeVisible (child);
            child->addMouseListener (this, true);
        }
        source.extraActions = [this] { return owner.applicationChoices (this); };
        fold.onClick = [this]
        {
            if (! expanded) load();
            owner.unrolling.toggle (owner.viewport, getY(), header, bodyHeight(), ! expanded, [this]
            {
                expanded = ! expanded;
                owner.selectApplication (this);
                refresh();
                owner.layoutGroups();
                if (expanded) owner.viewport.setViewPosition (0, getY());
            });
        };
        power.onClick = [this]
        {
            if (! flush()) return;
            auto next = rule;
            next.enabled = ! rule.enabled;
            commit (next);
        };
        profiles.onChoose = [this] (const auto& id) { owner.selectApplication (this); owner.chooseProfile (id); };
        create.onClick = [this]
        {
            owner.selectApplication (this);
            if (owner.onNewProfile) owner.onNewProfile ({});
        };
        settings.onClick = [this] { owner.selectApplication (this); owner.editApplication (rule.path); };
        remove.onClick = [this]
        {
            if (owner.onQuestion)
                owner.onQuestion (Text::remove, tr (Text::appRemove, { name() }), Text::remove,
                    [self = SafePointer<ApplicationRow> (this)]
                    {
                        if (! self || ! self->flush()) return;
                        if (self->owner.applications.save (self->rule, true)) self->owner.applicationsChanged ({});
                        else self->report (tr (Text::appSaveError));
                    });
        };
        rack.onRiskyStage = owner.routes.onRiskyStage;
        rack.onEditorClosed = [this] { flush (false); };
    }

    ~ApplicationRow() override
    {
        rack.onEditorClosed = {};
        for (auto* child : getChildren()) child->removeMouseListener (this);
    }

    Rule rule;
    juce::String name() const
    {
        const juce::File exe (rule.path);
        if (rule.others.isEmpty()) return exe.getFileName();
        return exe.getFileNameWithoutExtension() + " +" + juce::String (rule.others.size());
    }
    bool pending() const { return dirty; }
    void showSetup()
    {
        expanded = true;
        load();
        refresh();
        owner.layoutGroups();
        owner.viewport.setViewPosition (0, getY());
    }
    void toggle (const juce::String& path)
    {
        if (! flush()) return;
        auto next = rule;
        if (next.path.equalsIgnoreCase (path))
        {
            if (next.others.isEmpty()) return;
            next.path = next.others[0];
            next.others.remove (0);
        }
        else if (next.others.contains (path, true)) next.others.removeString (path, true);
        else next.others.add (path);
        if (commit (next))
        {
            owner.selectApplication (this);
            owner.saveRowOrder();
        }
    }
    int preferredHeight() const override { return header + (expanded ? bodyHeight() : 0); }
    void selectRow() override { owner.selectApplication (this); }
    void update (const Rule& saved)
    {
        const auto different = rule.profile != saved.profile;
        rule = saved;
        meter.reset();
        if (different) resetDraft();
        else refresh();
    }
    void chooseProfile (const juce::String& id)
    {
        if (! flush())
        {
            refresh();
            return report (tr (Text::appDraft));
        }
        if (rule.profile == id) return;
        auto next = rule;
        next.profile = id;
        next.bypassed = false;
        commit (next);
    }
    bool flush (bool capture = true, const juce::String& copy = {})
    {
        if (! loaded && copy.isEmpty()) return true;
        if (! load()) return false;
        bool local = false;
        const auto failed = [this]
        {
            dirty = true;
            report (tr (Text::appDraft));
            updateDetails();
            return false;
        };
        if (! rack.captureApplicationEditors ([&] (const auto&) { local = true; })) return failed();
        auto records = rack.records();
        const auto before = signature (records);
        if (! owner.applications.collect (rule, records, capture)) return failed();
        const auto saved = signature (records);
        if (before != saved)
            for (const auto& effect : records) rack.rememberApplicationState (effect);
        if (copy.isEmpty() && ! dirty && ! local && before == saved) return true;
        if (copy.isNotEmpty())
        {
            auto next = rule;
            next.profile = app.createProfile (copy, std::move (records), AppController::ProfileUse::library);
            if (next.profile.isEmpty() || ! commit (next)) return failed();
            return true;
        }
        Profile previous;
        juce::String warning;
        if (ProfileStore (app.paths().profiles()).load (rule.profile, previous, warning).failed()
            || warning.isNotEmpty() || previous.id != rule.profile || signature (previous.effects) != original)
        {
            dirty = true;
            report (tr (Text::appProfileConflict));
            updateDetails();
            return false;
        }
        if (! app.saveApplicationProfile (rule.profile, records)) return failed();
        original = saved;
        owner.applications.profileChanged (rule, previous.effects, records, reload, local);
        for (auto* other : owner.appRows)
            if (other != this && other->rule.profile == rule.profile && other->loaded && ! other->dirty)
            {
                if (reload) other->resetDraft();
                else
                {
                    for (const auto& effect : records)
                    {
                        other->rack.rememberApplicationState (effect);
                        other->rack.setBypassed (effect.id, effect.bypassed);
                        other->rack.setUnloaded (effect.id, effect.unloaded);
                    }
                    other->original = saved;
                    other->refresh();
                }
            }
        dirty = reload = false;
        refresh();
        return true;
    }
    const EffectRack& chain() const noexcept override { return rack; }
    void addEffect (const juce::PluginDescription& plugin, int index) override
    {
        if (rule.profile.isEmpty())
        {
            owner.selectApplication (this);
            EffectRecord first;
            first.plugin = plugin;
            if (owner.onNewProfile) owner.onNewProfile ({ first });
            return;
        }
        const bool append = ! loaded;
        if (! load()) return;
        owner.selectApplication (this);
        expanded = true;
        EffectRecord record;
        record.plugin = plugin;
        const auto id = record.id;
        rack.insertRecord (std::move (record), append ? rack.size() : index);
        changed();
        panel.selectEffect (id);
    }
    void removeEffect (const juce::String& id) override { if (rack.remove (id)) changed(); }
    void moveEffect (const juce::String& id, int index) override { if (rack.move (id, index)) changed(); }
    void setBypassed (const juce::String& id, bool bypassed) override
    {
        if (! bypassed) rack.setUnloaded (id, false);
        if (rack.setBypassed (id, bypassed))
        {
            owner.applications.bypass (rule, id, bypassed);
            changed (false);
        }
    }
    void setAllBypassed (bool bypassed) override
    {
        if (rule.bypassed == bypassed || ! rack.setAllBypassed (bypassed)) return;
        auto next = rule;
        next.bypassed = bypassed;
        if (! commit (next)) rack.setAllBypassed (rule.bypassed);
    }
    bool hasRemoteHost() const override { return true; }
    void setUnloaded (const juce::String& id, bool unloaded) override
    {
        if (unloaded && ! flush()) return;
        if (rack.setUnloaded (id, unloaded)) changed (false);
    }
    void reloadEffect (const juce::String& id) override
    {
        if (app.pluginsPaused()) return report (ApplicationSheet::describe ({ State::paused }));
        const auto index = rack.indexOf (id);
        if (index < 0 || ! app.catalog().resolve (rack[index].record.plugin)) return report (tr (Text::pluginNotScanned));
        if (const auto result = app.loadFromCatalog (rack, id); result.failed()) return report (result.getErrorMessage());
        changed();
    }
    void openEditor (const juce::String& id) override
    {
        const auto index = rack.indexOf (id);
        if (index < 0 || ! canOpen (rack[index])) return;
        if (! rack[index].editorWindow && owner.applications.read (rule).editorHost)
        {
            if (! owner.applications.openEditor (rule, id)) report (tr (Text::pluginStuck));
            return;
        }
        if (app.pluginsPaused()) return report (ApplicationSheet::describe ({ State::paused }));
        if (! rack[index].isLoaded())
            if (const auto result = app.loadFromCatalog (rack, id); result.failed()) return report (result.getErrorMessage());
        if (! rack.openApplicationEditor (id)) report (tr (Text::pluginStuck));
        else if (BuiltinEffect::resolve (rack[index].record.plugin)) startTimerHz (4);
    }
    void refresh()
    {
        source.setTitle (tr (Text::appSource));
        source.setText (name(), quiet);
        source.setTooltip (rule.paths().joinIntoString ("\n"));
        fold.setIcon (expanded ? theme::Icon::chevronDown : theme::Icon::chevronRight);
        power.setToggleState (rule.enabled, quiet);
        const auto title = [] (IconButton& button, const juce::String& text) { button.setTitle (text); button.setTooltip (text); };
        title (power, tr (rule.enabled ? Text::appDisable : Text::appEnable, { name() }));
        title (fold, tr (expanded ? Text::foldGroup : Text::unfoldGroup));
        title (settings, tr (Text::appSettings, { name() }));
        title (remove, tr (Text::remove) + ": " + name());
        title (create, tr (Text::newProfile));
        profiles.refresh (app, rule.profile, true);
        if (rule.profile.isNotEmpty() && ! profiles.getSelectedId()) profiles.setTextWhenNothingSelected (tr (Text::appProfileMissing));
        for (auto* child : std::initializer_list<juce::Component*> { &details, &panel })
            child->setVisible (expanded);
        panel.refresh();
        updateDetails();
        repaint();
    }
    void updateMeter (double seconds)
    {
        const auto reading = owner.applications.read (rule);
        meter.setPeak (reading.state == State::playing ? reading.output : 0, seconds);
    }
    void updateDetails()
    {
        const auto reading = owner.applications.read (rule);
        const auto* out = app.endpoints().find (rule.resolveOutput (app.endpoints().endpoints()), EndpointDirection::render);
        const auto status = reading.state == State::sarMissing ? tr (Text::appSettings, { name() }) + " → " + tr (Text::installDriver)
                                                               : ApplicationSheet::describe (reading, rule);
        const auto text = (rule.followsWindows() ? tr (Text::cableFollow) + ": " : juce::String())
                        + (out ? out->name : tr (Text::directUnavailable)) + "   ·   " + status;
        power.setTooltip (power.getTitle() + "\n" + text);
        meter.setTooltip (text);
        const auto edited = pending();
        const auto notify = edited == profiles.isEnabled() && owner.selectedApp == this;
        const bool idleVoice = reading.state == State::ready && appOutputs::communicationsOnly (rule.path);
        const bool problem = ApplicationSheet::isWarning (reading, rule);
        const bool call = reading.voiceOutput != ApplicationAudio::VoiceOutput::none;
        details.setText (edited ? tr (Text::appDraft) : (problem || idleVoice || call) ? status : text, quiet);
        details.setColour (juce::Label::textColourId, edited || problem ? theme::warning : idleVoice ? theme::text : theme::secondaryText);
        details.setTooltip (edited ? details.getText() : text);
        power.setEnabled (! edited);
        remove.setEnabled (! edited);
        profiles.setEnabled (! edited);
        create.setEnabled (! edited);
        if (notify && owner.onProfileChanged) owner.onProfileChanged();
    }
    void resized() override
    {
        auto row = getLocalBounds().removeFromTop (header).reduced (6, (header - theme::controlHeight) / 2).translated (0, -1);
        row.removeFromLeft (18);
        fold.setBounds (row.removeFromLeft (30));
        row.removeFromLeft (8);
        power.setBounds (row.removeFromLeft (30));
        row.removeFromLeft (LevelMeter::deviceLabelWidth);
        for (auto* button : { &remove, &settings, &create })
        {
            button->setBounds (row.removeFromRight (30));
            row.removeFromRight (getWidth() < 610 ? 2 : 8);
        }
        layoutSource (row, source, profiles);
        meter.setBounds (power.getRight(), header / 2, source.getRight() - power.getRight(),
                         source.getBottom() + LevelMeter::deviceBarSpace - header / 2);
        auto info = getLocalBounds().withTrimmedTop (header).removeFromTop (infoHeight).reduced (theme::gap, 5);
        details.setBounds (info);
        panel.setBounds (getLocalBounds().withTrimmedTop (header + infoHeight).withTrimmedBottom (8));
    }
    void paint (juce::Graphics& g) override
    {
        RowMotion::paint (g, getLocalBounds(), owner.selectedApp == this);
        g.setColour (theme::text);
        g.setFont (theme::font());
        g.drawText (tr (Text::appShort), power.getRight(), source.getY(), LevelMeter::deviceLabelWidth,
                    header / 2 - source.getY(), juce::Justification::centred);
        drawProfileLabel (g, profiles);
    }
private:
    // An editor opened while the application was starting still belongs to the silent draft.
    void timerCallback() override
    {
        if (juce::ModifierKeys::getCurrentModifiers().isAnyMouseButtonDown()) return;
        for (int i = 0; i < rack.size(); ++i)
        {
            const auto& fx = rack[i];
            if (! fx.editorWindow || ! BuiltinEffect::resolve (fx.record.plugin)) continue;
            auto* window = dynamic_cast<juce::DocumentWindow*> (fx.editorWindow.get());
            if (! window || ! window->isVisible()) continue;
            if (! owner.applications.read (rule).editorHost || window->isMinimised()) return;
            if (! flush (false)) return stopTimer();
            if (owner.applications.openEditor (rule, fx.record.id)) window->closeButtonPressed();
            return;
        }
        stopTimer();
    }

    int bodyHeight() const
    {
        const auto fixed = infoHeight + ChainPanel::embeddedHeader + 8;
        const auto capacity = juce::jmax (2, (owner.viewport.getHeight() - 2 * header - fixed) / ChainPanel::rowHeight);
        return fixed + juce::jlimit (1, capacity, rack.size()) * ChainPanel::rowHeight;
    }
    void report (const juce::String& message) { app.report (AppController::Page::direct, message); }
    static juce::int64 signature (const std::vector<EffectRecord>& effects)
    {
        return juce::JSON::toString (ProfileStore::encodeEffects (effects), true).hashCode64();
    }
    bool commit (const Rule& next)
    {
        if (! owner.applications.save (next, false, rule.path))
        {
            report (tr (Text::appSaveError));
            refresh();
            return false;
        }
        update (next);
        if (owner.onProfileChanged) owner.onProfileChanged();
        return true;
    }
    bool load()
    {
        if (loaded) return true;
        Profile profile;
        juce::String warning;
        if (rule.profile.isNotEmpty() && (ProfileStore (app.paths().profiles()).load (rule.profile, profile, warning).failed()
                                          || profile.id != rule.profile))
        {
            report (tr (Text::appProfileMissing));
            return false;
        }
        if (warning.isNotEmpty()) report (warning);
        original = signature (profile.effects);
        loaded = rack.setRecords (std::move (profile.effects));
        rack.setAllBypassed (rule.bypassed);
        return loaded;
    }
    void resetDraft()
    {
        dirty = loaded = reload = false;
        rack.setAllBypassed (false);
        rack.setRecords ({});
        while (rack.discardSpare()) {}
        panel.clearSelection();
        if (expanded) load();
        refresh();
        owner.layoutGroups();
    }
    void changed (bool structural = true)
    {
        dirty = true;
        reload |= structural;
        flush (structural);
        owner.layoutGroups();
    }
    AppController& app;
    struct Draft : ChainRunner { bool isProcessing() const noexcept override { return false; } } draft;
    EffectRack rack { draft };
    ChainPanel panel { *this };
    IconButton fold { theme::Icon::chevronRight }, power { theme::Icon::power }, create { theme::Icon::plus },
               settings { theme::Icon::sliders }, remove { theme::Icon::close };
    LevelMeter meter { LevelMeter::Layout::deviceHeader };
    DropDown source;
    ProfileBox profiles;
    TextLabel details { theme::secondaryText };
    juce::int64 original = 0;
    bool reload = false;
    bool expanded = false, loaded = false, dirty = false;
};

DirectPage::DirectPage (AppController& appController, DirectRoutes& directRoutes)
    : controller (appController), routes (directRoutes), applications (appController.paths()), plugins (appController),
      monitor (appController, [this] () -> const Endpoint*
      {
          if (routes.isChangingSetup())
              return nullptr;
          const auto* route = selectedRoute();
          return routes.monitorInput (route && route->direction == EndpointDirection::capture ? route->device().id : juce::String());
      }),
      workspace ({ { &devicesPanel, "devices", 0, 260, true }, { &monitor, "monitoring", 296, MonitorPanel::height, false },
                   { &plugins, "plugins", 306, 240, true } }, "devices,monitoring|plugins", 2),
      notice (appController, AppController::Page::direct)
{
    for (auto* child : std::initializer_list<juce::Component*> { &hint, &input, &output, &applicationButton, &startStop, &mute, &sound, &workspace })
        addAndMakeVisible (child);
    devicesPanel.addAndMakeVisible (viewport);
    devicesPanel.addChildComponent (unrolling);
    devicesPanel.addChildComponent (notice);
    notice.onRecoverAudio = [this] (int serial)
    {
        if (onQuestion)
            onQuestion (Text::recoverAudio, tr (Text::restartAudioQuestion), Text::recoverAudio,
                        [self = SafePointer<DirectPage> (this), serial]
                        {
                            if (self)
                                self->routes.recoverAudio (serial);
                        });
    };
    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    auto arrangement = controller.appSettings().directPanelArrangement;
    if (! arrangement.contains ("monitoring"))
        arrangement = arrangement.replace ("devices", "devices,monitoring");
    workspace.setArrangement (arrangement);
    workspace.onArranged = [this] { controller.setDirectPanelArrangement (workspace.arrangement()); };
    input.onClick = [this] { addRoute (EndpointDirection::capture); };
    output.onClick = [this] { addRoute (EndpointDirection::render); };
    startStop.onClick = [this] { routes.setEffectsStopped (! routes.areEffectsStopped()); };
    mute.onClick = [this] { controller.setMuted (! controller.appSettings().muted); };
    sound.onClick = openRecordingDevices;
    applications.pluginsPaused = [this] { return controller.pluginsPaused(); };
    applications.onProfileEdit = [this] (const auto& path)
    {
        for (auto* row : appRows)
            if (row->rule.includes (path)) row->flush (false);
    };
    applicationButton.actions = [this] { return applicationChoices(); };
    plugins.onAdd = [this] (const auto& plugin)
    {
        if (selectedApp)
        {
            selectedApp->addEffect (plugin, selectedApp->chain().size());
            viewport.setViewPosition (0, selectedApp->getY());
        }
        else if (selected)
        {
            selected->addEffect (plugin, selected->chain().size());
            viewport.setViewPosition (0, selected->getY());
        }
    };
}

DirectPage::~DirectPage()
{
    onProfileChanged = {};
    for (auto* row : appRows) row->flush();
}

bool DirectPage::cancelDrag()
{
    if (dragged)
    {
        endGroupDrag (false);
        return true;
    }
    return workspace.cancelDrag();
}

void DirectPage::updateMeters (double seconds)
{
    for (auto* row : appRows)
        if (row->getBounds().intersects (viewport.getViewArea())) row->updateMeter (seconds);
    for (auto* group : groups)
        group->updateMeter (seconds);
}

void DirectPage::updateMetrics()
{
    for (auto* row : appRows)
        if (row->getBounds().intersects (viewport.getViewArea())) row->updateDetails();
    for (auto* group : groups)
        if (group->getBounds().intersects (viewport.getViewArea()))
            group->updateDetails();
}

DirectRoute* DirectPage::selectedRoute() const
{
    return selected ? &selected->deviceRoute() : nullptr;
}

juce::String DirectPage::selectedApplication() const { return selectedApp ? selectedApp->rule.path : juce::String(); }

juce::String DirectPage::selectedProfile() const
{
    return selectedApp ? selectedApp->rule.profile : selected ? selected->deviceRoute().sourceProfile() : juce::String();
}

void DirectPage::saveApplicationProfile (const juce::String& name)
{
    if (selectedApp) selectedApp->flush (true, name);
}

void DirectPage::selectApplication (ApplicationRow* row)
{
    if (selectedApp == row) return;
    selectedApp = row;
    selected = nullptr;
    routes.updateMeterInput (nullptr);
    monitor.refresh();
    content.repaint();
    if (onProfileChanged) onProfileChanged();
}

std::vector<DropDown::Action> DirectPage::applicationChoices (ApplicationRow* current)
{
    std::vector<DropDown::Action> result;
    const SafePointer<ApplicationRow> target (current);
    juce::StringArray saved;
    for (const auto& rule : applications.rules()) saved.addArray (rule.paths());
    const auto simulated = controller.simulatesCables();
    auto choices = appOutputs::playbackChoices (
        simulated ? appOutputs::Sessions() : appOutputs::list (false, true, true).value_or (appOutputs::Sessions()),
        simulated ? std::vector<appOutputs::Process>() : appOutputs::running(), saved);
    for (auto& session : choices)
    {
        const auto path = session.path;
        const auto exe = juce::File (path);
        auto label = exe.getFileName();
        if (std::ranges::any_of (choices, [&] (const auto& other)
            { return other.path != path && juce::File (other.path).getFileName().equalsIgnoreCase (exe.getFileName()); }))
            label += "   ·   " + exe.getParentDirectory().getFileName();
        auto& action = result.emplace_back (label, [this, path, target]
        {
            if (target) target->toggle (path);
            else addApplication (path);
        });
        action.status = tr (session.pid || session.sessionPid || ! session.meters.empty() ? Text::appPlayable : Text::appClosed);
        if (target)
        {
            action.checked = [target, path] { return target && target->rule.includes (path); };
            if (saved.contains (path, true) && ! target->rule.includes (path))
            {
                action.invoke = {};
                action.status = tr (Text::appOtherRow);
            }
        }
        if (! session.meters.empty())
            action.hasSignal = [audio = session] { return audio.hasSignal(); };
    }
    result.push_back ({ tr (Text::browseApplication), [this, target]
    {
        chooser = std::make_unique<juce::FileChooser> (tr (Text::applicationAudio), juce::File(), "*.exe");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
            [self = SafePointer<DirectPage> (this), target] (const juce::FileChooser& result)
            {
                if (! self || ! result.getResult().existsAsFile()) return;
                const auto path = result.getResult().getFullPathName();
                if (! target) self->addApplication (path);
                else if (! target->rule.includes (path)) target->toggle (path);
            });
    } });
    return result;
}

void DirectPage::addApplication (const juce::String& path)
{
    for (auto* row : appRows)
        if (row->rule.includes (path))
        {
            selectApplication (row);
            viewport.setViewPosition (0, row->getY());
            return;
        }
    const auto rule = ApplicationAudio::Rule::forNewApplication (path);
    const auto outputId = rule.resolveOutput (controller.endpoints().endpoints());
    if (outputId.isEmpty())
        return controller.report (AppController::Page::direct, tr (Text::appNoOutput));
    if (! applications.save (rule))
        return controller.report (AppController::Page::direct, tr (Text::appSaveError));
    applicationsChanged (path);
    if (selectedApp) selectedApp->showSetup();
    if (controller.simulatesCables()) return;
    const auto state = CaptureSetup (CaptureSetup::Places::ofWindows()).streamState (outputId);
    if (state != CaptureSetup::StreamState::installed) editApplication (path);
}

void DirectPage::editApplication (const juce::String& path)
{
    if (onApplications) onApplications (applications, path);
}

bool DirectPage::canEditApplication (const juce::String& path) const
{
    for (auto* row : appRows)
        if (row->rule.includes (path)) return ! row->pending();
    return true;
}

bool DirectPage::flushApplication (ApplicationAudio::Rule& draft)
{
    for (auto* row : appRows)
        if (row->rule.includes (draft.path))
        {
            if (! row->flush()) return false;
            if (draft.profile != row->rule.profile) draft.bypassed = false;
            break;
        }
    return true;
}

void DirectPage::syncApplications()
{
    const auto& rules = applications.rules();
    for (int i = appRows.size(); --i >= 0;)
        if (std::ranges::find (rules, appRows[i]->rule.path, &ApplicationAudio::Rule::path) == rules.end())
        {
            cancelDrag();
            if (selectedApp == appRows[i]) select (groups.getFirst());
            rows.removeFirstMatchingValue (appRows[i]);
            appRows.remove (i);
        }
    for (const auto& rule : rules)
    {
        ApplicationRow* found = nullptr;
        for (auto* row : appRows)
            if (row->rule.path == rule.path) found = row;
        if (! found)
        {
            found = appRows.add (new ApplicationRow (*this, rule));
            rows.add (found);
            content.addAndMakeVisible (found);
        }
        if (found->rule != rule) found->update (rule);
        else found->refresh();
    }
    if (! selected && ! selectedApp && groups.isEmpty()) selectApplication (appRows.getFirst());
}

void DirectPage::applicationsChanged (const juce::String& path)
{
    cancelDrag();
    unrolling.finish();
    syncApplications();
    saveRowOrder();
    layoutGroups();
    for (auto* row : appRows)
        if (row->rule.path == path)
        {
            selectApplication (row);
            viewport.setViewPosition (0, row->getY());
        }
    if (onProfileChanged) onProfileChanged();
}

void DirectPage::restoreRowOrder()
{
    // Device order already lives in the APO drafts. Only fill the gaps with matching applications.
    rows.clear();
    int device = 0;
    for (const auto& path : controller.appSettings().directRowOrder)
    {
        if (path.isEmpty())
        {
            if (device < groups.size()) rows.add (groups[device++]);
            continue;
        }
        for (auto* app : appRows)
            if (app->rule.path.equalsIgnoreCase (path)) rows.addIfNotAlreadyThere (app);
    }
    for (auto* app : appRows) rows.addIfNotAlreadyThere (app);
    while (device < groups.size()) rows.add (groups[device++]);
}

void DirectPage::saveRowOrder()
{
    juce::StringArray order;
    for (auto* row : rows)
        if (auto* app = dynamic_cast<ApplicationRow*> (row)) order.add (app->rule.path);
        else order.add ("");
    // Trailing devices are appended automatically, including newly discovered endpoints.
    while (! order.isEmpty() && order[order.size() - 1].isEmpty()) order.remove (order.size() - 1);
    controller.setDirectRowOrder (std::move (order));
}

void DirectPage::chooseProfile (const juce::String& id)
{
    if (selectedApp)
        selectedApp->chooseProfile (id);
    else if (selected)
        selected->chooseProfile (id);
    if (onProfileChanged)
        onProfileChanged();
}

void DirectPage::importEqualizer()
{
    if (routes.isChangingSetup() || routes.fileState() == DirectRoutes::FileState::unreadable)
        return;
    chooser = std::make_unique<juce::FileChooser> (tr (Text::importApo), juce::File(), "*.txt");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [self = juce::Component::SafePointer<DirectPage> (this)] (const juce::FileChooser& result)
        {
            if (! self || ! result.getResult().existsAsFile() || ! self->onQuestion)
                return;
            auto data = EqualizerImport::read (result.getResult(), self->controller.catalog(), self->controller.endpoints().endpoints());
            if (data.drafts.empty())
                return self->controller.report (AppController::Page::direct, tr (Text::apoFailed));
            const auto question = tr (Text::apoPreview, { juce::String (data.groups), juce::String (data.drafts.size()),
                juce::String (data.enabled), juce::String (data.skipped),
                data.missing.isEmpty() ? "-" : data.missing.joinIntoString (", ").substring (0, 130) });
            self->onQuestion (Text::importApo, question, Text::importApo, [self, drafts = std::move (data.drafts)]() mutable
            {
                if (! self)
                    return;
                const auto before = self->routes.all().size();
                if (! self->routes.appendDrafts (std::move (drafts)))
                    return self->controller.report (AppController::Page::direct, tr (Text::apoFailed));
                for (auto i = before; i < self->routes.all().size(); ++i)
                    self->addGroup (*self->routes.all()[i]);
                self->refresh (true);
                auto* first = self->groups[static_cast<int> (before)];
                self->select (first);
                self->viewport.setViewPosition (0, first->getY());
            });
        });
}

void DirectPage::updateHint()
{
    using State = DirectRoutes::FileState;
    const auto state = routes.fileState();
    const auto message = state == State::unreadable ? Text::directReadFailed : state == State::saveFailed ? Text::directSaveFailed
                        : state == State::recovered ? Text::directRecovered : Text::directHint;
    hint.setText (tr (message), juce::dontSendNotification);
    hint.setTooltip (routes.saveError());
    hint.setColour (juce::Label::textColourId, state == State::unreadable || state == State::saveFailed ? theme::warning : theme::secondaryText);
}

void DirectPage::select (Group* group)
{
    if (selected != group || selectedApp)
    {
        selectedApp = nullptr;
        selected = group;
        routes.updateMeterInput (selectedRoute());
        monitor.refresh();
        content.repaint();
        if (onProfileChanged)
            onProfileChanged();
    }
}

DirectPage::Group& DirectPage::addGroup (DirectRoute& route)
{
    auto* group = groups.add (new Group (*this, route));
    rows.add (group);
    content.addAndMakeVisible (group);
    return *group;
}

void DirectPage::addRoute (EndpointDirection direction, DeviceChoice device)
{
    auto& group = addGroup (routes.add (direction, std::move (device)));
    select (&group);
    group.refresh (true);
    layoutGroups();
    if (group.getBottom() > viewport.getViewPositionY() + viewport.getViewHeight())
        viewport.setViewPosition (0, group.getY());
}

void DirectPage::removeRoute (const DirectRoute& route)
{
    cancelDrag();
    for (int i = groups.size(); --i >= 0;)
        if (groups[i]->shows (route))
        {
            if (selected == groups[i])
                select (nullptr);
            rows.removeFirstMatchingValue (groups[i]);
            groups.remove (i); // before the route, whose chain it shows
        }
    routes.remove (route);
    saveRowOrder();
    if (! selected && ! selectedApp)
    {
        if (groups.isEmpty()) selectApplication (appRows.getFirst());
        else select (groups.getLast());
    }
    layoutGroups();
}

void DirectPage::refresh (bool recheck)
{
    devicesPanel.setTitle (tr (Text::audioSources));
    input.setButtonText (tr (Text::addInput));
    applicationButton.setButtonText (tr (Text::addApplication));
    applicationButton.setTooltip (tr (Text::applicationAudioHint));
    output.setButtonText (tr (Text::addOutput));
    sound.setButtonText (tr (Text::openSoundSettings));
    sound.setTooltip (tr (Text::cableSoundHint));
    startStop.setButtonText (tr (routes.hasDevices() && ! routes.areEffectsStopped() ? Text::stop : Text::start));
    startStop.setEnabled (routes.canToggleEffects());
    mute.setButtonText (tr (controller.appSettings().muted ? Text::unmute : Text::mute));
    mute.setToggleState (controller.appSettings().muted, juce::dontSendNotification);
    plugins.refresh();
    const auto restore = ! initialised;
    if (restore)
    {
        initialised = true;
        recheck = true;
        const auto isWritable = routes.fileState() != DirectRoutes::FileState::unreadable;
        input.setEnabled (isWritable);
        output.setEnabled (isWritable);
        for (const auto& route : routes.all())
            addGroup (*route);
        select (groups.getFirst());
        if (routes.fileState() == DirectRoutes::FileState::fresh)
            addRoute (EndpointDirection::capture, controller.appSettings().input);
    }
    syncApplications();
    if (restore) restoreRowOrder();
    updateHint();
    monitor.refresh();
    notice.refresh();
    for (auto* group : groups)
        group->refresh (recheck);
    resized();
}

void DirectPage::resized()
{
    auto area = getLocalBounds();
    auto toolbar = area.removeFromTop (theme::controlHeight).withTrimmedRight (Workspace::scrollBarSpace);
    const bool compact = toolbar.getWidth() < 1070;
    const auto gap = compact ? 6 : 10;
    input.setBounds (toolbar.removeFromLeft (compact ? 132 : 164));
    toolbar.removeFromLeft (gap);
    output.setBounds (toolbar.removeFromLeft (compact ? 140 : 164));
    toolbar.removeFromLeft (gap);
    applicationButton.setBounds (toolbar.removeFromLeft (compact ? 188 : 210));
    sound.setBounds (toolbar.removeFromRight (compact ? 202 : 224));
    toolbar.removeFromRight (gap);
    mute.setBounds (toolbar.removeFromRight (compact ? 124 : 136));
    toolbar.removeFromRight (gap);
    startStop.setBounds (toolbar.removeFromRight (compact ? 96 : 120));
    auto info = area.removeFromTop (42).withTrimmedRight (Workspace::scrollBarSpace);
    hint.setBounds (info);
    const auto bounds = area.withTrimmedTop (-4);
    if (workspace.getBounds() != bounds)
        workspace.setBounds (bounds);
    else
        devicesPanel.resized();
}

void DirectPage::Devices::resized()
{
    const auto area = contentArea().withTrimmedTop (21).withTrimmedBottom (theme::gap);
    if (owner.viewport.getBounds() != area)
        owner.unrolling.finish();
    owner.viewport.setBounds (area);
    owner.layoutGroups();
    owner.notice.placeAtBottom (area.withWidth (owner.content.getWidth()));
}

void DirectPage::dragGroup (Row& group, int pointer)
{
    if (! dragged)
    {
        unrolling.finish();
        dragged = &group;
        group.toFront (false);
        liftedRow = std::make_unique<LiftedRow> (group);
        devicesPanel.addAndMakeVisible (*liftedRow);
        group.setAlpha (0.0f);
    }

    dragPointer = pointer;
    const auto visibleTop = group.dragTop (pointer);
    const auto top = visibleTop + viewport.getViewPositionY();
    group.positionAt (top);
    liftedRow->moveTo (viewport.getX(), viewport.getY() + visibleTop);
    dropIndex = 0;
    int y = 0;
    for (auto* other : rows)
        if (other != dragged)
        {
            const auto pitch = other->getHeight();
            if (top < y + pitch * 0.5)
                break;
            y += pitch;
            ++dropIndex;
        }
    motion.start (true);
}

void DirectPage::endGroupDrag (bool commit)
{
    auto* group = std::exchange (dragged, nullptr);
    group->stopDragging();
    liftedRow.reset();
    group->setAlpha (1.0f);
    const auto index = rows.indexOf (group);
    if (commit && index != dropIndex)
    {
        rows.move (index, dropIndex);
        if (auto* device = dynamic_cast<Group*> (group))
        {
            const auto from = groups.indexOf (device);
            int to = 0;
            for (int i = 0; i < dropIndex; ++i)
                if (dynamic_cast<Group*> (rows[i])) ++to;
            if (from != to)
            {
                if (routes.move (from, to)) groups.move (from, to);
                else rows.move (dropIndex, index);
            }
        }
        saveRowOrder();
    }
    layoutGroups (true);
}

void DirectPage::layoutGroups (bool animate)
{
    plugins.setEnabled (! groups.isEmpty() || ! appRows.isEmpty());
    int height = 0;
    for (auto* group : rows)
        height += group->preferredHeight();
    // Both animation snapshots must fit the same columns, even when the scrollbar appears.
    const auto width = juce::jmax (0, viewport.getWidth() - viewport.getScrollBarThickness() - 4);
    const auto resizedContent = content.getHeight() != height || content.getWidth() != width;
    content.setSize (width, height);
    for (auto* group : rows)
        group->setSize (width, group->preferredHeight());
    if (animate || dragged)
        motion.start (dragged != nullptr);
    else if (resizedContent || ! motion.active() || ! isShowing())
        slideGroups (0.0, 1.0);
}

bool DirectPage::slideGroups (double seconds, double share)
{
    if (dragged && motion.active())
    {
        if (! isMouseButtonDownAnywhere())
            endGroupDrag (false);
        else if (RowMotion::scroll (viewport, dragPointer, seconds))
            dragGroup (*dragged, dragPointer);
    }
    bool moving = dragged != nullptr;
    int y = 0, index = 0;
    for (auto* group : rows)
    {
        if (group == dragged)
            continue;
        if (dragged && index++ == dropIndex)
            y += dragged->getHeight();
        moving |= group->slideTo (y, share);
        y += group->getHeight();
    }
    return moving;
}
