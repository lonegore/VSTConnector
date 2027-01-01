#include "TestSupport.h"
#include "app/AppPaths.h"
#include "app/Strings.h"
#include "audio/CableDefaults.h"
#include "audio/CableGate.h"
#include "audio/AppOutputs.h"
#include "audio/ApplicationAudio.h"
#include "audio/EndpointCatalog.h"
#include "plugins/PluginCatalog.h"
#include "state/AtomicFile.h"
#include "state/CableStore.h"
#include "state/ConfigArchive.h"
#include "state/BuiltinPresets.h"
#include "state/DirectDrafts.h"
#include "state/ProfileStore.h"
#include "state/SessionGuard.h"
#include "state/Settings.h"
#include "audio/Wasapi.h"

#include <windows.h>
#include <propsys.h>
#include "audio/CableProperties.h"
#include <propvarutil.h>

namespace
{

class StateTests final : public juce::UnitTest
{
public:
    StateTests() : UnitTest ("State", "State") {}

    void runTest() override
    {
        verifyProfiles();
        verifyArchive();
        verifyDrafts();
        verifyCables();
        verifyAppOutputs();
        verifyApplicationAudio();
        verifyCableGate();
        verifyCableDefaults();
        verifyWriteFailure();
        verifySettings();
        verifySessionGuard();
        verifyTexts();
    }

private:
    static Profile makeProfile (const juce::String& name)
    {
        Profile profile;
        profile.name = name;

        for (int index = 0; index < 3; ++index)
        {
            EffectRecord effect;
            effect.plugin.name = "Effect " + juce::String (index);
            effect.plugin.pluginFormatName = index == 1 ? "VST3" : "VST";
            effect.plugin.uniqueId = -5 - index;
            effect.plugin.fileOrIdentifier = juce::String::fromUTF8 ("C:\\Плагины\\x.dll");
            effect.bypassed = index == 2;
            effect.state.setSize (static_cast<size_t> (index * 1000), true);

            if (index > 0)
                effect.state[0] = static_cast<char> (0x80 + index);

            profile.effects.push_back (std::move (effect));
        }

        return profile;
    }

