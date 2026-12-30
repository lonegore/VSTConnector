#include "ui/Menus.h"

#include "app/AsioRoute.h"
#include "app/DirectRoutes.h"
#include "app/Strings.h"
#include "ui/HeaderBar.h"
#include "ui/MainView.h"

namespace
{

/** The chain may be gone before the user chooses. */
juce::PopupMenu effectMenu (ChainController& controller)
{
    using Chain = juce::WeakReference<ChainController>;
    juce::PopupMenu menu;
    const auto& chain = controller.chain();
    const auto command = [self = Chain (&controller)] (std::function<void (ChainController&)> action)
    {
        return [self, action = std::move (action)]
        {
            if (self != nullptr)
                action (*self);
        };
    };

    for (int index = 0; index < chain.size(); ++index)
    {
        const auto& effect = chain[index];
        const auto id = effect.record.id;
        const auto isBypassed = effect.record.bypassed;
        juce::PopupMenu commands;
        commands.addItem (tr (Text::open), controller.canOpen (effect), false, command ([id] (auto& target) { target.openEditor (id); }));
        commands.addItem (tr (Text::bypass), true, isBypassed, command ([id, isBypassed] (auto& target) { target.setBypassed (id, ! isBypassed); }));
        commands.addSeparator();
        commands.addItem (tr (Text::moveUp), index > 0, false, command ([id, index] (auto& target) { target.moveEffect (id, index - 1); }));
        commands.addItem (tr (Text::moveDown), index + 1 < chain.size(), false, command ([id, index] (auto& target) { target.moveEffect (id, index + 1); }));
        commands.addSeparator();
        commands.addItem (tr (Text::removeEffect), command ([id] (auto& target) { target.removeEffect (id); }));
        menu.addSubMenu (effect.record.plugin.name, std::move (commands), true, nullptr, effect.isAvailable() && ! isBypassed);
    }

    return menu;
}

juce::PopupMenu catalogMenu (AppController& controller)
{
    juce::PopupMenu menu;

    for (const auto& vendor : controller.catalog().vendors())
    {
        juce::PopupMenu plugins;

        for (const auto& plugin : vendor.plugins)
            plugins.addItem (shortName (plugin) + "  " + PluginHost::displayFormat (plugin),
                             [&controller, plugin] { controller.addEffect (plugin, controller.chain().size()); });

        menu.addSubMenu (vendor.name.isEmpty() ? tr (Text::unknownVendor) : vendor.name, std::move (plugins));
    }

    return menu;
}

/** One entry with the effects for each enabled microphone. False if there is none. */
bool addDirectRoutes (juce::PopupMenu& menu, const DirectRoutes& routes)
{
    auto isAny = false;

    for (const auto& route : routes.all())
        if (route->isEnabled())
        {
            if (! std::exchange (isAny, true))
                menu.addSectionHeader (tr (Text::directMode));

            auto effects = effectMenu (*route);
            if (route->chain().size() > 0)
            {
                effects.addSeparator();
                const auto isBypassed = route->chain().isAllBypassed();
                effects.addItem (tr (Text::bypassAll), true, isBypassed,
                                 [self = juce::WeakReference<ChainController> (route.get()), isBypassed]
                                 {
                                     if (self != nullptr)
                                         self->setAllBypassed (! isBypassed);
                                 });
            }
            menu.addSubMenu (route->device().label + " (" + statusName (route->status()) + ")", std::move (effects), route->chain().size() > 0);
        }

    return isAny;
}

} // namespace

