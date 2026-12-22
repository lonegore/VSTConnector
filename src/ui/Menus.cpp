#include "ui/Menus.h"

#include "app/Strings.h"
#include "ui/MainView.h"

juce::PopupMenu menus::profileCommands (AppController& controller, MainView& view)
{
    const auto hasProfile = controller.activeProfileId().isNotEmpty();
    juce::PopupMenu menu;
    menu.addItem (tr (Text::newProfile), [&view] { view.askForNewProfile(); });
    juce::PopupMenu::Item save (tr (Text::save));
    save.shortcutKeyDescription = "Ctrl+S";
    menu.addItem (save.setEnabled (hasProfile).setAction ([&controller] { controller.saveProfile(); }));
    menu.addItem (tr (Text::saveProfileAs), hasProfile, false, [&view] { view.askForProfileCopy(); });
    menu.addItem (tr (Text::renameProfile), hasProfile, false, [&view] { view.askForProfileName(); });
    menu.addItem (tr (Text::deleteProfile), hasProfile, false, [&view] { view.askToDeleteProfile(); });
    menu.addSeparator();
    menu.addItem (tr (Text::importLightHost), [&view] { view.openImport(); });
    return menu;
}

namespace
{

juce::PopupMenu effectMenu (AppController& controller)
{
    juce::PopupMenu menu;
    const auto& chain = controller.chain();

    for (int index = 0; index < chain.size(); ++index)
    {
        const auto& effect = chain[index];
        const auto id = effect.record.id;
        const auto isBypassed = effect.record.bypassed;
        juce::PopupMenu commands;
        commands.addItem (tr (Text::open), effect.isLoaded(), false, [&controller, id] { controller.openEditor (id); });
        commands.addItem (tr (Text::bypass), true, isBypassed, [&controller, id, isBypassed] { controller.setBypassed (id, ! isBypassed); });
        commands.addSeparator();
        commands.addItem (tr (Text::moveUp), index > 0, false, [&controller, id, index] { controller.moveEffect (id, index - 1); });
        commands.addItem (tr (Text::moveDown), index + 1 < chain.size(), false, [&controller, id, index] { controller.moveEffect (id, index + 1); });
        commands.addSeparator();
        commands.addItem (tr (Text::removeEffect), [&controller, id] { controller.removeEffect (id); });
        menu.addSubMenu (effect.record.plugin.name, std::move (commands), true, nullptr, effect.isLoaded() && ! isBypassed);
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

} // namespace

juce::PopupMenu menus::tray (AppController& controller, MainView& view, const std::function<void()>& showWindow, const std::function<void()>& quit)
{
    const auto status = controller.status();
    const auto isActive = status != AppController::Status::stopped && status != AppController::Status::error;
    const auto isMuted = controller.appSettings().muted;
    const auto isListening = controller.audioState().isListening();

    juce::PopupMenu profiles;

    for (const auto& profile : controller.profiles())
        profiles.addItem (profile.name, true, profile.id == controller.activeProfileId(),
                          [&controller, id = profile.id] { controller.switchProfile (id); });

    juce::PopupMenu menu;
    menu.addItem (tr (Text::showWindow), showWindow);
    menu.addSeparator();
    menu.addItem (tr (isActive ? Text::stop : Text::start), [&controller] { controller.toggleRunning(); });
    menu.addItem (tr (Text::mute), true, isMuted, [&controller, isMuted] { controller.setMuted (! isMuted); });
    menu.addItem (tr (Text::listen), isListening || controller.audioState().isRunning(), isListening,
                  [&controller, isListening] { controller.setListening (! isListening); });
    menu.addSeparator();
    menu.addSubMenu (tr (Text::profile), std::move (profiles), ! controller.profiles().empty());
    menu.addSubMenu (tr (Text::activeEffects), effectMenu (controller), controller.chain().size() > 0);
    menu.addSubMenu (tr (Text::availablePlugins), catalogMenu (controller), ! controller.catalog().isEmpty());
    menu.addSeparator();
    menu.addItem (tr (Text::settings), [&view, showWindow]
    {
        showWindow();
        view.openSettings();
    });
    menu.addItem (tr (Text::exitProgram), quit);
    return menu;
}