    void verifyApplicationAudio()
    {
        beginTest ("Playback picker ranks signal over open silent streams and filters background processes");
        appOutputs::Session silent, playing;
        silent.path = "C:\\Tools\\Audio.exe";
        silent.activeDevices.add ("speakers");
        silent.meters.emplace_back ([] { return 0.0f; });
        playing.path = "C:\\Games\\Zebra.exe";
        float level = 0.02f;
        playing.meters = { [] { return 0.0f; }, [&] { return level; } };
        const auto choices = appOutputs::playbackChoices ({ silent, playing },
                { { 1, 0, 0, "C:\\Tools\\helper.exe" }, { 2, 0, 0, "C:\\Browser\\firefox.exe" },
                  { 3, 2, 0, "C:\\Browser\\firefox.exe" } }, { "C:\\Offline\\Saved.exe", playing.path.toUpperCase() });
        expect (choices.size() == 4 && choices[0].path == playing.path && choices[0].hasSignal()
                && choices[1].path == silent.path && ! choices[1].hasSignal()
                && choices[2].path.endsWith ("firefox.exe") && choices[2].pid == 2
                && choices[3].path.endsWith ("Saved.exe") && ! choices[3].pid);
        level = 0;
        expect (! choices.front().hasSignal());
        beginTest ("Application loopback requires a single active source and a separate muted endpoint");
        using State = ApplicationAudio::State;
        const test::TemporaryFolder folder;
        const AppPaths paths { folder.path };
        ApplicationAudio audio (paths);
        ApplicationAudio::Rule rule { "C:\\Voice Chat\\Player.exe", "phones", juce::Uuid().toString(), false };
        appOutputs::Session s;
        s.path = rule.path.toUpperCase();
        s.pid = 12;
        const auto check = [&] (bool muted) { return ApplicationAudio::check (rule, &s, muted); };
        expect (! paths.applications().exists() && check (true) == State::off);
        expect (audio.save (rule) && ApplicationAudio (paths).rules() == audio.rules());
        expect (! ApplicationAudio::streamRule (paths, rule.path, rule.output));
        rule.enabled = true;
        audio.pluginsPaused = [] { return true; };
        expect (audio.save (rule) && audio.read (s.path).state == State::paused);
        expect (ApplicationAudio::streamRule (paths, s.path, "PHONES") == rule);
        expect (! ApplicationAudio::streamRule (paths, "C:\\Other\\Player.exe", rule.output));
        expect (! ApplicationAudio::streamRule (paths, rule.path, "other"));
        const auto follow = ApplicationAudio::Rule::forNewApplication (rule.path);
        expect (follow.enabled && follow.sfx && ! follow.automatic && follow.profile.isEmpty());
        std::vector<Endpoint> devices { { "mic", "Mic", EndpointDirection::capture, true },
                                        { "sony", "Sony", EndpointDirection::render, true },
                                        { "phones", "Headphones" } };
        expect (audio.save (follow) && ApplicationAudio (paths).rules().front() == follow);
        expect (ApplicationAudio (paths).read (rule.path).state == State::sfxEmpty);
        expect (follow.resolveOutput (devices) == "sony" && rule.resolveOutput (devices) == "phones");
        devices[1].isDefault = false;
        expect (follow.resolveOutput (devices).isEmpty());
        devices[2].isDefault = true;
        expect (follow.resolveOutput (devices) == "phones" && follow.followsWindows());
        devices[2].sarId = "VstcAppTest";
        expect (follow.resolveOutput (devices).isEmpty(), "Never follow playback into a SAR loop");
        rule.sfx = true;
        expect (audio.save (rule) && ApplicationAudio::streamRule (paths, rule.path, rule.output) == rule);
        auto group = rule;
        const juce::String second = "C:\\Tools\\Browser.exe";
        group.others.add (second);
        group.bypassed = true;
        expect (audio.save (group) && ApplicationAudio (paths).rules() == audio.rules());
        expect (audio.read (second).state == State::paused
                && ApplicationAudio::streamRule (paths, second.toUpperCase(), "phones") == group.individual (second));
        expect (! audio.save (group.individual (second)), "Cannot take another row's EXE");
        for (const auto& invalid : { second.toUpperCase(), rule.path, juce::String ("../app.exe") })
        {
            auto bad = group;
            bad.others.add (invalid);
            expect (! audio.save (bad));
        }
        auto promoted = group.individual (second);
        expect (audio.save (promoted, false, group.path) && ! ApplicationAudio::streamRule (paths, rule.path, rule.output));
        expect (audio.save (rule, false, second) && audio.rules().front() == rule);
        rule.automatic = true;
        expect (! audio.save (rule), "A rule cannot switch the app to SAR and process it directly");
        rule.sfx = rule.automatic = false;
        expect (audio.save (rule) && ! paths.applications().loadFileAsString().contains ("sfx"));
        expect (check (true) == State::waiting);
        s.activeDevices.add ("PHONES");
        expect (check (true) == State::sameOutput);
        s.activeDevices.set (0, "spare");
        expect (check (false) == State::audible && check (true) == State::playing);
        rule.automatic = true;
        expect (audio.save (rule) && ApplicationAudio (paths).rules() == audio.rules());
        expect (check (true) == State::switching && check (false) == State::switching);
        expect (ApplicationAudio::check (rule, &s, false, "SPARE") == State::playing);
        expect (ApplicationAudio::check (rule, &s, true, "unrelated") == State::switching);
        s.activeDevices.set (0, "phones");
        expect (ApplicationAudio::check (rule, &s, true, "phones") == State::switching);
        s.activeDevices.set (0, "spare");
        s.multipleProcesses = true;
        expect (check (true) == State::ambiguous);
        s.multipleProcesses = false;
        s.activeDevices.add ("phones");
        expect (check (true) == State::ambiguous);
        expect (ApplicationAudio::check (rule, &s, false, "spare") == State::ambiguous);
        s.activeDevices.remove (1);
        expect (ApplicationAudio::check (rule, &s, false, "spare") == State::playing);
        beginTest ("Prepare a silent app, coalesce Discord children and keep notifications off the voice path");
        auto discord = rule;
        discord.path = "C:\\Voice Chat\\Discord.exe";
        appOutputs::Session session;
        session.path = discord.path;
        std::vector<appOutputs::Process> tree { { 1, 0, 100, discord.path }, { 2, 1, 101, discord.path }, { 3, 1, 102, discord.path } };
        expect (ApplicationAudio::check (discord, &session, false) == State::waiting);
        session = appOutputs::processTree (session, tree);
        expect (session.pid == 1 && session.started == 100 && ApplicationAudio::check (discord, &session, false) == State::switching);
        expect (ApplicationAudio::check (discord, &session, false, "voice") == State::ready);
        session.pid = 2;
        session.sessionPid = 2;
        session.sessionStarted = 101;
        session.activePids = { 2, 3 };
        session.multipleProcesses = true;
        session.activeDevices.add ("phones");
        const auto chat = appOutputs::processTree (session, tree);
        expect (chat.sessionPid == 2 && chat.sessionStarted == 101 && chat.started == 100);
        expect (chat.pid == 1 && ! chat.multipleProcesses && ApplicationAudio::check (discord, &chat, false, "voice") == State::ready);
        auto both = chat;
        both.activeDevices.add ("voice");
        expect (ApplicationAudio::check (discord, &both, false, "voice") == State::playing);
        expect (! appOutputs::communicationsOnly ("C:\\OtherDiscord.exe") && appOutputs::communicationsOnly (discord.path.toUpperCase()));
        beginTest ("Only the dedicated Discord SAR route requests communications playback");
        expect (discord.usesVoiceOutput() && discord.individual ("C:\\DiscordPTB.exe").usesVoiceOutput()
                && discord.individual ("C:\\DiscordCanary.exe").usesVoiceOutput());
        expect (! discord.individual ("C:\\OtherDiscord.exe").usesVoiceOutput());
        auto manual = discord;
        manual.automatic = false;
        expect (! manual.usesVoiceOutput() && ! ApplicationAudio::Rule::forNewApplication (discord.path).usesVoiceOutput());
        using Voice = ApplicationAudio::VoiceOutput;
        expect (ApplicationAudio::voiceOutputFor (discord, chat, "voice", Voice::none) == Voice::none,
                "A notification on the speakers must not start a communications stream");
        expect (ApplicationAudio::voiceOutputFor (discord, both, "voice", Voice::none) == Voice::communications);
        expect (ApplicationAudio::voiceOutputFor (discord, both, "voice", Voice::fallback) == Voice::fallback,
                "Do not retry a rejected category on every tick");
        for (auto active : { Voice::communications, Voice::fallback })
            expect (ApplicationAudio::voiceOutputFor (discord, chat, "voice", active) == Voice::none);
        expect (ApplicationAudio::voiceOutputFor (manual, both, "voice", Voice::none) == Voice::none);
        tree.push_back ({ 4, 0, 104, discord.path });
        expect (appOutputs::processTree (session, tree).multipleProcesses);
        rule.path = s.path;
        rule.enabled = false;
        expect (audio.save (rule) && audio.rules().size() == 1 && audio.rules().front() == rule);
        expect (audio.read (s.path).state == State::off);
        expect (audio.save (rule, true) && ApplicationAudio (paths).rules().empty());
        rule.profile = "../other";
        expect (! audio.save (rule));
        rule.profile.clear();
        rule.enabled = true;
        expect (audio.save (rule) && ! ApplicationAudio::streamRule (paths, rule.path, rule.output));
        expect (paths.applications().replaceWithText ("{}"));
        expect (! ApplicationAudio::streamRule (paths, rule.path, rule.output));
        expect (! ApplicationAudio (paths).readable() && ! audio.save (rule) && paths.applications().loadFileAsString() == "{}");

        beginTest ("A player reopening its output gets a fresh switching timeout after playback or silence");
        ApplicationAudio::SwitchTimeout timeout;
        expect (! timeout.expired (State::switching, 100));
        expect (! timeout.expired (State::playing, 500));
        expect (! timeout.expired (State::switching, 60000));
        expect (! timeout.expired (State::switching, 62999));
        expect (! timeout.expired (State::waiting, 63000));
        expect (! timeout.expired (State::switching, 100000));
        expect (timeout.expired (State::switching, 103000));
        expect (! timeout.expired (State::playing, 103100));

        beginTest ("Automatic application routes recover independently after the output disappears");
        ApplicationAudio::Reconnect voice, player;
        expect (voice.delay (State::sinkError, 100) == 2000);
        expect (voice.delay (State::deviceError, 2100) == 5000);
        expect (player.delay (State::linkError, 2100) == 2000);
        expect (voice.delay (State::playing, 7100) == 0);
        expect (voice.delay (State::sinkError, 7200) == 30000);
        expect (voice.delay (State::deviceError, 37200) == 30000);
        expect (voice.delay (State::ready, 67200) == 0 && voice.delay (State::playing, 127200) == 0);
        expect (voice.delay (State::sinkError, 127300) == 2000);
        for (auto state : { State::off, State::paused, State::profileError, State::routingConflict,
                            State::failed, State::ambiguous, State::bypassed, State::waiting })
            expect (player.delay (state, 128000) == 0);

        beginTest ("Moved effects must be unique and scanned, with no failed scan at the old location");
        PluginCatalog catalog;
        juce::PluginDescription p;
        p.name = "EQ";
        p.manufacturerName = "Studio";
        p.pluginFormatName = "VST";
        p.version = "1.0";
        p.uniqueId = 1234;
        p.fileOrIdentifier = "C:\\old\\EQ.dll";
        const auto wanted = p;
        p.fileOrIdentifier = "C:\\new\\EQ.dll";
        catalog.put ({ { p.fileOrIdentifier, "VST", {} }, ScanOutcome::ok, { p } });
        expect (catalog.resolve (wanted) != nullptr);
        catalog.put ({ { wanted.fileOrIdentifier, "VST", {} }, ScanOutcome::crashed, {} });
        expect (! catalog.resolve (wanted));
        catalog.keepOnly ({ { p.fileOrIdentifier, "VST", {} } });
        p.fileOrIdentifier = "C:\\duplicate\\EQ.dll";
        catalog.put ({ { p.fileOrIdentifier, "VST", {} }, ScanOutcome::ok, { p } });
        expect (! catalog.resolve (wanted) && catalog.resolve (p) != nullptr);
    }

