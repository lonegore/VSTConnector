#include "TestSupport.h"
#include "app/Strings.h"
#include "state/AtomicFile.h"
#include "state/DirectDrafts.h"
#include "state/ProfileStore.h"
#include "state/SessionGuard.h"
#include "state/Settings.h"

#include <windows.h>

namespace
{

class StateTests final : public juce::UnitTest
{
public:
    StateTests() : UnitTest ("State", "State") {}

    void runTest() override
    {
        verifyProfiles();
        verifyDrafts();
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