juce::PopupMenu menus::tray (AppController& controller, MainView& view, const std::function<void()>& showWindow, const std::function<void()>& quit)
{
    const auto status = controller.status();
    const auto isActive = status != AppController::Status::stopped && status != AppController::Status::error;
    const auto isMuted = controller.appSettings().muted;
    const auto isListening = controller.isListening();

    juce::PopupMenu profiles;

    for (const auto& profile : controller.profiles())
        profiles.addItem (profile.name, true, profile.id == controller.activeProfileId(),
                          [&controller, id = profile.id] { controller.switchProfile (id); });

    juce::PopupMenu menu;
    menu.addItem (tr (Text::showWindow), showWindow);
    menu.addItem (tr (Text::virtualDevices), view.canOpenSheet(), false, [&view, showWindow]
    {
        showWindow();
        view.openVirtualDevices();
    });
    if (controller.needsCables())
    {
        juce::PopupMenu mute;
        mute.addItem (currentLanguage() == Language::russian ? juce::String::fromUTF8 ("Заглушить все") : "Mute all",
                      [&controller] { controller.muteCables ({}, true); });
        mute.addSeparator();
        for (const auto& cable : controller.virtualCables())
            if (cable.enabled)
                mute.addItem (cable.name, true, cable.mix.muted, [&controller, id = cable.id, muted = cable.mix.muted]
                              { controller.muteCables (id, ! muted); });
        menu.addSubMenu (currentLanguage() == Language::russian ? juce::String::fromUTF8 ("Заглушить кабели") : "Mute cables",
                         std::move (mute));
    }
    menu.addSeparator();
    menu.addItem (tr (Text::mute), true, isMuted, [&controller, isMuted] { controller.setMuted (! isMuted); });
    juce::PopupMenu voice;
    const auto addVoice = [&] (const juce::String& id, const juce::String& name, VoiceSpeed::Status state)
    {
        const auto enabled = controller.appSettings().voice (id).enabled;
        if (! enabled && ! state.draining)
            return;
        voice.addSectionHeader (name);
        voice.addItem (tr (id.isEmpty() ? Text::stop : Text::voiceOff), enabled, false, [&controller, id]
        {
            auto options = controller.appSettings().voice (id);
            options.enabled = false;
            controller.setVoice (id, options);
        });
        voice.addItem (tr (Text::voiceClear), [&controller, id]
        {
            controller.setVoice (id, controller.appSettings().voice (id), true);
        });
    };
    addVoice ({}, tr (Text::voiceCable), controller.voiceCable().voiceSpeed().status());
    for (const auto& route : controller.directRoutes().all())
        if (route->isEnabled() && route->direction == EndpointDirection::capture)
            addVoice (route->device().id, route->device().label, route->voiceStatus());
    if (voice.getNumItems() > 0)
        menu.addSubMenu (tr (Text::voiceSpeed), std::move (voice));
    if (auto& guitar = controller.asioRoute(); guitar.audio().isOpen())
    {
        juce::PopupMenu asio;
        asio.addItem (tr (Text::mute), true, guitar.audio().isMuted(), [&guitar] { guitar.toggleMute(); });
        asio.addItem (tr (Text::stop), [&guitar] { guitar.stop(); });
        menu.addSubMenu ("ASIO", std::move (asio));
    }
    menu.addSeparator();

    if (addDirectRoutes (menu, controller.directRoutes()))
        menu.addSectionHeader (tr (Text::cableTab));

    menu.addItem (tr (isActive ? Text::stop : Text::start), [&controller] { controller.toggleRunning(); });
    menu.addItem (tr (Text::listen), isListening || controller.audioState().isRunning(), isListening,
                  [&controller, isListening] { controller.setListening (! isListening); });
    menu.addSubMenu (tr (Text::profile), std::move (profiles), ! controller.profiles().empty());
    menu.addSubMenu (tr (Text::activeEffects), effectMenu (controller), controller.chain().size() > 0);
    menu.addSubMenu (tr (Text::availablePlugins), catalogMenu (controller), ! controller.catalog().isEmpty());
    menu.addSeparator();
    menu.addItem (tr (Text::settings), view.canOpenSheet(), false, [&view, showWindow]
    {
        showWindow();
        view.openSettings();
    });
    menu.addSeparator();
    menu.addItem (tr (Text::exitAll), [&controller, quit]
    {
        if (controller.directRoutes().stopForExit (true))
            quit();
    });
    menu.addItem (tr (Text::exitApo), [&controller, quit]
    {
        if (controller.directRoutes().stopForExit (false))
            quit();
    });
    menu.addItem (tr (Text::exitProgram), quit);
    return menu;
}