    void verifyArchive()
    {
        beginTest ("ZIP restore includes both profile ID styles, preserves unrelated profiles and saves a safety copy");
        const test::TemporaryFolder folder;
        const AppPaths paths { folder.path.getChildFile ("data") };
        const ProfileStore store (paths.profiles());
        auto normal = makeProfile ("One"), legacy = makeProfile ("Two");
        legacy.id = juce::Uuid().toString();
        expect (store.save (normal).wasOk() && store.save (legacy).wasOk());
        Settings settings;
        settings.bufferFrames = 384;
        expect (settings.save (paths.settings()).wasOk());
        const CableStore::List cables { VirtualCable { "Game" } };
        expect (CableStore::save (paths.cables(), cables, {}, { { "C:\\Test\\Game.exe", cables.front().id } }).wasOk());
        expect (DirectDrafts::save (paths.directDrafts(), {}, false).wasOk());
        const ApplicationAudio::Rule appRule { "C:\\Music.exe", "speakers", normal.id, false };
        expect (ApplicationAudio (paths).save (appRule));
        const juce::ScopedValueSetter<juce::File> library (BuiltinPresets::file, paths.presets());
        const BuiltinPresets::Entry first { juce::Uuid(), "Voice", BuiltinEffect::defaults (BuiltinEffect::equalizer) };
        auto second = first;
        second.id = juce::Uuid();
        second.name = "VOICE";
        expect (BuiltinPresets::edit (nullptr, &first).wasOk());
        expect (BuiltinPresets::edit (nullptr, &second).failed());
        second.values = BuiltinEffect::defaults (BuiltinEffect::limiter);
        expect (BuiltinPresets::edit (nullptr, &second).wasOk());
        auto file = folder.path.getChildFile ("test.zip");
        expect (ConfigArchive::save (paths, file));
        auto archive = ConfigArchive::read (file);
        if (! archive) return expect (false, "Archive should load");
        expectEquals (archive->profileCount, 2);
        expect (BuiltinPresets::edit (&first, nullptr).wasOk());
        expect (BuiltinPresets::edit (&first, &second).failed(), "Stale editor cannot overwrite another edit");
        normal.name = "Changed";
        expect (store.save (normal).wasOk() && store.save (makeProfile ("Keep")).wasOk());
        expect (CableStore::save (paths.cables(), {}).wasOk());
        expect (paths.applications().deleteFile());
        settings.bufferFrames = 256;
        expect (settings.save (paths.settings()).wasOk());
        expect (archive->restore (paths));
        BuiltinPresets::List restoredPresets;
        expect (BuiltinPresets::load (restoredPresets) && restoredPresets == BuiltinPresets::List { first, second });
        expect (ApplicationAudio (paths).rules() == std::vector<ApplicationAudio::Rule> { appRule });
        juce::String warning;
        Profile restored;
        expect (store.list().size() == 3 && store.load (normal.id, restored, warning).wasOk() && restored.name == "One");
        expectEquals (Settings::load (paths.settings(), warning).bufferFrames, 384);
        CableStore::List loaded;
        CableStore::Bindings bindings;
        expect (CableStore::load (paths.cables(), loaded, nullptr, &bindings) == CableStore::Status::loaded
                && loaded == cables && bindings.size() == 1);
        const auto copies = paths.root.getChildFile ("restore-backups").findChildFiles (juce::File::findFiles, false, "*.zip");
        expect (copies.size() == 1 && ConfigArchive::read (copies[0]) != nullptr);
        // Earlier backups omitted *.vcprofile files. Restoring one must leave every profile intact.
        {
            juce::ZipFile::Builder zip;
            zip.addFile (paths.settings(), 6, "settings.json");
            juce::FileOutputStream stream (file);
            stream.setPosition (0);
            stream.truncate();
            expect (zip.writeToStream (stream, nullptr));
        }
        auto oldArchive = ConfigArchive::read (file);
        expect (oldArchive && oldArchive->profileCount == 0 && oldArchive->restore (paths));
        expect (store.list().size() == 3 && store.load (legacy.id, restored, warning).wasOk() && restored.name == "Two");
        for (auto invalid : { "../settings.json", "profiles/../test.vcprofile", "settings.json", "apo-drafts.json", "applications.json", "effect-presets.json" })
        {
            juce::ZipFile::Builder zip;
            zip.addFile (paths.settings(), 6, "settings.json");
            zip.addFile (paths.settings(), 6, invalid);
            {
                juce::FileOutputStream stream (file);
                stream.setPosition (0);
                stream.truncate();
                expect (zip.writeToStream (stream, nullptr));
            }
            expect (! ConfigArchive::read (file), invalid);
        }
    }

    void verifyProfiles()
    {
        beginTest ("Profiles keep every field");
        const test::TemporaryFolder folder;
        const ProfileStore store (folder.path.getChildFile ("profiles"));
        const auto profile = makeProfile (juce::String::fromUTF8 ("Мой \"голос\" / 1"));
        expect (store.save (profile).wasOk());

        Profile loaded;
        juce::String warning;
        expect (store.load (profile.id, loaded, warning).wasOk());
        expectEquals (loaded.name, profile.name);
        expectEquals (loaded.effects.size(), size_t { 3 });

        for (size_t index = 0; index < loaded.effects.size(); ++index)
        {
            const auto &a = loaded.effects[index], &b = profile.effects[index];
            expect (a.id == b.id && a.state == b.state && a.bypassed == b.bypassed && a.plugin.uniqueId == b.plugin.uniqueId
                    && a.plugin.fileOrIdentifier == b.plugin.fileOrIdentifier && a.plugin.pluginFormatName == b.plugin.pluginFormatName);
        }

        beginTest ("Names stay unique");
        expectEquals (store.uniqueName (profile.name), profile.name + " (2)");

        beginTest ("A damaged profile falls back to the backup and leaves the others alone");
        const auto other = makeProfile ("Other");
        expect (store.save (other).wasOk() && store.save (profile).wasOk());
        const auto file = folder.path.getChildFile ("profiles").getChildFile (profile.id + ".vcprofile");
        const auto text = file.loadFileAsString();

        for (const auto& damaged : { juce::String(), text.dropLastCharacters (text.length() / 2), text.replace ("\"state\": \"", "\"state\": \"AAAA") })
        {
            file.replaceWithText (damaged);
            warning.clear();
            expect (store.load (profile.id, loaded, warning).wasOk() && warning.isNotEmpty());
            expectEquals (loaded.effects.size(), size_t { 3 });
        }

        backupOf (file).deleteFile();
        expect (store.load (profile.id, loaded, warning).failed());
        expectEquals (store.list().size(), size_t { 1 });
        expectEquals (store.list().front().name, juce::String ("Other"));

        beginTest ("A profile of a newer version is refused");
        expect (ProfileStore::parse (ProfileStore::serialise (other).replace ("\"version\": 1,", "\"version\": 2,"), loaded).failed());

        beginTest ("Repeated effect IDs cannot trap the loader on the second instance");
        const auto& effect = profile.effects.front();
        std::vector<EffectRecord> records { effect };
        expect (ProfileStore::decodeEffects (ProfileStore::encodeEffects ({ effect, effect }), records).failed());
        expectEquals (records.size(), size_t { 1 });
    }

