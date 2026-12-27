#include "ui/DirectPage.h"

#include "app/Strings.h"
#include "ui/ChainPanel.h"
#include "state/EqualizerImport.h"

class DirectPage::Group final : public juce::Component, public ChainController
{
public:
    Group (DirectPage& page, DirectRoute& shownRoute) : owner (page), controller (page.controller), route (shownRoute)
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

    juce::MouseCursor getMouseCursor() override
    {
        return onHandle (getMouseXYRelative()) ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor;
    }

    void mouseDown (const juce::MouseEvent& event) override
    {
        owner.select (this);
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
        if (hasKeyboardFocus (true))
            owner.select (this);
    }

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
        const auto& choice = route.device();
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
        devices.show (controller.endpoints(), route.direction, choice);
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
                           : route.needsRepair() ? juce::String() : tr (isEnabled ? Text::uninstallApoHint : Text::installApoHint));
        // Taking the effect out must always be possible.
        const auto canInstall = connected && (action == Text::manageApo || route.setup().obstacle == CaptureSetup::Obstacle::none);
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
        details.setTooltip (text);
        link.setToggleState (! others.isEmpty(), juce::dontSendNotification);
        link.setTooltip (others.isEmpty() ? tr (Text::linkDevice) : text);
    }

    int preferredHeight() const { return route.isExpanded() ? expandedHeight() : headerHeight; }

    int expandedHeight() const
    {
        const auto fixed = headerHeight + detailsHeight + ChainPanel::embeddedHeader + 8;
        // Keep the neighbouring device header in view even with a long chain.
        const auto reserve = owner.groups.size() > 1 ? headerHeight : 0;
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
        line.removeFromRight (8);
        check.setBounds (line.removeFromRight (30));
        line.removeFromRight (8);
        link.setBounds (line.removeFromRight (30));
        line.removeFromRight (8);
        profiles.setBounds (line.removeFromRight (juce::jmin (300, line.getWidth() / 3)));
        devices.setBounds (line.withTrimmedRight (76));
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
        g.setColour (theme::secondaryText);
        g.drawText (profiles.getTitle(), header.withLeft (devices.getRight()).withRight (profiles.getX() - 10), juce::Justification::centredRight);
    }

private:
    bool onHandle (juce::Point<int> point) const
    {
        return point.x < fold.getX() && point.y < headerHeight && owner.groups.size() > 1 && ! owner.routes.isChangingSetup();
    }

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
        const auto change = action == Text::manageApo ? Action::replaceEqualizer
                          : action == Text::uninstallApo ? Action::uninstall : Action::install;
        const auto name = isRepair ? owner.routes.namesToRepair().joinIntoString (", ") : route.device().label;
        const auto& file = route.setup().replaceableEqualizer;
        const auto question = change == Action::replaceEqualizer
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
        const auto result = controller.endpoints().format (route.device().id, endpoint);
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
        if (controller.endpoints().find (route.device().id, route.direction) == nullptr)
            return tr (Text::directUnavailable);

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
        if (controller.cableActive() && cable.id.equalsIgnoreCase (route.device().id))
            return problem (Text::captureTwice);
        return {};
    }

    static constexpr int headerHeight = RowMotion::height;
    static constexpr int detailsHeight = theme::controlHeight + 8;
    DirectPage& owner;
    const AppController& controller;
    DirectRoute& route;
    bool canDrag = false;
    int grabbedAt = 0;
    double position = 0.0;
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

DirectPage::DirectPage (AppController& appController, DirectRoutes& directRoutes)
    : controller (appController), routes (directRoutes), plugins (appController),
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
    for (auto* child : std::initializer_list<juce::Component*> { &hint, &input, &output, &startStop, &mute, &sound, &workspace })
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
    sound.onClick = [] { juce::URL ("ms-settings:sound").launchInDefaultBrowser(); };
    plugins.onAdd = [this] (const auto& plugin)
    {
        if (selected)
        {
            selected->addEffect (plugin, selected->chain().size());
            viewport.setViewPosition (0, selected->getY());
        }
    };
}

DirectPage::~DirectPage() = default;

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
    for (auto* group : groups)
        group->updateMeter (seconds);
}

void DirectPage::updateMetrics()
{
    for (auto* group : groups)
        if (group->getBounds().intersects (viewport.getViewArea()))
            group->updateDetails();
}

DirectRoute* DirectPage::selectedRoute() const
{
    return selected ? &selected->deviceRoute() : nullptr;
}

void DirectPage::chooseProfile (const juce::String& id)
{
    if (selected)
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
    if (selected != group)
    {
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
            groups.remove (i); // before the route, whose chain it shows
        }
    routes.remove (route);
    if (! selected)
        select (groups.getLast());
    layoutGroups();
}

void DirectPage::refresh (bool recheck)
{
    devicesPanel.setTitle (tr (Text::audioDevices));
    input.setButtonText (tr (Text::addInput));
    output.setButtonText (tr (Text::addOutput));
    sound.setButtonText (tr (Text::openSoundSettings));
    startStop.setButtonText (tr (routes.hasDevices() && ! routes.areEffectsStopped() ? Text::stop : Text::start));
    startStop.setEnabled (routes.canToggleEffects());
    mute.setButtonText (tr (controller.appSettings().muted ? Text::unmute : Text::mute));
    mute.setToggleState (controller.appSettings().muted, juce::dontSendNotification);
    plugins.refresh();
    if (! initialised)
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
    input.setBounds (toolbar.removeFromLeft (164));
    toolbar.removeFromLeft (10);
    output.setBounds (toolbar.removeFromLeft (164));
    sound.setBounds (toolbar.removeFromRight (224));
    toolbar.removeFromRight (10);
    mute.setBounds (toolbar.removeFromRight (136));
    toolbar.removeFromRight (10);
    startStop.setBounds (toolbar.removeFromRight (120));
    hint.setBounds (area.removeFromTop (42).withTrimmedRight (Workspace::scrollBarSpace));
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

void DirectPage::dragGroup (Group& group, int pointer)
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
    for (auto* other : groups)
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
    const auto index = groups.indexOf (group);
    if (commit && routes.move (index, dropIndex))
        groups.move (index, dropIndex);
    layoutGroups (true);
}

void DirectPage::layoutGroups (bool animate)
{
    plugins.setEnabled (! groups.isEmpty());
    int height = 0;
    for (auto* group : groups)
        height += group->preferredHeight();
    // Both animation snapshots must fit the same columns, even when the scrollbar appears.
    const auto width = juce::jmax (0, viewport.getWidth() - viewport.getScrollBarThickness() - 4);
    const auto resizedContent = content.getHeight() != height || content.getWidth() != width;
    content.setSize (width, height);
    for (auto* group : groups)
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
    for (auto* group : groups)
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