    void verifyDrafts()
    {
        beginTest ("Device drafts preserve endpoint IDs, order, plugin states and an empty workspace");
        const test::TemporaryFolder folder;
        const auto file = folder.path.getChildFile ("apo-drafts.json");
        const auto profile = makeProfile ("Source");
        using Status = DirectDrafts::Status;
        std::vector<DirectDraft> loaded;
        expect (DirectDrafts::load (file, loaded) == Status::missing);
        const std::vector<DirectDraft> drafts {
            { EndpointDirection::capture, { "missing", "Test mic" }, profile.id, profile.effects, true, false, {}, false },
            { EndpointDirection::render, {}, {}, {}, false, true }
        };
        expect (DirectDrafts::save (file, drafts, false).wasOk());
        expect (DirectDrafts::load (file, loaded) == Status::loaded && loaded.size() == 2);
        if (loaded.size() != 2)
            return;
        expect (! loaded[0].effectsOn && loaded[1].effectsOn, "missing switch defaults to on for existing files");
        expect (loaded[0].direction == EndpointDirection::capture && loaded[0].device == drafts[0].device
                && loaded[0].sourceProfile == profile.id && loaded[0].bypassed && ! loaded[0].expanded);
        expect (loaded[1].direction == EndpointDirection::render && ! loaded[1].device.isSet()
                && ! loaded[1].bypassed && loaded[1].expanded && loaded[1].effects.empty());
        expect (loaded[0].effects.size() == 3 && loaded[0].effects[2].id == profile.effects[2].id
                && loaded[0].effects[2].bypassed && loaded[0].effects[2].state == profile.effects[2].state);
        const auto good = file.loadFileAsString();
        expect (DirectDrafts::save (file, {}, false).wasOk());
        expect (DirectDrafts::load (file, loaded) == Status::loaded && loaded.empty());

        beginTest ("Recovery preserves the valid backup and never downgrades newer drafts");
        expect (file.replaceWithText (good.replace ("\"stateChecksum\": \"", "\"stateChecksum\": \"damaged")));
        expect (DirectDrafts::load (file, loaded) == Status::recovered && loaded.size() == 2);
        expect (DirectDrafts::save (file, {}, true).wasOk());
        expectEquals (backupOf (file).loadFileAsString(), good);
        expect (file.replaceWithText (good.replace ("\"version\": 1,", "\"version\": 9,")));
        expect (DirectDrafts::load (file, loaded) == Status::unsupported);
        expect (file.replaceWithText ("{") && backupOf (file).deleteFile());
        expect (DirectDrafts::load (file, loaded) == Status::unreadable);
    }

    void verifyCableGate()
    {
        beginTest ("Distinguish a missing SAR property from an unreadable identity");
        wasapi::ComPtr<IPropertyStore> store;
        expect (SUCCEEDED (PSCreateMemoryPropertyStore (IID_PPV_ARGS (&store))));
        if (store)
        {
            constexpr PROPERTYKEY key { { 0xf4b15b6f, 0x8c3f, 0x48b6, { 0xa1, 0x15, 0x42, 0xfd, 0xe1, 0x9e, 0xf0, 0x5b } }, 0 };
            const auto absent = wasapi::sarId (*store.Get());
            expect (absent && absent->isEmpty());
            PROPVARIANT value {};
            expect (SUCCEEDED (InitPropVariantFromUInt32 (7, &value)));
            expect (SUCCEEDED (store->SetValue (key, value)));
            expect (! wasapi::sarId (*store.Get()));
            PropVariantClear (&value);
            expect (SUCCEEDED (InitPropVariantFromString (L"VstcOutTest", &value)));
            expect (SUCCEEDED (store->SetValue (key, value)));
            PropVariantClear (&value);
            expect (wasapi::sarId (*store.Get()).value_or (juce::String()) == "VstcOutTest");
            beginTest ("Repair only generic Windows labels and toggle Listen on the matched recording end");
            auto& properties = *store.Get();
            expect (SUCCEEDED (InitPropVariantFromString (L"Speakers", &value)));
            expect (SUCCEEDED (properties.SetValue (PKEY_Device_DeviceDesc, value)));
            PropVariantClear (&value);
            expect (! cableProperties::repairLabel (properties, "VstcOutOther", "Discord"));
            expect (cableProperties::repairLabel (properties, "VstcOutTest", "Discord"));
            expect (! cableProperties::repairLabel (properties, "VstcOutTest", "Music"));
            const auto& icon = PKEY_DeviceClass_IconPath;
            expect (! cableProperties::useLineIcon (properties, "VstcOutTest"));
            expect (cableProperties::writeText (properties, icon, "%windir%\\system32\\mmres.dll,-3010"));
            expect (! cableProperties::useLineIcon (properties, "VstcOutOther"));
            expect (cableProperties::useLineIcon (properties, "VstcOutTest"));
            expect (cableProperties::stringValue (properties, icon) == "%windir%\\system32\\mmres.dll,-3012");
            expect (! cableProperties::useLineIcon (properties, "VstcOutTest"));
            expect (cableProperties::writeText (properties, icon, "custom.ico"));
            expect (! cableProperties::useLineIcon (properties, "VstcOutTest"));
            expect (cableProperties::stringValue (properties, icon) == "custom.ico");
            expect (! cableProperties::writeListen (properties, "VstcOutTest", true));
            expect (SUCCEEDED (InitPropVariantFromString (L"VstcInTest", &value)));
            expect (SUCCEEDED (properties.SetValue (key, value)));
            PropVariantClear (&value);
            expect (! cableProperties::writeListen (properties, "VstcInOther", true));
            expect (cableProperties::listening (properties) == 0);
            expect (cableProperties::writeListen (properties, "VstcInTest", true));
            expect (cableProperties::listening (properties) == 1);
            expect (cableProperties::writeListen (properties, "VstcInTest", false));
        }

        beginTest ("Windows defaults block either side of the cable and invalidate previous permission");
        using namespace std::chrono_literals;
        CableGate gate;
        const auto ids = VirtualCable { "Music" }.endpoints().value();
        const juce::String out (ids.playback.id), in (ids.recording.id);
        const juce::StringArray both { out, in };
        const CableGate::Time start {};
        expect (gate.check (ids, both, {}, 1, true, start) && ! gate.allows (1));
        gate.check (ids, { out }, {}, 1, true, start + 490ms);
        gate.check (ids, both, {}, 1, true, start + 500ms);
        expect (! gate.allows (1));
        gate.check (ids, both, {}, 1, true, start + 1000ms);
        expect (gate.allows (1) && ! gate.allows (2));
        expect (! CableEngine::isDefault (gate.state));
        for (auto id : { out, in, out.toUpperCase(), in.toLowerCase() })
        {
            gate.check (ids, both, { "Other", id }, 2, true, start + 1500ms);
            const auto reason = id.equalsIgnoreCase (out) ? CableEngine::State::defaultOutput : CableEngine::State::defaultInput;
            expect (! gate.allows (2) && gate.state == reason && CableEngine::isDefault (gate.state));
        }
        gate.check (ids, both, both, 2, true, start + 1600ms);
        expect (! gate.allows (2) && gate.state == CableEngine::State::defaultBoth && CableEngine::isDefault (gate.state));
        gate.check (ids, { out, in, in.toUpperCase() }, {}, 2, true, start + 1700ms);
        expect (! gate.allows (2) && gate.state == CableEngine::State::blocked);
        gate.check (ids, both, {}, 3, false, start + 2s);
        expect (! gate.allows (3) && gate.state == CableEngine::State::blocked);
        expect (! CableEngine::isDefault (gate.state), "An incomplete scan cannot tell the user Windows changed defaults");
        gate.check (ids, both, {}, 4, true, start + 3s);
        expect (! gate.allows (4));
        gate.check (ids, both, {}, 4, true, start + 3500ms);
        expect (gate.allows (4));
        gate.state = CableEngine::State::failed;
        gate.check (ids, both, {}, 4, true, start + 4s);
        expect (! gate.allows (4));

        beginTest ("Do not reuse renamed cable IDs until both Windows endpoints disappear");
        using Removal = CableGate::Removal;
        const auto deadline = start + 8s;
        expect (CableGate::removal (ids, both, true, start, deadline) == Removal::waiting);
        expect (CableGate::removal (ids, { out.toLowerCase() }, true, start + 1s, deadline) == Removal::waiting);
        expect (CableGate::removal (ids, { in.toUpperCase() }, true, start + 2s, deadline) == Removal::waiting);
        expect (CableGate::removal (ids, {}, false, start + 3s, deadline) == Removal::waiting);
        expect (CableGate::removal (ids, { "another cable" }, true, start + 4s, deadline) == Removal::complete);
        expect (CableGate::removal (ids, { in }, true, deadline, deadline) == Removal::timedOut);
        expect (CableGate::removal (ids, {}, false, deadline, deadline) == Removal::timedOut);
    }

    void verifyCableDefaults()
    {
        using namespace std::chrono_literals;
        const CableDefaults::Time start {};
        const auto ids = VirtualCable { "Music" }.endpoints().value();
        const juce::String out (ids.playback.id), in (ids.recording.id);
        CableDefaults::Scan before;
        before.windows = { "phones", "phones", "headset", "mic", "mic", "chat" };
        before.active[0] = { "phones", "headset" };
        before.active[1] = { "mic", "chat" };
        auto switched = before;
        switched.identities = { out, in };
        switched.active[0].add ("new-out");
        switched.active[1].add ("new-in");
        switched.windows = { "new-out", "new-out", "new-out", "new-in", "new-in", "new-in" };
        switched.sar = { out, out, out.toLowerCase(), in, in, in };
        auto current = switched.windows;
        const auto read = [&] (size_t i) { return current[i]; };
        int writes = 0;
        const auto set = [&] (size_t i, const auto& id)
        {
            ++writes;
            expect (current[i] == switched.windows[i] && id == before.windows[i]);
            current[i] = id;
            if (i % 3 == 0) // Windows often updates two roles at once.
                current[i + 1] = id;
        };
        beginTest ("Restore only newly published cable defaults, including distinct communication devices");
        CableDefaults batch;
        expect (! batch.restore (switched, start, read, set));
        batch.opened (ids, before, start);
        expect (batch.restore (switched, start + 1s, read, set));
        expect (current == before.windows && writes == 4);
        current = switched.windows;
        expect (! batch.restore (switched, start + 1200ms, read, set), "Do not fight a later selection");
        expect (! batch.restore (switched, start + 1500ms, read, set) && ! batch.pending());
        expectEquals (writes, 4);

        beginTest ("Two consecutive arrivals restore the same original communications device without touching other roles");
        CableDefaults successive;
        const auto second = VirtualCable { "Voice" }.endpoints().value();
        successive.opened (ids, before, start);
        successive.opened (second, before, start);
        auto one = before;
        one.identities = switched.identities;
        one.sar[5] = in;
        one.windows[5] = "first-in";
        current = one.windows;
        writes = 0;
        const auto chat = [&] (size_t i, const auto& id)
        {
            ++writes;
            expect (i == 5 && id == "chat");
            current[i] = id;
        };
        expect (successive.restore (one, start + 1s, read, chat));
        one.sar[5] = juce::String (second.recording.id);
        one.identities.add (one.sar[5]);
        one.windows[5] = "second-in";
        current = one.windows;
        expect (successive.restore (one, start + 3s, read, chat));
        expect (current == before.windows && writes == 2);

        beginTest ("Do not merge distinct console and multimedia assignments");
        CableDefaults split;
        auto different = before;
        different.windows[1] = "headset";
        split.opened (ids, different, start);
        auto output = switched;
        for (size_t i = 2; i < 6; ++i)
            output.windows[i] = before.windows[i];
        current = output.windows;
        expect (! split.restore (output, start + 1s, read, set));
        expectEquals (writes, 2);

        beginTest ("Respect a different device, a missing microphone, a concurrent change and a stale identity");
        CableDefaults guarded;
        guarded.opened (ids, before, start);
        auto changed = switched;
        changed.windows[0] = "other";
        changed.sar[0].clear();
        changed.active[1].removeString ("mic");
        current = changed.windows;
        current[2] = "other";
        changed.sar[5] = "unrelated";
        writes = 0;
        expect (! guarded.restore (changed, start + 1s, read, set));
        expectEquals (writes, 0);
        CableDefaults duplicate;
        duplicate.opened (ids, before, start);
        changed = switched;
        changed.identities.add (in.toLowerCase());
        changed.identities.add (out.toUpperCase());
        current = changed.windows;
        expect (! duplicate.restore (changed, start + 1s, read, set));
        expectEquals (writes, 0);

        beginTest ("Wait for the identity to arrive, bound the window and do not retry failed policy calls");
        CableDefaults late;
        late.opened (ids, before, start);
        auto unknown = switched;
        unknown.sar = {};
        unknown.identities.clear();
        expect (! late.restore (unknown, start + 1s, read, set));
        const auto fail = [&] (size_t, const auto&) { ++writes; };
        expect (late.restore (switched, start + 2s, read, fail));
        expect (! late.restore (switched, start + 2100ms, read, fail));
        expectEquals (writes, 6);
        late.closed (ids);
        expect (! late.pending());
        late.opened (ids, before, start);
        expect (! late.restore (switched, start + 12s, read, set));
        late.opened (ids, switched, start);
        expect (! late.pending(), "Never adopt IDs already present before creation");
    }

    void verifyAppOutputs()
    {
        beginTest ("Application output survives a restart and matches only the intended executable and cable");
        const test::TemporaryFolder folder;
        const auto file = AppPaths { folder.path }.cables();
        CableStore::List cables { { "Browser" }, { "Other" } }, loaded;
        const CableStore::Binding saved { "C:\\Test\\Browser.exe", cables[0].id, juce::Uuid().toString() };
        CableStore::Bindings bindings;
        expect (CableStore::save (file, cables, {}, { saved }).wasOk());
        expect (CableStore::load (file, loaded, nullptr, &bindings) == CableStore::Status::loaded
                && bindings == CableStore::Bindings { saved } && loaded == cables);
        auto duplicate = saved;
        duplicate.path = saved.path.toLowerCase();
        duplicate.id = cables[1].id;
        expect (CableStore::save (file, cables, {}, { saved, duplicate }).failed());
        auto recording = duplicate;
        recording.capture = true;
        expect (CableStore::save (file, cables, {}, { saved, recording }).wasOk());
        expect (CableStore::load (file, loaded, nullptr, &bindings) == CableStore::Status::loaded
                && bindings == CableStore::Bindings { saved, recording });
        appOutputs::Session mic { 65, saved.path };
        mic.capture = true;
        expect (mic.needsRestore (recording) && ! mic.needsRestore (saved));
        expect (CableStore::save (file, cables, {}, { { "Browser.exe", cables[0].id } }).failed());
        expect (CableStore::save (file, cables, {}, { { saved.path, saved.previousId } }).failed());

        appOutputs::Session session { 73, saved.path.toLowerCase() };
        expect (session.needsRestore (saved));
        session.pid = 188;
        expect (session.needsRestore (saved), "PID changes across application launches");
        session.path = "D:\\Other\\Browser.exe";
        expect (! session.needsRestore (saved));
        session.path = saved.path;
        session.console = "headphones";
        expect (! session.needsRestore (saved));
        session.output = "old endpoint";
        session.previousCable = saved.id;
        expect (! session.needsRestore (saved), "Never overwrite a different console choice");
        session.console = session.output;
        expect (session.needsRestore (saved), "The endpoint changed after a format change");
        session.previousCable = saved.previousId;
        expect (session.needsRestore (saved), "Renaming a cable creates a new UUID");
        session.previousCable = cables[1].id;
        expect (! session.needsRestore (saved));
        session.previousCable.clear();
        session.cableId = cables[1].id;
        expect (! session.needsRestore (saved));
        session.cableId.clear();
        expect (! session.needsRestore (saved), "Leave other explicit Windows outputs untouched");
        int writes = 0;
        const auto scan = [&]
        {
            return appOutputs::restore (file, { saved }, { session }, [&] (const auto& live, const auto& cable, bool reset)
            {
                expect (live.pid == 188 && cable.id == saved.id && ! reset);
                ++writes;
                return true;
            });
        };
        expect (scan().isEmpty() && writes == 0);
        session.output.clear();
        session.console.clear();
        expect (scan().size() == 1 && writes == 1);
        cables[0].enabled = false;
        expect (CableStore::save (file, cables, {}, { saved }).wasOk());
        expect (scan().isEmpty() && writes == 1, "The cable was disabled during session enumeration");
        cables[0].enabled = true;
        expect (CableStore::save (file, cables, {}, { duplicate }).wasOk());
        expect (scan().isEmpty() && writes == 1, "The user chose a different cable during enumeration");
        expect (CableStore::save (file, cables).wasOk());
        expect (scan().isEmpty() && writes == 1, "A stale scan cannot undo a reset");
        expect (CableStore::load (file, loaded, nullptr, &bindings) == CableStore::Status::loaded && bindings.empty());
    }

    void verifyCables()
    {
        beginTest ("Virtual cable identity survives renaming, reordering and removal of another pair");
        const test::TemporaryFolder folder;
        const AppPaths paths { folder.path };
        const auto file = paths.cables();
        using Status = CableStore::Status;
        CableStore::List loaded, cables { { "Discord" }, { juce::String::fromUTF8 ("Музыка") } };
        expect (CableStore::load (file, loaded) == Status::missing && loaded.empty());
        const auto original = cables[1].endpoints();
        expect (original.has_value());
        if (! original)
            return;
        const auto& out = original->playback;
        const auto& in = original->recording;
        expect (out.type == 2 && out.index == 0 && out.channelCount == 2
                && in.type == 1 && in.index == 1 && in.channelCount == 2);
        expect (juce::String (out.id) == "VstcOut" + cables[1].id && juce::String (in.id) == "VstcIn" + cables[1].id);
        expect (juce::String (out.name) == cables[1].name && juce::String (in.name) == cables[1].name);
        expect (CableStore::save (file, cables).wasOk());
        expect (CableStore::load (file, loaded) == Status::loaded && loaded == cables);
        expect (! loaded[0].listen && ! loaded[1].listen);
        expect (! loaded[0].listenRequested (loaded[0], loaded[0].id));
        expect (loaded[0].range == sar::FormatRange {});
        CableOptions tuned { 2, 4, 500, 4, 2 }, restored;
        cables[0].ppm = -500;
        cables[0].requireEffects = true;
        cables[0].destination = "{0.0.0.00000000}.{12345678-0000-4444-8888-abcdef123456}";
        cables[0].bufferMs = 5;
        cables[0].autoClock = true;
        cables[0].isolatedProfile = juce::Uuid().toDashedString();
        cables[1].range.high.count = 8;
        auto& matrix = cables[1].matrix.emplace();
        matrix[0][1] = -50;
        matrix[0][5] = 50;
        expect (CableStore::save (file, cables).wasOk());
        expect (CableStore::load (file, loaded) == Status::loaded && loaded == cables);
        matrix[2][4] = 101;
        expect (! CableStore::valid (cables));
        matrix[2][4] = 0;
        cables[1].matrix.reset();
        cables[1].downmix = true;
        cables[1].channels = { 2, 1, 3, 0, 5, 6, 8, 7 };
        const auto serviceText = CableStore::encode (cables, {});
        CableStore::List exported;
        expect (! serviceText.contains ("outputs"));
        expect (CableStore::decode (serviceText, exported, nullptr) == CableStore::Status::loaded && exported == cables);
        expect (CableStore::decode (serviceText.replace ("true", "42"), exported, nullptr) == CableStore::Status::unreadable);
        expect (CableStore::save (file, cables, tuned).wasOk());
        expect (CableStore::load (file, loaded, &restored) == Status::loaded && loaded == cables && restored == tuned);
        cables[0].ppm = 501;
        expect (! CableStore::valid (cables));
        cables[0].ppm = 0;
        cables[0].requireEffects = false;
        cables[0].destination = "malformed";
        expect (! CableStore::valid (cables));
        cables[0].destination.clear();
        cables[0].bufferMs = 3;
        expect (! CableStore::valid (cables));
        cables[0].bufferMs = 0;
        cables[0].autoClock = false;
        cables[0].isolatedProfile = "../profiles";
        expect (! CableStore::valid (cables));
        cables[0].isolatedProfile.clear();
        cables[1].channels[1] = 9;
        expect (! CableStore::valid (cables));
        cables[1].range = {};
        cables[1].downmix = false;
        cables[1].channels = VirtualCable().channels;
        for (auto invalid : { CableOptions { 3 }, CableOptions { 0, 5 }, CableOptions { 0, 1, 100 },
                              CableOptions { 0, 1, 1000, 3 }, CableOptions { 0, 1, 1000, 1, 3 } })
            expect (CableStore::save (file, cables, invalid).failed());
        cables[0].range.low = { 44100, 16, 1 };
        expect (loaded[0].samePair (cables[0]));
        cables[0].range.high = { 96000, 32, 2 };
        expect (! loaded[0].samePair (cables[0]) && cables[0].range.selected() == sar::Format { 48000, 32, 2 });
        cables[1].range = { { 32000, 16, 1 }, { 44100, 24, 1 } };
        const auto mono = cables[1].endpoints();
        expect (mono && mono->playback.channelCount == 1 && mono->recording.channelCount == 1);
        for (auto text : { "[44100,16,2,32000,24,2]", "[44100,24,1,48000,16,2]", "[44100,16,2,48000,16,1]",
                           "[44100,16,2,48000,16]", "[44100,16,1,48000,20,2]", "[44100,16,1,48000,24,true]" })
            expect (! loaded[0].readFormat (juce::JSON::parse (text)) && loaded[0].range == sar::FormatRange {});
        expect (! loaded[0].processing);
        for (auto text : { "[]", "[13,0,1,false]", "[-61,0,0,false]", "[0,101,0,false]", "[0,0,5,true]", "[0,0,1,1]" })
            expect (! loaded[0].readMix (juce::JSON::parse (text)) && loaded[0].mix == sar::Mix {});
        cables[0].mix = { -6, -32, sar::Mix::swap, true };
        expect (loaded[0].readMix (cables[0].mixValues()) && loaded[0].mix == cables[0].mix);
        for (auto text : { "[8000,8]", "[8000,8,true]", "[7999,8,2]", "[96000,8,2]", "[8000,24,2]", "[8000,8,3]" })
            expect (! loaded[0].readProcessing (juce::JSON::parse (text)) && ! loaded[0].processing);
        cables[0].processing = sar::Format { 8000, 8, 2 };
        expect (loaded[0].readProcessing (cables[0].processingValues()) && loaded[0].processing == cables[0].processing);
        cables[1].processing = sar::Format { 8000, 8, 2 };
        expect (! CableStore::valid (cables));
        cables[1].processing.reset();
        cables[0].listen = true;
        cables[1].listen = false;
        for (size_t i = 0; i < 2; ++i)
        {
            expect (cables[i].listenRequested (loaded[i], {}));
            expect (cables[i].listenRequested (cables[i], cables[i].id));
            expect (! cables[i].listenRequested (cables[i], cables[1 - i].id));
            expect (! cables[i].listenRequested (cables[i], {}));
        }
        expect (CableStore::save (file, cables).wasOk());
        expect (CableStore::load (file, loaded) == Status::loaded && loaded == cables);
        std::swap (cables[0], cables[1]);
        cables[0].name = "Music";
        expect (CableStore::save (file, cables).wasOk());
        expect (CableStore::load (file, loaded) == Status::loaded && loaded == cables);
        cables.pop_back();
        expect (CableStore::save (file, cables).wasOk());
        expect (CableStore::load (file, loaded) == Status::loaded && loaded == cables);
        const auto renamed = loaded.empty() ? std::nullopt : loaded.front().endpoints();
        expect (renamed && juce::String (renamed->playback.id) == out.id && juce::String (renamed->recording.id) == in.id
                && juce::String (renamed->playback.name) == "Music" && juce::String (renamed->recording.name) == "Music");
        expect (! paths.settings().exists() && ! paths.profiles().exists() && ! paths.directDrafts().exists());

        beginTest ("Invalid cable lists cannot replace a saved configuration");
        const auto good = file.loadFileAsString();
        expect (! sar::Endpoints::make (L"same", L"same", L"A", L"B"));
        expect (! sar::Endpoints::make (L"out", L"in", std::wstring_view (L"A\0B", 3), L"B"));
        expect (CableStore::save (file, { cables[0], { "music" } }).failed());
        expect (CableStore::save (file, { cables[0], { "OBS", cables[0].id } }).failed());
        expect (! CableStore::valid ({ { "OBS", "abc" } }) && ! CableStore::valid ({ { " " } })
                && ! CableStore::valid ({ { "Music\nOBS" } }));
        const auto emoji = juce::String::fromUTF8 ("🎧");
        expect (CableStore::valid ({ { juce::String::repeatedString (emoji, 31) + "a" } }));
        expect (! CableStore::valid ({ { juce::String::repeatedString (emoji, 32) } }));
        CableStore::List full;
        for (size_t i = 0; i < CableStore::limit; ++i)
            full.push_back ({ "Cable " + juce::String (i) });
        expect (CableStore::valid (full));
        full.push_back ({ "Extra" });
        expect (CableStore::save (file, full).failed());
        expectEquals (file.loadFileAsString(), good);

        beginTest ("A broken cable file preserves the backup and newer formats block writes");
        expect (CableStore::save (file, {}).wasOk());
        expect (CableStore::load (file, loaded) == Status::loaded && loaded.empty());
        expect (file.replaceWithText (good.replace (cables[0].id, "bad")));
        expect (CableStore::load (file, loaded) == Status::recovered && loaded == cables);
        expect (CableStore::save (file, {}).wasOk());
        expectEquals (backupOf (file).loadFileAsString(), good);
        const auto future = good.replace ("\"version\": 1,", "\"version\": 2,");
        expect (file.replaceWithText (future));
        expect (CableStore::load (file, loaded) == Status::unsupported && loaded == cables);
        expect (CableStore::save (file, {}).failed());
        expectEquals (file.loadFileAsString(), future);
        expect (file.replaceWithText ("{") && backupOf (file).deleteFile());
        expect (CableStore::load (file, loaded) == Status::unreadable && CableStore::save (file, {}).failed());
    }

    void verifyWriteFailure()
    {
        beginTest ("A failed write reports an error and keeps the old version");
        const test::TemporaryFolder folder;
        const auto file = folder.path.getChildFile ("file.json");
        expect (writeFileAtomically (file, "old").wasOk());

        const auto lock = CreateFileW (file.getFullPathName().toWideCharPointer(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                       OPEN_EXISTING, 0, nullptr);
        const auto result = writeFileAtomically (file, "new");
        CloseHandle (lock);
        expect (result.failed());
        logMessage ("  " + result.getErrorMessage().replace (folder.path.getFullPathName(), "<folder>"));
        expectEquals (file.loadFileAsString(), juce::String ("old"));
        expectEquals (folder.path.getNumberOfChildFiles (juce::File::findFiles), 1);

        expect (writeFileAtomically (file, "new").wasOk());
        expectEquals (backupOf (file).loadFileAsString(), juce::String ("old"));
        expect (writeFileAtomically (file.getChildFile ("below a file"), "x").failed());
    }

    void verifySettings()
    {
        beginTest ("Settings survive saving and damage");
        const test::TemporaryFolder folder;
        const auto file = folder.path.getChildFile ("settings.json");
        juce::String warning;
        auto settings = Settings::load (file, warning);
        expect (warning.isEmpty());
        expect (! settings.startMinimised && ! settings.startProcessing && ! settings.muted && settings.confirmedStart.isEmpty());

        settings.language = Language::russian;
        settings.input = { "id-1", juce::String::fromUTF8 ("Микрофон") };
        settings.inputChannels = ChannelChoice::second;
        settings.bufferFrames = 960;
        settings.muted = settings.startMinimised = settings.startProcessing = true;
        settings.folders = { { "C:\\A", true }, { "C:\\B", false } };
        settings.monitorLevelDb = -30.0f;
        settings.voices[""] = { 120, 7, -4, true };
        settings.voices["input"] = { 80, 3, 5, true };
        settings.voiceInput = { "mic-2", "Second microphone" };
        settings.voiceOutput = { "line-2", "Second cable" };
        settings.voiceSource = "input";
        settings.voicePanelArrangement = "speed,signal|monitoring";
        settings.confirmedStart = settings.startSignature();
        expect (settings.save (file).wasOk() && settings.save (file).wasOk());

        const auto check = [this, &settings] (const Settings& loaded)
        {
            expect (loaded.voice ("") == VoiceSpeed::Options { 120, 7, -4, false }
                    && loaded.voice ("input") == VoiceSpeed::Options { 80, 3, 5, false },
                    "Per-source speed is saved; enabling it is session-only");
            expect (loaded.language == settings.language && loaded.input == settings.input && loaded.folders == settings.folders
                    && loaded.voiceInput == settings.voiceInput && loaded.voiceOutput == settings.voiceOutput
                    && loaded.voiceSource == settings.voiceSource && loaded.voicePanelArrangement == settings.voicePanelArrangement
                    && loaded.inputChannels == settings.inputChannels && loaded.bufferFrames == 960 && loaded.muted
                    && loaded.startMinimised && loaded.startProcessing && loaded.monitorLevelDb == -30.0f
                    && loaded.confirmedStart == loaded.startSignature());
        };
        check (Settings::load (file, warning));
        expect (warning.isEmpty());

        file.replaceWithText ("{ \"version\": 1, ");
        check (Settings::load (file, warning));
        expect (warning.isNotEmpty());

        backupOf (file).deleteFile();
        warning.clear();
        expect (! Settings::load (file, warning).startProcessing && warning.isNotEmpty());

        beginTest ("The confirmed start depends on the whole route");
        auto changed = settings;
        changed.outputChannels = ChannelChoice::first;
        expect (changed.startSignature() != settings.startSignature());
    }

    void verifySessionGuard()
    {
        beginTest ("Only unfinished plugin work in this Windows logon offers recovery");
        const test::TemporaryFolder folder;
        const auto marker = folder.path.getChildFile ("session.json");
        {
            SessionGuard guard (marker);
            expect (! guard.previousInterruption().has_value());
            guard.enter ("loading", "id-7", "Effect");
        }
        {
            SessionGuard guard (marker);
            expect (guard.previousInterruption().has_value() && guard.previousInterruption()->effectId == "id-7");
            guard.settled();
        }
        {
            SessionGuard guard (marker);
            expect (! guard.previousInterruption() && ! marker.existsAsFile());
            guard.enter ("editor", "id-7", "Effect");
            expect (SessionGuard (marker).previousInterruption().has_value());
            auto previous = juce::JSON::parse (marker);
            previous.getDynamicObject()->setProperty ("logon", "another-logon");
            expect (marker.replaceWithText (juce::JSON::toString (previous)));
            expect (! SessionGuard (marker).previousInterruption());
            guard.enter ("loading", "id-7", "Effect");
            expect (marker.setLastModificationTime (juce::Time (1000)));
            expect (! SessionGuard (marker).previousInterruption());
        }
        for (const auto* stale : { R"({"stage":"running"})", R"({"stage":"loading","effectId":"id-7","effectName":"Effect"})", "{" })
        {
            expect (marker.replaceWithText (stale));
            expect (! SessionGuard (marker).previousInterruption());
        }
    }

    void verifyTexts()
    {
        beginTest ("Texts and numbers follow the language");
        setCurrentLanguage (Language::russian);
        expectEquals (formatBuffer (480, 48000.0), juce::String::fromUTF8 ("480 сэмплов (10,0 мс)"));
        expectEquals (formatBuffer (128, 48000.0), juce::String::fromUTF8 ("128 сэмплов (2,7 мс)"));
        setCurrentLanguage (Language::english);
        expectEquals (formatBuffer (480, 48000.0), juce::String ("480 samples (10.0 ms)"));
        expectEquals (formatBuffer (256, 48000.0), juce::String ("256 samples (5.3 ms)"));
        expectEquals (formatBuffer (512, 48000.0), juce::String ("512 samples (10.7 ms)"));
        expectEquals (tr (Text::activeCount, { "%2", "x" }), juce::String ("Active: %2 of x"));

        for (int index = 0; index < static_cast<int> (Text::count); ++index)
        {
            const auto placeholders = [index] (Language language)
            {
                setCurrentLanguage (language);
                const auto text = tr (static_cast<Text> (index));
                auto count = 0;

                for (auto number = 1; number <= 4; ++number)
                    count += text.contains ("%" + juce::String (number)) ? (1 << number) : 0;

                return count;
            };
            expectEquals (placeholders (Language::russian), placeholders (Language::english), "Text " + juce::String (index));
        }

        setCurrentLanguage (Language::english);
    }
};

StateTests stateTests;

} // namespace
