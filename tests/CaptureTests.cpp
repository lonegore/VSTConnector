#include "CaptureTest.h"
#include "FakeAsio.h"
#include "app/AsioRoute.h"
#include "Studio.h"
#include "Snapshot.h"
#include "app/BackgroundAudio.h"
#include "audio/SarPair.h"
#include "audio/StreamAudio.h"
#include "audio/CablePcm.h"
#include "audio/CableService.h"
#include "effects/PlainEffect.h"
#include "state/AtomicFile.h"
#include "ui/CablePage.h"
#include "ui/DirectPage.h"
#include "ui/HeaderBar.h"
#include "ui/MainView.h"
#include "ui/Menus.h"
#include "ui/Theme.h"

#include <map>
#include <optional>
#include <sddl.h>

namespace
{

using Kind = CaptureSetup::Outcome::Kind;
using Action = CaptureSetup::Action;
using Obstacle = CaptureSetup::Obstacle;

constexpr auto firstMicrophone = "{0.0.1.00000000}.{11111111-2222-3333-4444-555555555555}";
constexpr auto secondMicrophone = "{0.0.1.00000000}.{66666666-7777-8888-9999-aaaaaaaaaaaa}";
constexpr auto speakers = "{0.0.0.00000000}.{66666666-7777-8888-9999-aaaaaaaaaaaa}";
constexpr auto effectName = "{d04e05a6-594b-4fb6-a80d-01af5eed7d1d},";
constexpr auto modesName = "{d3993a3f-99c2-4402-b5ec-a92a0367664b},";
constexpr auto ours = "{564DCB87-CD1F-4AC3-A040-"; // then the build
constexpr auto foreign = "{EACD2258-0000-4FF4-B36D-419E924A6D79}";
constexpr auto defaultMode = "{C18E2F7E-933D-4965-B7D1-1EEF228D2AF3}";

/** A copy of the registry branches that matter, below a key of its own of the current user. Removed at the end. */
class TestRegistry
{
public:
    explicit TestRegistry (const juce::File& folder, const juce::String& suffix = juce::Uuid().toString()) : root ("Software\\VstcTest-" + suffix)
    {
        places = { HKEY_CURRENT_USER, root + "\\Devices", root + "\\Audio", root + "\\Classes", root + "\\Own", folder };
        places.restartDevice = [this] (const juce::String&) { ++restarts; return canRestart; };
        places.outputs = root + "\\Outputs";
        setNumber (device (speakers), "DeviceState", 1);
        setNumber ("Audio", "DisableProtectedAudioDG", 1);
        for (const auto* id : { firstMicrophone, secondMicrophone })
            setNumber (device (id), "DeviceState", 1);
        for (const auto* classes : { "Classes\\CLSID", "Classes\\AudioEngine\\AudioProcessingObjects" }) // always there
            setText (classes, {}, {});
    }

    ~TestRegistry() { RegDeleteTreeW (HKEY_CURRENT_USER, root.toWideCharPointer()); }

    static juce::String device (const juce::String& id)
    {
        return (id.startsWith ("{0.0.0.") ? "Outputs\\" : "Devices\\") + id.fromLastOccurrenceOf (".", false, false);
    }
    static juce::String effects (const juce::String& id) { return device (id) + "\\FxProperties"; }

    void setNumber (const juce::String& key, const juce::String& name, DWORD value) const
    {
        RegSetKeyValueW (HKEY_CURRENT_USER, path (key).toWideCharPointer(), name.toWideCharPointer(), REG_DWORD, &value, sizeof (value));
    }

    void setText (const juce::String& key, const juce::String& name, const juce::String& value) const
    {
        RegSetKeyValueW (HKEY_CURRENT_USER, path (key).toWideCharPointer(), name.toWideCharPointer(), REG_SZ, value.toWideCharPointer(),
                         static_cast<DWORD> ((value.length() + 1) * sizeof (wchar_t)));
    }

    void setList (const juce::String& key, const juce::String& name, const juce::String& value) const
    {
        std::wstring list (value.toWideCharPointer());
        list.push_back (0);
        RegSetKeyValueW (HKEY_CURRENT_USER, path (key).toWideCharPointer(), name.toWideCharPointer(), REG_MULTI_SZ, list.c_str(),
                         static_cast<DWORD> ((list.size() + 1) * sizeof (wchar_t)));
    }

    void remove (const juce::String& key) const { RegDeleteTreeW (HKEY_CURRENT_USER, path (key).toWideCharPointer()); }

    void removeValue (const juce::String& key, const juce::String& name) const
    {
        RegDeleteKeyValueW (HKEY_CURRENT_USER, path (key).toWideCharPointer(), name.toWideCharPointer());
    }

    std::optional<DWORD> number (const juce::String& key, const juce::String& name) const
    {
        DWORD value = 0, bytes = sizeof (value);
        if (RegGetValueW (HKEY_CURRENT_USER, path (key).toWideCharPointer(), name.toWideCharPointer(), RRF_RT_REG_DWORD,
                          nullptr, &value, &bytes) != ERROR_SUCCESS)
            return std::nullopt;
        return value;
    }

    /** An empty text gives the inherited rights back. */
    void setRights (const juce::String& key, const wchar_t* rules) const
    {
        HKEY handle = nullptr;
        PSECURITY_DESCRIPTOR rights = nullptr;
        RegOpenKeyExW (HKEY_CURRENT_USER, path (key).toWideCharPointer(), 0, WRITE_DAC, &handle);
        ConvertStringSecurityDescriptorToSecurityDescriptorW (rules, SDDL_REVISION_1, &rights, nullptr);
        RegSetKeySecurity (handle, DACL_SECURITY_INFORMATION, rights);
        LocalFree (rights);
        RegCloseKey (handle);
    }

    /** Every key and value below the root: path and name, then type and bytes. */
    std::map<juce::String, juce::String> content() const
    {
        std::map<juce::String, juce::String> result;
        read (root, result);
        return result;
    }

    juce::String text (const juce::String& key, const juce::String& name) const
    {
        wchar_t value[300] {};
        DWORD bytes = sizeof (value) - sizeof (wchar_t);
        RegGetValueW (HKEY_CURRENT_USER, path (key).toWideCharPointer(), name.toWideCharPointer(), RRF_RT_REG_SZ | RRF_RT_REG_MULTI_SZ,
                      nullptr, value, &bytes);
        return value;
    }

    CaptureSetup::Places places;
    int restarts = 0;
    bool canRestart = true;

private:
    juce::String path (const juce::String& key) const { return root + "\\" + key; }

    static void read (const juce::String& path, std::map<juce::String, juce::String>& result)
    {
        HKEY key = nullptr;
        if (RegOpenKeyExW (HKEY_CURRENT_USER, path.toWideCharPointer(), 0, KEY_READ, &key) != ERROR_SUCCESS)
            return;
        result[path] = "key";
        wchar_t name[300];
        BYTE data[2000];
        for (DWORD i = 0;; ++i)
        {
            DWORD length = ARRAYSIZE (name), bytes = sizeof (data), type = 0;
            if (RegEnumValueW (key, i, name, &length, nullptr, &type, data, &bytes) != ERROR_SUCCESS)
                break;
            result[path + " : " + juce::String (name)] = juce::String (type) + " " + juce::String::toHexString (data, static_cast<int> (bytes));
        }
        for (DWORD i = 0;; ++i)
        {
            DWORD length = ARRAYSIZE (name);
            if (RegEnumKeyExW (key, i, name, &length, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
                break;
            read (path + "\\" + juce::String (name), result);
        }
        RegCloseKey (key);
    }

    const juce::String root;
};

/** Plays the part of the effect inside Windows Audio. */
class Stream
{
public:
    Stream (const juce::String& prefix, const juce::String& id)
    {
        apo::SessionPlace place;
        (prefix + id).copyToUTF16 (place.name, sizeof (place.name));
        if (session.open (place, id.toWideCharPointer(), format) == S_OK)
            startStream();
    }

    void startStream()
    {
        bridge = std::make_unique<apo::CaptureBridge> (*session.exchange(), format, session.requestEvent());
    }

    /** The loudness of the answer to a steady signal. */
    float send (float level)
    {
        samples.assign (format.maxFrames, level);
        APO_CONNECTION_PROPERTY buffer { reinterpret_cast<UINT_PTR> (samples.data()), format.maxFrames, BUFFER_VALID, 0 };
        bridge->process (buffer, buffer);
        return samples.back();
    }

    bool gives (float expected, float level = 0.25f)
    {
        return test::pumpUntil ([&] { return std::abs (send (level) - expected) < 1.0e-4f; }, 10000);
    }

    /** Longer than the patience of the effect. */
    bool isSilentFor (double seconds)
    {
        for (int packet = 0; packet < juce::roundToInt (seconds * 100.0); ++packet)
        {
            send (0.25f);
            if (std::any_of (samples.begin(), samples.end(), [] (float sample) { return sample != 0.0f; }))
                return false;
            if (packet % 20 == 0)
                test::pumpMessages (5);
        }
        return true;
    }

    static constexpr apo::BlockFormat format { 480, 1, 48000 };
    std::vector<float> samples;
    apo::CaptureSession session;
    std::unique_ptr<apo::CaptureBridge> bridge;
};

class CaptureTests final : public juce::UnitTest
{
public:
    CaptureTests() : UnitTest ("Cable-free microphone", "Capture") {}

    void runTest() override
    {
        theme::LookAndFeel lookAndFeel;
        juce::LookAndFeel::setDefaultLookAndFeel (&lookAndFeel);
        const juce::ScopeGuard restoreLook { [] { juce::LookAndFeel::setDefaultLookAndFeel (nullptr); } };
        verifyInstallAndRemove();
        verifyStreamEffect();
        verifySharedProtection();
        verifyProtectedAudio();
        verifyForeignEffects();
        verifyCompositeOutput();
        verifyEqualizerReplacement();
        verifyUpdates();
        verifyRefusals();
        verifyLostNotes();
        verifyRecovery();
        verifyMove();
        verifyStreamStartup();
        verifyEndpointRestart();
        verifyAudioRecovery();
        verifyExitDuringSetup();
        verifyPage();
        verifyIdleMeter();
        verifyProcessing();
        verifyIdleStatus();
        verifyCableFeedback();
        verifyVirtualCables();
    }

private:
    using Status = AppController::Status;
    static juce::MemoryBlock dll (const char* text) { return { text, std::strlen (text) }; }

    void verifyInstallAndRemove()
    {
        beginTest ("The effect is added to one microphone and removed without a trace");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const CaptureSetup setup (registry.places, dll ("one"));
        registry.setText (registry.effects (firstMicrophone), "Something", "else");
        const auto before = registry.content();
        expect (! setup.state (firstMicrophone).installed && setup.state (firstMicrophone).obstacle == Obstacle::none);

        for (int round = 0; round < 2; ++round)
        {
            expect (setup.change (firstMicrophone, true).kind == Kind::done);
            expect (setup.change (firstMicrophone, true).kind == Kind::done, "again changes nothing");
            const auto state = setup.state (firstMicrophone);
            expect (state.installed && ! state.outdated && state.obstacle == Obstacle::none);
            expect (! setup.state (secondMicrophone).installed);
            const auto effects = registry.effects (firstMicrophone);
            expect (registry.text (effects, juce::String (effectName) + "7").startsWith (ours));
            expectEquals (registry.text (effects, juce::String (modesName) + "7"), juce::String (defaultMode));
            expectEquals (registry.text (juce::String ("Own\\") + firstMicrophone, "User"), CaptureSetup::currentUser());
            const juce::File file (registry.text ("Classes\\CLSID\\" + registry.text (effects, juce::String (effectName) + "7") + "\\InprocServer32", {}));
            expectEquals (file.loadFileAsString(), juce::String ("one"));
            expectEquals (registry.places.folder.getNumberOfChildFiles (juce::File::findFiles), 1);

            expect (setup.change (secondMicrophone, true).kind == Kind::done); // has had no settings for effects at all
            expect (setup.change (firstMicrophone, false).kind == Kind::done);
            expect (file.existsAsFile() && setup.state (secondMicrophone).installed, "still in use");
            expect (setup.change (secondMicrophone, false).kind == Kind::done);
            expect (registry.content() == before);
            expect (! registry.places.folder.exists());
        }

        expectEquals (registry.restarts, 10);
        registry.canRestart = false;
        expect (setup.change (firstMicrophone, true).kind == Kind::reconnect && setup.state (firstMicrophone).installed);
        expect (setup.change (firstMicrophone, false).kind == Kind::reconnect);
        expect (registry.content() == before);
    }

    void verifyStreamEffect()
    {
        beginTest ("An empty render endpoint can opt into a first stream effect and return to its original state");
        {
            const test::TemporaryFolder folder;
            TestRegistry registry (folder.path.getChildFile ("Program"));
            const auto fx = registry.effects (speakers);
            const auto slot = juce::String (effectName) + "13";
            const auto modes = juce::String (modesName) + "5";
            const auto off = "{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5";
            registry.setNumber ("Audio", "DisableProtectedAudioDG", 0);
            bool refuse = false;
            registry.places.setEndpointEnabled = [&] (const auto& id, bool enabled) { return id == speakers && (enabled || ! refuse); };
            juce::uint32 probe = 0;
            registry.places.checkStream = [&] (const auto& id) { expect (id == speakers); return probe; };
            const CaptureSetup setup (registry.places, dll ("first"));
            const auto change = [&] (Action action) { return setup.changeTask ({ speakers }, action)().kind; };
            const auto connection = [&] { return CaptureSetup::streamConnection (setup.streamState (speakers)); };
            const auto original = registry.content();
            const auto create = connection();
            expect (create && *create != Action::streamOn, "Offer explicit first-effect setup on a bare output");
            if (create)
            {
                expect (change (Action::streamOn) == Kind::blocked && registry.content() == original);
                refuse = true;
                expect (change (*create) == Kind::failed && registry.content() == original, "Refresh failure rolls back a new FxProperties key");
                refuse = false;
                probe = CaptureSetup::graphFailure;
                const auto failure = setup.changeTask ({ speakers }, *create)();
                expect (failure.kind == Kind::failed && failure.code == ERROR_DEVICE_NOT_AVAILABLE && registry.content() == original,
                        "Unusable shared audio graph rolls back and reports a failed audio check");
                probe = 0;
                using T = CaptureSetup::Trial;
                using P = streamAudio::Probe;
                for (auto working : { T::compositeWithLegacy, T::single, T::legacy, T::none })
                {
                    auto automatic = registry.places;
                    std::vector<T> seen;
                    automatic.verifyEffect = [&] (const auto& id)
                    {
                        seen.push_back (setup.streamTrial (id));
                        return streamAudio::OutputCheck { P::unmatched, seen.back() == working ? P::ready : P::unmatched, {} };
                    };
                    const CaptureSetup helper (automatic, dll ("first"));
                    const auto result = helper.changeTask ({ speakers }, *create)();
                    const std::vector<T> order { T::compositeWithLegacy, T::single, T::legacy };
                    expect (seen.size() == (working == order[0] ? 1u : working == order[1] ? 2u : 3u)
                            && std::equal (seen.begin(), seen.end(), order.begin()));
                    if (working == T::none)
                        expect (result.kind == Kind::failed && result.code == ERROR_NOT_SUPPORTED);
                    else
                    {
                        expect (result.kind == Kind::done && setup.streamTrial (speakers) == working);
                        expect (helper.changeTask ({ speakers }, *create)().kind == Kind::blocked
                                && setup.streamTrial (speakers) == working, "Never reconfigure a working connection");
                        expect (change (Action::streamOff) == Kind::done);
                    }
                    expect (registry.content() == original, "Remove all changes when no slot works or after disconnect");
                }
                for (auto inconclusive : { P::noEvents, P::initialized, P::format, P::access, P::unavailable })
                {
                    auto automatic = registry.places;
                    int checks = 0;
                    automatic.verifyEffect = [&] (const auto&)
                    {
                        ++checks;
                        return streamAudio::OutputCheck { inconclusive, P::unmatched, {} };
                    };
                    const CaptureSetup helper (automatic, dll ("first"));
                    expect (helper.changeTask ({ speakers }, *create)().kind == Kind::failed
                            && checks == 1 && registry.content() == original, "Uncertain results must not trigger slot changes");
                }
                expect (change (*create) == Kind::done && setup.streamState (speakers) == CaptureSetup::StreamState::installed);
                expect (registry.text (fx, modes) == defaultMode && registry.text (fx, slot).isNotEmpty());
                const auto installed = registry.content();
                const auto single = juce::String (effectName) + "5";
                const auto clsid = registry.text (fx, slot);
                const auto lfx = juce::String (effectName) + "1";
                const auto mfx = juce::String (effectName) + "6";
                expect (setup.streamTrial (speakers) == CaptureSetup::Trial::compositeWithLegacy);
                registry.setText (fx, mfx, foreign);
                const auto occupiedMfx = registry.content();
                expect (change (Action::streamLegacy) == Kind::blocked && registry.content() == occupiedMfx,
                        "A legacy stream effect cannot displace or mask a modern driver effect");
                registry.removeValue (fx, mfx);
                probe = CaptureSetup::graphFailure;
                expect (change (Action::streamLegacy) == Kind::failed && registry.content() == installed);
                probe = 0;
                expect (change (Action::streamLegacy) == Kind::done && registry.text (fx, lfx) == clsid
                        && registry.text (fx, slot).isEmpty() && registry.text (fx, single).isEmpty()
                        && registry.text (fx, modes).isEmpty() && setup.streamTrial (speakers) == CaptureSetup::Trial::legacy
                        && setup.streamReport (speakers).contains ("FX1=ours") && setup.streamState (speakers) == CaptureSetup::StreamState::installed);
                const auto legacy = registry.content();
                expect (change (Action::streamSingle) == Kind::blocked && change (Action::streamComposite) == Kind::blocked);
                expect (setup.change (firstMicrophone, true).kind == Kind::done && setup.change (firstMicrophone, false).kind == Kind::done
                        && registry.content() == legacy, "LFX keeps the shared DLL registration and protection settings in use");
                refuse = true;
                expect (change (Action::restoreLegacy) == Kind::failed && registry.content() == legacy);
                expect (change (Action::streamOff) == Kind::failed && registry.content() == legacy);
                refuse = false;
                expect (change (Action::restoreLegacy) == Kind::done && registry.content() == installed);
                probe = CaptureSetup::graphFailure;
                expect (change (Action::streamSingle) == Kind::failed && registry.content() == installed,
                        "A failed single SFX probe restores the Test 2 list");
                probe = 0;
                expect (change (Action::streamSingle) == Kind::done && registry.text (fx, single) == clsid
                        && registry.text (fx, slot).isEmpty() && setup.streamState (speakers) == CaptureSetup::StreamState::installed,
                        "Switch a Test 2 trial to the single SFX property");
                const auto switched = registry.content();
                const auto report = setup.streamReport (speakers);
                expect (report.contains ("FX5=ours FX13.count=0") && report.contains ("COM.dll=ok")
                        && ! report.contains (folder.path.getFullPathName()) && ! report.contains (speakers));
                expect (setup.change (firstMicrophone, true).kind == Kind::done && setup.change (firstMicrophone, false).kind == Kind::done
                        && registry.content() == switched, "A single SFX still owns its registration and protection after microphone removal");
                expect (change (Action::streamSingle) == Kind::blocked && registry.content() == switched);
                refuse = true;
                expect (change (Action::streamOff) == Kind::failed && registry.content() == switched);
                refuse = false;
                expect (change (Action::streamComposite) == Kind::done && registry.content() == installed);
                expect (change (Action::streamLegacy) == Kind::done && change (Action::streamOff) == Kind::done && registry.content() == original);
                expect (change (*create) == Kind::done && registry.text (fx, slot) == clsid);
                expect (change (Action::streamSingle) == Kind::done);
                const CaptureSetup updated (registry.places, dll ("test4"));
                expect (updated.streamState (speakers) == CaptureSetup::StreamState::outdated
                        && updated.changeTask ({ speakers }, Action::streamOff)().kind == Kind::done
                        && registry.content() == original, "Test 4 removes Test 3 single SFX including our added modes and key");
                expect (updated.changeTask ({ speakers }, *create)().kind == Kind::done
                        && updated.streamState (speakers) == CaptureSetup::StreamState::installed
                        && updated.changeTask ({ speakers }, Action::streamOff)().kind == Kind::done && registry.content() == original);
                expect (change (*create) == Kind::done);
                registry.setText (fx, single, foreign);
                const auto occupied = registry.content();
                expect (change (Action::streamSingle) == Kind::blocked && registry.content() == occupied);
                registry.removeValue (fx, single);
                const auto reinstalled = registry.content();
                refuse = true;
                expect (change (Action::streamOff) == Kind::failed && registry.content() == reinstalled);
                refuse = false;
                expect (change (Action::streamOff) == Kind::done && registry.content() == original, "Remove only what setup added");
                registry.setNumber (fx, off, 1);
                registry.setList (fx, modes, defaultMode);
                const auto disabled = registry.content();
                const auto withEffects = connection();
                expect (withEffects && withEffects != create && change (*create) == Kind::blocked);
                if (withEffects)
                {
                    probe = CaptureSetup::graphFailure;
                    expect (change (*withEffects) == Kind::failed && registry.content() == disabled, "Undo the effects switch on a failed probe");
                    probe = 0;
                    expect (change (*withEffects) == Kind::done && registry.number (fx, off) == DWORD { 0 });
                    expect (change (Action::streamLegacy) == Kind::done && registry.text (fx, modes) == defaultMode
                            && change (Action::streamOff) == Kind::done && registry.content() == disabled);
                    expect (change (*withEffects) == Kind::done);
                    expect (change (Action::streamSingle) == Kind::done);
                    expect (change (Action::streamOff) == Kind::done && registry.content() == disabled);
                }
                registry.remove (fx);
                registry.setNumber (fx, "Other", 77);
                expect (change (*create) == Kind::done);
                registry.setList (fx, modes, foreign);
                expect (change (Action::streamOff) == Kind::done && registry.text (fx, modes) == foreign
                        && registry.number (fx, "Other") == DWORD { 77 });
                registry.remove (fx);
                for (const auto& property : { juce::String (effectName) + "5", juce::String (effectName) + "1",
                                         juce::String (effectName) + "2", slot, modes })
                {
                    registry.setText (fx, property, foreign);
                    const auto before = registry.content();
                    expect (! connection() && change (*create) == Kind::blocked && registry.content() == before);
                    registry.remove (fx);
                }
            }
        }
        beginTest ("Per-stream setup preserves vendor effects, disables protected audio and rolls back a failed refresh");
        using S = CaptureSetup::StreamState;
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        bool refuse = false;
        registry.places.setEndpointEnabled = [&] (const juce::String& deviceId, bool enabled)
        {
            expect (deviceId == speakers);
            return enabled || ! refuse;
        };
        const CaptureSetup setup (registry.places, dll ("sfx"));
        const auto fx = registry.effects (speakers);
        const auto slot = juce::String (effectName) + "13";
        const auto change = [&] (Action action) { return setup.changeTask (juce::StringArray (speakers), action)().kind; };
        const auto protection = [&] { return registry.number ("Audio", "DisableProtectedAudioDG"); };
        expect (setup.streamState (firstMicrophone) == S::unsupported);
        expect (change (Action::streamOn) == Kind::blocked);
        registry.setList (fx, slot, foreign);
        registry.setList (fx, juce::String (modesName) + "5", defaultMode);
        const auto original = registry.content();
        expect (setup.streamState (speakers) == S::available);
        expect (change (Action::streamOn) == Kind::done && setup.streamState (speakers) == S::installed);
        expect (registry.text (fx, slot) == foreign && change (Action::streamOn) == Kind::blocked);
        const auto vendor = registry.content();
        expect (change (Action::streamSingle) == Kind::blocked && registry.content() == vendor, "Never convert a vendor chain");
        expect (change (Action::streamLegacy) == Kind::blocked && registry.content() == vendor);
        expect (CaptureSetup (registry.places, dll ("new")).streamState (speakers) == S::outdated);
        expect (change (Action::streamOff) == Kind::done && registry.content() == original);
        refuse = true;
        expect (change (Action::streamOn) == Kind::failed && registry.content() == original);

        beginTest ("Connecting SFX turns off Protected Audio and disconnecting restores the previous value");
        refuse = false;
        registry.setNumber ("Audio", "DisableProtectedAudioDG", 0);
        const auto withoutProtection = registry.content();
        expect (setup.streamState (speakers) == S::protectedAudio);
        expect (CaptureSetup::streamConnection (S::protectedAudio) == Action::streamOn);
        expect (CaptureSetup::streamConnection (setup.streamState (speakers)) == Action::streamOn);
        refuse = true;
        expect (change (Action::streamOn) == Kind::failed && registry.content() == withoutProtection);
        refuse = false;
        expect (change (Action::streamOn) == Kind::done && protection() == DWORD { 1 });
        expect (setup.streamState (speakers) == S::installed && registry.text (fx, slot) == foreign);
        expect (registry.number ("Own", "ProtectedAudio") == DWORD { 0 });
        expect (change (Action::streamOff) == Kind::done);
        expect (registry.content() == withoutProtection && protection() == DWORD { 0 });

        beginTest ("An absent protection value is restored as absent after SFX");
        registry.removeValue ("Audio", "DisableProtectedAudioDG");
        const auto missing = registry.content();
        expect (! protection().has_value() && setup.streamState (speakers) == S::protectedAudio);
        expect (change (Action::streamOn) == Kind::done && protection() == DWORD { 1 });
        expect (registry.number ("Own", "ProtectedAudioMissing") == DWORD { 1 });
        expect (change (Action::streamOff) == Kind::done && registry.content() == missing && ! protection().has_value());

        beginTest ("An already disabled protection is left alone when SFX is connected");
        registry.setNumber ("Audio", "DisableProtectedAudioDG", 1);
        const auto already = registry.content();
        expect (setup.streamState (speakers) == S::available);
        expect (change (Action::streamOn) == Kind::done);
        expect (change (Action::streamOff) == Kind::done && registry.content() == already && protection() == DWORD { 1 });

        beginTest ("SFX with Windows system effects turns off Protected Audio and rolls back failures");
        constexpr auto off = "{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5";
        registry.setNumber (fx, off, 1);
        registry.setNumber ("Audio", "DisableProtectedAudioDG", 0);
        const auto disabled = registry.content();
        expect (setup.streamState (speakers) == S::effectsOff);
        expect (CaptureSetup::streamConnection (S::effectsOff) == Action::streamOnWithEffects);
        expect (change (Action::streamOn) == Kind::blocked && registry.content() == disabled);
        refuse = true;
        expect (change (Action::streamOnWithEffects) == Kind::failed && registry.content() == disabled);
        refuse = false;
        expect (change (Action::streamOnWithEffects) == Kind::done && registry.number (fx, off) == DWORD { 0 });
        expect (protection() == DWORD { 1 });
        const auto installed = registry.content();
        expect (setup.streamState (speakers) == S::installed && registry.text (fx, slot) == foreign);
        expect (! CaptureSetup::streamConnection (S::installed));
        refuse = true;
        expect (change (Action::streamOff) == Kind::failed && registry.content() == installed);
        refuse = false;

        registry.setNumber (fx, off, 1);
        registry.setNumber ("Audio", "DisableProtectedAudioDG", 0);
        const auto heldWithoutProtection = registry.content();
        expect (setup.streamState (speakers) == S::installedEffectsOff);
        expect (CaptureSetup::streamConnection (setup.streamState (speakers)) == Action::streamOnWithEffects);
        refuse = true;
        expect (change (Action::streamOnWithEffects) == Kind::failed && registry.content() == heldWithoutProtection);
        refuse = false;
        expect (change (Action::streamOnWithEffects) == Kind::done && protection() == DWORD { 1 });
        expect (registry.number (fx, off) == DWORD { 0 } && registry.content() == installed);
        expect (change (Action::streamOff) == Kind::done && registry.content() == disabled);
    }

    void verifySharedProtection()
    {
        using S = CaptureSetup::StreamState;
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        registry.places.setEndpointEnabled = [] (const juce::String&, bool) { return true; };
        registry.setNumber ("Audio", "DisableProtectedAudioDG", 0);
        const auto fx = registry.effects (speakers);
        registry.setList (fx, juce::String (effectName) + "13", foreign);
        registry.setList (fx, juce::String (modesName) + "5", defaultMode);
        const CaptureSetup setup (registry.places, dll ("shared"));
        const auto slot = juce::String (effectName) + "13";
        const auto change = [&] (Action action) { return setup.changeTask (juce::StringArray (speakers), action)().kind; };
        const auto protection = [&] { return registry.number ("Audio", "DisableProtectedAudioDG"); };

        beginTest ("APO and SFX share Protected Audio and restore the original value after the last effect");
        const auto before = registry.content();
        expect (setup.change (firstMicrophone, true).kind == Kind::done && protection() == DWORD { 1 });
        expect (change (Action::streamOn) == Kind::done && protection() == DWORD { 1 });
        expect (setup.change (firstMicrophone, false).kind == Kind::done);
        expect (protection() == DWORD { 1 }, "SFX still needs protected audio off");
        expect (setup.streamState (speakers) == S::installed && registry.text (fx, slot) == foreign);
        expect (change (Action::streamOff) == Kind::done && protection() == DWORD { 0 });
        expect (registry.content() == before);

        beginTest ("Protected Audio stays off while APO remains and is restored after SFX is disconnected first");
        expect (change (Action::streamOn) == Kind::done && protection() == DWORD { 1 });
        expect (setup.change (firstMicrophone, true).kind == Kind::done && protection() == DWORD { 1 });
        expect (change (Action::streamOff) == Kind::done);
        expect (protection() == DWORD { 1 }, "APO still needs protected audio off");
        expect (setup.state (firstMicrophone).installed);
        expect (setup.change (firstMicrophone, false).kind == Kind::done && protection() == DWORD { 0 });
        expect (registry.content() == before);
    }

    void verifyProtectedAudio()
    {
        beginTest ("Protected Audio is turned off while the effect is in use and the old value comes back");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const CaptureSetup setup (registry.places, dll ("one"));
        registry.setNumber ("Audio", "DisableProtectedAudioDG", 0);
        const auto before = registry.content();
        const auto initial = setup.state (firstMicrophone);
        expect (! initial.enabled && ! initial.outdated && initial.obstacle == Obstacle::none);

        expect (setup.change (firstMicrophone, true).kind == Kind::done);
        expect (registry.number ("Audio", "DisableProtectedAudioDG") == DWORD { 1 });
        expect (setup.state (firstMicrophone).installed && ! setup.state (firstMicrophone).outdated);
        expectEquals (static_cast<int> (setup.enabled().size()), 1);
        expect (setup.change (secondMicrophone, true).kind == Kind::done);
        expect (setup.change (firstMicrophone, false).kind == Kind::done);
        expect (registry.number ("Audio", "DisableProtectedAudioDG") == DWORD { 1 }, "the second microphone still needs it");
        expect (setup.change (secondMicrophone, false).kind == Kind::done);
        expect (registry.content() == before);

        beginTest ("An absent protection value is restored as absent");
        registry.removeValue ("Audio", "DisableProtectedAudioDG");
        const auto missing = registry.content();
        expect (! registry.number ("Audio", "DisableProtectedAudioDG").has_value());
        expect (setup.change (firstMicrophone, true).kind == Kind::done);
        expect (registry.number ("Audio", "DisableProtectedAudioDG") == DWORD { 1 });
        expect (setup.change (firstMicrophone, false).kind == Kind::done);
        expect (registry.content() == missing);
        expect (! registry.number ("Audio", "DisableProtectedAudioDG").has_value());

        beginTest ("An already disabled protection is left alone");
        registry.setNumber ("Audio", "DisableProtectedAudioDG", 1);
        const auto already = registry.content();
        expect (setup.change (firstMicrophone, true).kind == Kind::done);
        expect (! setup.state (firstMicrophone).outdated);
        expect (setup.change (firstMicrophone, false).kind == Kind::done);
        expect (registry.content() == already);

        beginTest ("Protection reset by another program needs a repair, and its later change is kept");
        expect (setup.change (firstMicrophone, true).kind == Kind::done);
        registry.setNumber ("Audio", "DisableProtectedAudioDG", 0);
        const auto reset = setup.state (firstMicrophone);
        expect (reset.installed && reset.outdated && reset.obstacle == Obstacle::none);
        expect (setup.change (firstMicrophone, true).kind == Kind::done);
        expect (registry.number ("Audio", "DisableProtectedAudioDG") == DWORD { 1 });
        expect (! setup.state (firstMicrophone).outdated);
        registry.setNumber ("Audio", "DisableProtectedAudioDG", 2);
        expect (setup.change (firstMicrophone, false).kind == Kind::done);
        expect (registry.number ("Audio", "DisableProtectedAudioDG") == DWORD { 2 }, "a change by someone else stays");
        expect (! registry.places.folder.exists());

        beginTest ("A missing audio settings key fails cleanly");
        TestRegistry other (folder.path.getChildFile ("Other"));
        const CaptureSetup failing (other.places, dll ("one"));
        other.remove ("Audio");
        const auto withoutAudio = other.content();
        const auto outcome = failing.change (firstMicrophone, true);
        expect (outcome.kind == Kind::failed && outcome.code == ERROR_FILE_NOT_FOUND);
        expect (other.content() == withoutAudio && ! other.places.folder.exists());
    }

    void verifyForeignEffects()
    {
        beginTest ("An effect of the old kind keeps working next to ours");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const CaptureSetup setup (registry.places, dll ("one"));
        const auto effects = registry.effects (firstMicrophone);
        const auto slot = [&] (int number) { return registry.text (effects, effectName + juce::String (number)); };
        registry.setText (effects, juce::String (effectName) + "1", foreign);
        const auto before = registry.content();
        expect (setup.change (firstMicrophone, true).kind == Kind::done);
        expect (slot (1) == foreign && slot (5) == foreign && slot (7).startsWith (ours));
        expectEquals (registry.text (effects, juce::String (modesName) + "5"), juce::String (defaultMode));
        expect (setup.change (firstMicrophone, false).kind == Kind::done && registry.content() == before);

        beginTest ("What others have changed meanwhile is left alone");
        expect (setup.change (firstMicrophone, true).kind == Kind::done);
        registry.setText (effects, juce::String (effectName) + "7", foreign);
        expect (! setup.state (firstMicrophone).installed);
        expect (setup.change (firstMicrophone, false).kind == Kind::done);
        expect (slot (7) == foreign && slot (5).isEmpty() && slot (1) == foreign);

        beginTest ("An occupied place is not taken");
        for (const auto* number : { "7", "13", "15" })
        {
            TestRegistry occupied (folder.path.getChildFile ("Other"));
            const CaptureSetup other (occupied.places, dll ("one"));
            occupied.setText (juce::String ("Classes\\AudioEngine\\AudioProcessingObjects\\") + foreign, "FriendlyName", "Driver EQ");
            occupied.setText (occupied.effects (firstMicrophone), effectName + juce::String (number), foreign);
            expectEquals (other.state (firstMicrophone).conflictingEffects, juce::String ("Driver EQ"));
            expect (other.changeTask ({ firstMicrophone }, Action::replaceEqualizer)().kind == Kind::blocked);
            const auto untouched = occupied.content();
            const auto outcome = other.change (firstMicrophone, true);
            expect (outcome.kind == Kind::blocked && static_cast<Obstacle> (outcome.code) == Obstacle::occupied);
            expect (occupied.content() == untouched && ! occupied.places.folder.exists() && occupied.restarts == 0);
        }
    }

    void verifyCompositeOutput()
    {
        beginTest ("Share a driver EFX list and enable enhancements only with confirmation");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const auto fx = registry.effects (speakers);
        const auto slot = juce::String (effectName) + "15";
        const auto modes = juce::String (modesName) + "7";
        const auto off = "{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5";
        registry.setNumber ("Audio", "DisableProtectedAudioDG", 0);
        registry.setNumber (fx, off, 1);
        for (int i = 0; i < 3; ++i)
        {
            registry.setList (fx, effectName + juce::String (13 + i), foreign);
            registry.setList (fx, modesName + juce::String (5 + i), defaultMode);
        }
        bool refuse = false;
        registry.places.setEndpointEnabled = [&] (const auto& id, bool enabled) { return id == speakers && (enabled || ! refuse); };
        juce::uint32 probe = 0;
        registry.places.checkStream = [&] (const auto&) { return probe; };
        const CaptureSetup setup (registry.places, dll ("one"));
        const auto change = [&] (Action action) { return setup.changeTask ({ speakers }, action)().kind; };
        const auto before = registry.content();
        expect (setup.state (speakers).joinOutput == Action::joinOutputWithEffects);
        expect (change (Action::install) == Kind::blocked && change (Action::joinOutput) == Kind::blocked && registry.content() == before);
        refuse = true;
        expect (change (Action::joinOutputWithEffects) == Kind::failed && registry.content() == before);
        refuse = false;
        probe = CaptureSetup::graphFailure;
        expect (change (Action::joinOutputWithEffects) == Kind::failed && registry.content() == before);
        expect (setup.change (firstMicrophone, true).kind == Kind::done);
        registry.setNumber ("Audio", "DisableProtectedAudioDG", 0);
        const auto withMic = registry.content();
        expect (change (Action::joinOutputWithEffects) == Kind::failed && registry.content() == withMic);
        expect (setup.change (firstMicrophone, false).kind == Kind::done && registry.content() == before);
        probe = 0;
        {
            test::Studio devices (firstMicrophone, speakers);
            AppController controller ({ { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"), juce::File (TEST_APP_PATH),
                                        60.0, registry.places, "Local\\VstcTest-" + juce::Uuid().toString() + "-", &devices });
            controller.launch();
            auto& routes = controller.directRoutes();
            const auto& route = routes.add (EndpointDirection::render, { speakers, devices.phones.name });
            DirectPage page (controller, routes);
            page.setSize (1000, 500);
            page.refresh (true);
            std::function<void()> accept;
            page.onQuestion = [&] (Text heading, const juce::String& text, Text confirmation, std::function<void()> action)
            {
                expect (heading == Text::joinOutput && confirmation == heading);
                expect (text.contains (devices.phones.name) && text.contains (tr (Text::joinEnableEffects)) && text.contains ("Protected Audio DG"));
                accept = std::move (action);
            };
            expectEquals (route.setupProblem(), tr (Text::joinOutputHint));
            auto* button = find (page, tr (Text::joinOutput));
            expect (button && button->isVisible() && button->isEnabled());
            if (button && button->onClick) button->onClick();
            expect (accept && registry.content() == before);
            if (accept) accept();
            expect (test::pumpUntil ([&] { return ! routes.isChangingSetup(); }, 5000));
            expect (route.setup().installed && registry.number (fx, off) == 0);
            page.refresh (true);
            expect (find (page, tr (Text::uninstallApo)) != nullptr);
            expect (change (Action::uninstall) == Kind::done && registry.content() == before);
        }
        expect (change (Action::joinOutputWithEffects) == Kind::done);
        const auto state = setup.state (speakers);
        expect (state.installed && ! state.outdated && ! state.joinOutput && state.obstacle == Obstacle::none);
        expect (registry.number (fx, off) == 0 && registry.text (fx, slot).startsWith (ours));
        expect (registry.text (juce::String ("Own\\") + speakers, "OriginalEndpointEffects") == foreign);
        const CaptureSetup updated (registry.places, dll ("two"));
        expect (updated.change (speakers, true).kind == Kind::done && ! updated.state (speakers).outdated);
        expect (updated.change (speakers, false).kind == Kind::done && registry.content() == before);

        beginTest ("SFX and EFX keep enhancements until the last disconnect, in either order");
        for (bool streamFirst : { false, true })
        {
            expect (change (streamFirst ? Action::streamOnWithEffects : Action::joinOutputWithEffects) == Kind::done);
            expect (change (streamFirst ? Action::joinOutput : Action::streamOn) == Kind::done);
            expect (change (streamFirst ? Action::streamOff : Action::uninstall) == Kind::done);
            expect (registry.number (fx, off) == 0 && registry.number ("Audio", "DisableProtectedAudioDG") == 1);
            expect (change (streamFirst ? Action::uninstall : Action::streamOff) == Kind::done && registry.content() == before);
        }

        beginTest ("Reject changed, ambiguous or malformed driver layouts");
        registry.setText (fx, slot, foreign);
        expect (! setup.state (speakers).joinOutput);
        registry.setList (fx, slot, foreign);
        registry.setText (fx, juce::String (effectName) + "7", foreign);
        expect (! setup.state (speakers).joinOutput);
        registry.removeValue (fx, juce::String (effectName) + "7");
        registry.setList (fx, modes, foreign);
        expect (! setup.state (speakers).joinOutput);
        registry.setList (fx, modes, defaultMode);
        registry.setNumber (fx, off, 0);
        const auto on = registry.content();
        expect (change (Action::joinOutputWithEffects) == Kind::blocked && registry.content() == on);
        expect (change (Action::joinOutput) == Kind::done);
        registry.setList (fx, slot, "{12222222-3333-4444-5555-666666666666}");
        expect (change (Action::uninstall) == Kind::done && registry.text (fx, slot).startsWith ("{12222222") && registry.number (fx, off) == 0);
    }

    void verifyEqualizerReplacement()
    {
        beginTest ("Manage APO confirms the device and preserves both Equalizer APO entries across updates");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const auto fx = registry.effects (speakers);
        const auto pre = juce::String (effectName) + "1", post = juce::String (effectName) + "2";
        const juce::String preId = "{eacd2258-fcac-4ff4-b36d-419e924a6d79}", postId = "{EC1CC9CE-FAED-4822-828A-82A81A6F018F}";
        const auto file = folder.path.getChildFile ("EqualizerAPO.dll");
        expect (juce::File (TEST_VST2_DIR).getChildFile ("TestGain.dll").copyFileTo (file));
        registry.setText (fx, pre, preId);
        registry.setText (fx, post, postId);
        for (const auto& id : { preId, postId })
            registry.setText ("Classes\\CLSID\\" + id + "\\InprocServer32", {}, file.getFullPathName());
        const auto before = registry.content();
        const CaptureSetup setup (registry.places, dll ("two"));
        const auto replace = setup.changeTask ({ speakers }, Action::replaceEqualizer);
        expect (setup.change (speakers, true).kind == Kind::blocked);
        expect (setup.changeTask ({ speakers, firstMicrophone }, Action::replaceEqualizer)().kind == Kind::failed);
        test::Studio devices (firstMicrophone, speakers);
        AppController controller ({ { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"), juce::File (TEST_APP_PATH),
                                    60.0, registry.places, "Local\\VstcTest-" + juce::Uuid().toString() + "-", &devices });
        controller.launch();
        auto& routes = controller.directRoutes();
        const auto& route = routes.add (EndpointDirection::render, { speakers, devices.phones.name });
        DirectPage page (controller, routes);
        page.setSize (1000, 500);
        page.refresh (true);
        std::function<void()> accept;
        page.onQuestion = [&] (Text heading, const juce::String& text, Text confirmation, std::function<void()> action)
        {
            expect (heading == Text::manageApo && confirmation == Text::replaceApo);
            expect (text.contains (devices.phones.name) && text.contains (file.getFullPathName()));
            accept = std::move (action);
        };
        expectEquals (route.setup().conflictingEffects, juce::String ("Equalizer APO"));
        expectEquals (route.setupProblem(), tr (Text::occupiedBy, { "Equalizer APO" }));
        auto* button = find (page, tr (Text::manageApo));
        expect (button && button->isVisible() && button->isEnabled());
        if (button && button->onClick)
            button->onClick();
        expect (accept && registry.content() == before && registry.restarts == 0);
        if (! accept)
            return;
        accept();
        expect (test::pumpUntil ([&] { return ! routes.isChangingSetup(); }, 5000));
        expect (route.setup().installed && registry.text (fx, pre).isEmpty() && registry.text (fx, post).isEmpty());
        expect (setup.change (speakers, true).kind == Kind::done);
        expect (setup.change (speakers, false).kind == Kind::done && registry.content() == before);

        beginTest ("A changed or mixed configuration cannot be replaced or overwritten on removal");
        registry.setText (fx, pre, foreign);
        expect (replace().kind == Kind::blocked);
        registry.setText (fx, pre, preId);
        registry.setText (fx, juce::String (effectName) + "5", foreign);
        expect (replace().kind == Kind::blocked);
        registry.removeValue (fx, juce::String (effectName) + "5");
        expect (registry.content() == before && replace().kind == Kind::done);
        registry.setText (fx, post, foreign);
        expect (setup.change (speakers, false).kind == Kind::done);
        expect (registry.text (fx, pre).isEmpty() && registry.text (fx, post) == foreign);

        beginTest ("Uninstall does not reconnect a removed Equalizer APO DLL");
        registry.setText (fx, pre, preId);
        registry.setText (fx, post, postId);
        expect (replace().kind == Kind::done);
        expect (file.deleteFile());
        expect (setup.change (speakers, false).kind == Kind::done);
        expect (registry.text (fx, pre).isEmpty() && registry.text (fx, post).isEmpty());
    }

    void verifyUpdates()
    {
        beginTest ("Another version of the effect replaces the old one");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const auto before = registry.content();
        const CaptureSetup previous (registry.places, dll ("one")), next (registry.places, dll ("two"));
        expect (previous.change (firstMicrophone, true).kind == Kind::done && previous.change (secondMicrophone, true).kind == Kind::done);
        const auto classOf = [&] (const char* id) { return registry.text (registry.effects (id), juce::String (effectName) + "7"); };
        const auto oldClass = classOf (firstMicrophone);
        const auto server = "Classes\\CLSID\\" + oldClass + "\\InprocServer32";
        const auto effect = "Classes\\AudioEngine\\AudioProcessingObjects\\" + oldClass;
        const auto path = registry.text (server, {});
        expect (next.state (firstMicrophone).installed && next.state (firstMicrophone).outdated);
        expect (next.change (firstMicrophone, true).kind == Kind::done && ! next.state (firstMicrophone).outdated);
        expect (classOf (firstMicrophone) != oldClass, "Windows would keep using the old file");
        expect (classOf (secondMicrophone) == oldClass && next.state (secondMicrophone).outdated && ! previous.state (secondMicrophone).outdated);
        {
            const apo::Handle locked (CreateFileW (path.toWideCharPointer(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
            expect (locked.get() != INVALID_HANDLE_VALUE);
            expect (next.change (secondMicrophone, true).kind == Kind::done);
            expect (registry.text (server, {}) == path && registry.text (effect, "FriendlyName").isNotEmpty(),
                    "Keep both registrations while Windows still holds the old DLL");
            expect (juce::File (path).loadFileAsString() == "one");
        }
        expect (next.change (secondMicrophone, true).kind == Kind::done);
        expect (registry.text (server, {}).isEmpty() && registry.text (effect, "FriendlyName").isEmpty());
        expectEquals (registry.places.folder.getNumberOfChildFiles (juce::File::findFiles), 1);
        expect (next.change (secondMicrophone, false).kind == Kind::done);
        registry.setText (juce::String ("Own\\") + firstMicrophone, "User", "S-1-5-18");
        expect (next.state (firstMicrophone).outdated, "enabled for another user");
        expect (next.change (firstMicrophone, false).kind == Kind::done && registry.content() == before);
    }

    void verifyRefusals()
    {
        beginTest ("Nothing is changed where the effect could not work");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const CaptureSetup setup (registry.places, dll ("one"));
        const auto refuses = [&] (const juce::String& id, Obstacle obstacle)
        {
            const auto untouched = registry.content();
            const auto outcome = setup.change (id, true);
            expect (setup.state (id).obstacle == obstacle);
            expect (outcome.kind == Kind::blocked || outcome.kind == Kind::failed);
            expect (registry.content() == untouched && ! registry.places.folder.exists());
        };

        for (const auto* id : { "", "{0.0.1.00000000}.", "{0.0.1.00000000}...\\..\\Audio", "{0.0.0.00000000}.{11111111-2222-3333-4444-555555555555}",
                                "{0.0.1.00000000}.{11111111-2222-3333-4444-555555555555}\\FxProperties", "{0.0.1.00000000}.{00000000-0000-0000-0000-000000000000}" })
            refuses (id, Obstacle::unknownDevice);
        registry.setNumber (registry.effects (firstMicrophone), "{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5", 1);
        refuses (firstMicrophone, Obstacle::effectsOff);
        registry.setText (registry.effects (speakers), juce::String (effectName) + "2", foreign);
        refuses (speakers, Obstacle::occupied);
        expect (CaptureSetup ({}, {}).state (firstMicrophone).obstacle == Obstacle::unknownDevice);
        expect (CaptureSetup ({}, {}).change (firstMicrophone, true).kind == Kind::failed);

        for (const auto kind : { Kind::done, Kind::reconnect, Kind::cancelled, Kind::blocked, Kind::failed })
        {
            const auto passedOn = CaptureSetup::Outcome::fromExitCode (static_cast<juce::uint32> (CaptureSetup::Outcome { kind, 1223 }.toExitCode()));
            expect (passedOn.kind == kind && passedOn.code == 1223);
        }
    }

    void verifyLostNotes()
    {
        beginTest ("The effect can be taken out without our notes, and other microphones keep theirs");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const CaptureSetup setup (registry.places, dll ("one"));
        const auto classOf = [&] (const char* id) { return registry.text (registry.effects (id), juce::String (effectName) + "7"); };
        expect (setup.change (firstMicrophone, true).kind == Kind::done && setup.change (secondMicrophone, true).kind == Kind::done);
        registry.remove (juce::String ("Own\\") + firstMicrophone);
        expect (setup.change (secondMicrophone, false).kind == Kind::done);
        expect (registry.text ("Classes\\CLSID\\" + classOf (firstMicrophone) + "\\InprocServer32", {}).isNotEmpty(), "the first one still needs it");
        expect (setup.change (firstMicrophone, false).kind == Kind::done && classOf (firstMicrophone).isEmpty());
        expect (! registry.places.folder.exists());

        beginTest ("Capture and render devices share the DLL but have separate settings even with the same GUID");
        expect (setup.change (speakers, true).kind == Kind::done);
        expect (setup.state (speakers).installed && ! setup.state (secondMicrophone).enabled);
        expect (setup.change (secondMicrophone, true).kind == Kind::done && setup.enabled().size() == 2);
        expect (setup.change (secondMicrophone, false).kind == Kind::done);
        expect (setup.state (speakers).installed && ! setup.state (speakers).outdated);
        expect (setup.change (speakers, false).kind == Kind::done && ! registry.places.folder.exists());

        beginTest ("The notes stay when Windows refuses the change, so that it can be repeated");
        expect (setup.change (firstMicrophone, true).kind == Kind::done);
        expect (setup.change (secondMicrophone, true).kind == Kind::done);
        const auto server = "Classes\\CLSID\\" + classOf (firstMicrophone) + "\\InprocServer32";
        registry.setRights (registry.effects (firstMicrophone), L"D:P(D;;0x1;;;WD)(A;;KA;;;OW)");
        expect (classOf (firstMicrophone).isEmpty());
        expect (setup.change (secondMicrophone, false).kind == Kind::done);
        expect (registry.text (server, {}).isNotEmpty(), "incomplete enumeration must preserve the registration");
        registry.setRights (registry.effects (firstMicrophone), L"D:P(D;;KA;;;WD)");
        expect (setup.change (firstMicrophone, false).kind == Kind::failed);
        registry.setRights (registry.effects (firstMicrophone), L"D:P(A;;KA;;;WD)");
        expect (setup.state (firstMicrophone).installed);
        expect (setup.change (firstMicrophone, false).kind == Kind::done && ! setup.state (firstMicrophone).installed);
    }

    void verifyRecovery()
    {
        beginTest ("An enabled microphone without a saved chain is shown and processed");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const auto prefix = "Local\\VstcTest-" + juce::Uuid().toString() + "-";
        const CaptureSetup setup (registry.places);
        registry.setText (TestRegistry::device (firstMicrophone) + "\\Properties", "{b3f8fa53-0004-438e-9003-51a46e139bfc},6", "Test Microphone");
        expect (setup.change (firstMicrophone, true).kind == Kind::done);
        AppController controller ({ { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"), juce::File (TEST_APP_PATH),
                                     60.0, registry.places, prefix });
        controller.launch();
        auto& routes = controller.directRoutes();
        expect (routes.all().size() == 1 && routes.all().front()->device().id == firstMicrophone && routes.all().front()->chain().size() == 0);
        constexpr auto pageId = AppController::Page::direct;
        expect (controller.notice (pageId).has_value() && ! controller.notice(), "only the APO page reports the recovered microphone");
        if (routes.all().empty())
            return;
        const auto& route = *routes.all().front();
        expectEquals (route.device().label, juce::String ("Test Microphone"));
        Stream stream (prefix, firstMicrophone);
        expect (test::pumpUntil ([&] { return stream.send (0.25f) == 0.25f && route.status() == Status::running; }, 5000));

        beginTest ("The user hears about a microphone whose settings Windows has reset");
        stream.session.close();
        expect (test::pumpUntil ([&] { return route.link() == CaptureHost::Link::waiting; }, 5000));
        controller.dismissNotice (pageId);
        registry.remove (registry.effects (firstMicrophone));
        routes.refresh();
        expect (controller.notice (pageId) && controller.notice (pageId)->isError);
        controller.dismissNotice (pageId);
        routes.refresh();
        expect (! controller.notice (pageId), "once is enough");
        routes.remove (route);
        expectEquals (routes.all().size(), size_t { 1 }, "it has not been disabled");

        beginTest ("One action repairs all microphones, another takes the effect out of all");
        DirectPage page (controller, routes);
        page.setSize (1000, 500);
        page.refresh (true);
        expect (find (page, tr (Text::captureRestore)) != nullptr);
        expect (setup.change (secondMicrophone, true).kind == Kind::done);
        registry.setText (juce::String ("Own\\") + secondMicrophone, "User", "S-1-5-18"); // of another user, so without a chain here
        routes.repair();
        expect (routes.isChangingSetup());
        const auto isDone = [&] { return ! routes.isChangingSetup(); };
        expect (test::pumpUntil (isDone, 5000));
        expect (route.setup().installed && ! route.needsRepair());
        expect (! controller.notice (pageId));
        registry.setText (registry.effects (firstMicrophone), effectName + juce::String ("7"), "{564DCB87-CD1F-4AC3-A040-000000000001}"); // another build
        routes.refresh();
        page.refresh();
        expect (controller.notice (pageId) && find (page, tr (Text::captureRepair)) != nullptr, "the page shows the notice too");
        controller.runNoticeAction (pageId);
        expect (test::pumpUntil (isDone, 5000));
        expect (! route.needsRepair() && ! controller.notice (pageId));

        expectEquals (routes.namesEnabled().size(), 2);
        MainView view (controller);
        view.setSize (1180, 698);
        const auto press = [&] (Text text)
        {
            auto* button = find (view, tr (text));
            expect (button != nullptr && button->isVisible() && button->isEnabled(), tr (text));
            if (button != nullptr && button->onClick)
                button->onClick();
            test::pumpMessages (100);
        };
        press (Text::settings);
        press (Text::uninstallApoAll);
        expectEquals (routes.namesEnabled().size(), 2, "nothing happens before the answer");
        press (Text::uninstallApo);
        expect (test::pumpUntil (isDone, 5000));
        expect (routes.namesEnabled().isEmpty() && ! registry.places.folder.exists() && ! route.isEnabled());
        expectEquals (routes.all().size(), size_t { 1 }, "the chain stays");
        expect (route.link() == CaptureHost::Link::off);

        beginTest ("One refused microphone does not hold up the others; an absent one is not restarted");
        registry.setText (registry.effects (firstMicrophone), effectName + juce::String ("7"), foreign);
        registry.setNumber (TestRegistry::device (secondMicrophone), "DeviceState", 0x10000004);
        const auto restarts = registry.restarts;
        const auto outcome = setup.changeTask ({ firstMicrophone, secondMicrophone }, Action::install)();
        expect (outcome.kind == Kind::blocked && setup.state (secondMicrophone).installed && ! setup.state (firstMicrophone).enabled);
        expectEquals (registry.restarts, restarts);
        expect (setup.change (secondMicrophone, false).kind == Kind::done);
    }

    void verifyMove()
    {
        beginTest ("Moving an APO commits both endpoint assignments together or neither");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const CaptureSetup setup (registry.places, dll ("one"));
        const auto before = registry.content();
        const auto move = setup.changeTask ({ firstMicrophone, secondMicrophone }, Action::move);
        expect (setup.change (firstMicrophone, true).kind == Kind::done);
        expect (setup.changeTask ({ firstMicrophone }, Action::move)().kind == Kind::failed);
        expect (setup.changeTask ({ firstMicrophone, speakers }, Action::move)().kind == Kind::failed);
        expect (setup.changeTask ({ firstMicrophone, firstMicrophone }, Action::move)().kind == Kind::failed);
        const auto destination = registry.effects (secondMicrophone);
        registry.setText (destination, juce::String (effectName) + "7", foreign);
        const auto occupied = registry.content();
        expect (move().kind == Kind::blocked && registry.content() == occupied);
        registry.remove (destination);
        const auto installed = registry.content();
        const auto source = registry.effects (firstMicrophone);
        registry.setRights (source, L"D:P(D;;0x2;;;WD)(A;;KA;;;OW)");
        const auto denied = move();
        registry.setRights (source, L"D:P(A;;KA;;;WD)");
        expect (denied.kind == Kind::failed && denied.code == ERROR_ACCESS_DENIED, juce::String (denied.code));
        expect (registry.content() == installed && registry.restarts == 1, "rollback after the destination was written");
        const auto result = move();
        expect (result.kind == Kind::done, juce::String (result.code));
        expect (! setup.state (firstMicrophone).enabled && setup.state (secondMicrophone).installed && registry.restarts == 3);
        expect (setup.change (secondMicrophone, false).kind == Kind::done && registry.content() == before);
    }

    void verifyStreamStartup()
    {
        beginTest ("Playback and unmuted capture pass through while the message thread is loading plugins");
        struct Gain final : PlainEffect
        {
            using PlainEffect::processBlock;
            void processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer&) override { audio.applyGain (2.0f); }
        } gain;
        const auto prefix = "Local\\VstcTest-" + juce::Uuid().toString() + "-";
        Stream music (prefix, speakers), voice (prefix, firstMicrophone), mutedVoice (prefix, secondMicrophone);
        CaptureHost output (prefix), input (prefix), mutedInput (prefix);
        if (! music.bridge || ! voice.bridge || ! mutedVoice.bridge)
            return expect (false);
        output.setHeld (true);
        input.setHeld (true);
        expect (input.editChain ([&] (EffectChain& chain) { chain.setEffects ({ &gain }); }));
        mutedInput.setHeld (true);
        mutedInput.setMuted (true);
        output.start (speakers);
        input.start (firstMicrophone);
        mutedInput.start (secondMicrophone);
        // Do not pump messages: the hosts cannot prepare their chains yet.
        bool heardMusic = false, heardVoice = false;
        const auto deadline = juce::Time::getMillisecondCounter() + 1500;
        while (juce::Time::getMillisecondCounter() < deadline && ! (heardMusic && heardVoice && mutedVoice.session.exchange()->muted))
        {
            heardMusic = music.send (0.25f) == 0.25f;
            heardVoice = voice.send (0.25f) == 0.25f;
            expect (mutedVoice.send (0.25f) == 0.0f);
            juce::Thread::sleep (10);
        }
        expect (heardMusic && output.link() == CaptureHost::Link::connected && output.processedPackets() == 0);
        expect (heardVoice && input.link() == CaptureHost::Link::connected && input.processedPackets() == 0);
        expect (mutedVoice.session.exchange()->muted && mutedVoice.isSilentFor (1.2));
        output.setHeld (false);
        expect (test::pumpUntil ([&] { return music.send (0.25f) == 0.25f && output.processedPackets() > 2; }, 2000));
        expect (voice.gives (0.25f) && input.processedPackets() == 0 && input.packetFrames() == 0);
        // A late reply also sounds silent. Consume the actual mute ramp before testing sustained silence.
        const auto answered = [&] { return voice.session.exchange()->state.load() == apo::Exchange::State::output; };
        expect (test::pumpUntil (answered, 2000));
        input.setMuted (true);
        voice.send (0.25f);
        expect (test::pumpUntil (answered, 2000) && voice.session.exchange()->muted);
        expect (voice.send (0.25f) == 0.0f && voice.isSilentFor (1.2), "capture stays silent after the mute ramp");
        input.setMuted (false);
        expect (voice.gives (0.25f));
        // Wait for each reply so a late test callback cannot skip the one crossfade packet.
        expect (test::pumpUntil (answered, 2000));
        input.setHeld (false);
        voice.send (0.25f);
        expect (test::pumpUntil (answered, 2000));
        expect (voice.send (0.25f) == 0.5f, "the first processed packet reaches full gain");
        expectWithinAbsoluteError (voice.samples.front(), 0.25f, 0.002f);
        expectWithinAbsoluteError (voice.samples[119], 0.375f, 0.0001f);
        expect (voice.gives (0.5f) && input.processedPackets() > 0);
        mutedInput.setHeld (false);
        expect (test::pumpUntil ([&] { return mutedVoice.send (0.25f) == 0.0f && mutedInput.processedPackets() > 2; }, 2000));
        expect (mutedVoice.isSilentFor (1.2));

        beginTest ("Replacing an already running chain does not expose the dry microphone");
        input.setHeld (true);
        // Drain the previous chain's reply. An accelerated burst with no replies
        // would test the one-second host-loss fallback instead of a live edit.
        expect (test::pumpUntil (answered, 2000));
        voice.send (0.25f);
        for (int i = 0; i < 120; ++i)
        {
            if (! test::pumpUntil (answered, 2000))
                return expect (false, "The host stopped answering during the edit");
            voice.send (0.25f);
            expect (std::ranges::all_of (voice.samples, [] (float sample) { return sample == 0.0f; }),
                    "Every sample must stay silent during the edit");
        }
    }

    void verifyEndpointRestart()
    {
        beginTest ("The notice restarts only the original output, even after selecting another device");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        registry.canRestart = false;
        juce::StringArray switched;
        auto busy = true;
        registry.places.setEndpointEnabled = [&] (const juce::String& id, bool enabled)
        {
            switched.add (id + (enabled ? ":on" : ":off"));
            if (enabled && std::exchange (busy, false))
                return false;
            registry.setNumber (TestRegistry::device (id), "DeviceState", enabled ? 1 : 2);
            return true;
        };
        AppController controller ({ { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"), juce::File (TEST_APP_PATH),
                                    60.0, registry.places, "Local\\VstcTest-" + juce::Uuid().toString() + "-" });
        controller.launch();
        auto& routes = controller.directRoutes();
        const auto& output = routes.add (EndpointDirection::render, { speakers, "Games" });
        constexpr auto pageId = AppController::Page::direct;
        const auto done = [&] { return ! routes.isChangingSetup(); };
        routes.changeDevice (output, Action::install);
        expect (test::pumpUntil (done, 5000) && output.isEnabled());
        const auto label = tr (Text::output) + " · Games";
        expect (controller.notice (pageId) && controller.notice (pageId)->text.contains (label) && ! controller.notice());
        expect (switched.isEmpty() && registry.restarts == 1);
        const auto before = registry.content();
        const auto& input = routes.add (EndpointDirection::capture, { secondMicrophone, "Games" }); // same name and GUID, other direction
        expect (routes.move (1, 0));
        DirectPage page (controller, routes);
        page.setSize (1000, 500);
        page.refresh (true);
        expect (page.selectedRoute() == &input);
        auto* button = find (page, tr (Text::restartDevice));
        expect (button && button->isVisible() && button->isEnabled());
        if (button == nullptr)
            return;
        button->onClick();
        expect (routes.isChangingSetup() && ! controller.notice (pageId));
        expect (test::pumpUntil (done, 5000));
        const juce::String id (speakers);
        expect (switched == juce::StringArray { id + ":off", id + ":on", id + ":on" });
        expect (output.isEnabled() && registry.content() == before && registry.restarts == 1 && ! controller.notice (pageId));

        beginTest ("A device disabled since the notice stays off; restarting a batch is rejected");
        routes.changeDevice (output, Action::uninstall);
        expect (test::pumpUntil (done, 5000) && ! output.isEnabled());
        registry.setNumber (TestRegistry::device (speakers), "DeviceState", 2);
        controller.runNoticeAction (pageId);
        expect (test::pumpUntil (done, 5000));
        expect (controller.notice (pageId) && controller.notice (pageId)->isError && controller.notice (pageId)->text == tr (Text::restartFailed, { label }));
        const CaptureSetup setup (registry.places);
        expect (setup.changeTask ({ firstMicrophone, secondMicrophone }, Action::restartEndpoint)().kind == Kind::failed);
        expect (setup.changeTask ({ "invalid" }, Action::restartEndpoint)().kind == Kind::failed);
        expect (switched.size() == 3 && registry.restarts == 2);
    }

    void verifyAudioRecovery()
    {
        beginTest ("Repeated WASAPI failure requires confirmation and a fresh failure in the helper");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        constexpr auto pageId = AppController::Page::direct;
        constexpr auto recover = AppController::NoticeAction::recoverAudio;
        std::atomic<juce::uint32> failure { CaptureSetup::graphFailure };
        std::atomic<int> probes {}, restarts {};
        registry.places.checkStream = [&] (const juce::String& id)
        {
            ++probes;
            return id == speakers ? failure.load() : 0u;
        };
        registry.places.restartAudio = [&]
        {
            ++restarts;
            failure = 0;
            return 0u;
        };
        AppController controller ({ { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"), juce::File (TEST_APP_PATH),
                                    60.0, registry.places, "Local\\VstcTest-" + juce::Uuid().toString() + "-" });
        controller.launch();
        auto& routes = controller.directRoutes();
        const auto& output = routes.add (EndpointDirection::render, { speakers, "Discord" });
        const auto done = [&] { return routes.canCheckAudio(); };
        routes.changeDevice (output, Action::install);
        expect (test::pumpUntil (done, 5000) && output.isEnabled());
        const auto& notice = controller.notice (pageId);
        expect (notice && notice->action == recover && notice->text.contains ("Discord") && notice->text.contains ("0x887C003A"));
        expect (probes == 2 && restarts == 0 && ! controller.notice());
        const auto before = registry.content();
        DirectPage page (controller, routes);
        std::function<void()> confirm;
        page.onQuestion = [&] (Text heading, const juce::String& question, Text, std::function<void()> accept)
        {
            expect (heading == Text::recoverAudio && question.contains ("Windows Audio"));
            confirm = std::move (accept);
        };
        page.setSize (1000, 500);
        page.refresh (true);
        auto* button = find (page, tr (Text::recoverAudio));
        expect (button != nullptr);
        if (! button)
            return;
        button->onClick();
        expect (confirm && restarts == 0 && ! routes.isChangingSetup());
        if (! confirm)
            return;
        controller.dismissNotice (pageId);
        confirm();
        expect (! routes.isChangingSetup() && restarts == 0);

        routes.checkAudio (true);
        expect (test::pumpUntil (done, 5000) && notice && notice->action == recover);
        button->onClick();
        failure = 0; // the device recovered while the question was open
        confirm();
        expect (test::pumpUntil (done, 5000) && restarts == 0 && ! notice);

        failure = 0x8889000a; // exclusive use is not a broken graph
        routes.checkAudio (true);
        expect (test::pumpUntil (done, 5000) && notice && notice->action != recover && notice->text.contains ("0x8889000A"));
        failure = CaptureSetup::graphFailure;
        routes.checkAudio (true);
        expect (test::pumpUntil (done, 5000) && notice && notice->action == recover);
        button->onClick();
        confirm();
        expect (test::pumpUntil (done, 5000) && restarts == 1 && notice && ! notice->isError && notice->action != recover);
        expect (registry.content() == before && registry.restarts == 1);
        const CaptureSetup setup (registry.places);
        expect (setup.changeTask ({ speakers, firstMicrophone }, Action::restartAudio)().kind == Kind::failed);
        expect (setup.changeTask ({ firstMicrophone }, Action::restartAudio)().kind == Kind::failed);
        expect (restarts == 1);
    }

    void verifyExitDuringSetup()
    {
        beginTest ("The program can end while Windows still asks for administrator rights");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        juce::WaitableEvent started, answer, finished;
        registry.places.restartDevice = [&] (const juce::String&)
        {
            started.signal();
            answer.wait (20000);
            finished.signal();
            return true;
        };
        auto controller = std::make_unique<AppController> (AppController::Options { { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"),
                                                                                    juce::File (TEST_APP_PATH), 60.0, registry.places, "Local\\VstcTest-" + juce::Uuid().toString() + "-" });
        controller->launch();
        auto& routes = controller->directRoutes();
        routes.changeDevice (routes.add (EndpointDirection::capture, { firstMicrophone, "Test" }), Action::install);
        expect (started.wait (5000) && routes.isChangingSetup());
        std::thread late ([&] { juce::Thread::sleep (4000); answer.signal(); });
        const auto before = juce::Time::getMillisecondCounter();
        controller.reset();
        expect (juce::Time::getMillisecondCounter() - before < 2000);
        late.join();
        expect (finished.wait (5000));
        juce::Thread::sleep (300); // the setup itself ends without the program
    }

    void verifyPage()
    {
        beginTest ("The page asks before it changes a device and always offers the way back");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const CaptureSetup setup (registry.places, dll ("one"));
        AppController controller ({ { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"), juce::File (TEST_APP_PATH) });
        DirectRoutes routes (controller, registry.places, "Local\\VstcTest-" + juce::Uuid().toString() + "-");
        routes.open (false);
        expect (setup.change (firstMicrophone, true).kind == Kind::done); // in an earlier run
        const auto& route = routes.add (EndpointDirection::capture, { firstMicrophone, "Test microphone" });

        Text question {};
        std::function<void()> accept;
        DirectPage page (controller, routes);
        routes.onChange = [&page] { page.refresh(); };
        page.onQuestion = [&] (Text heading, const juce::String& text, Text confirmation, std::function<void()> action)
        {
            question = heading;
            expect (confirmation == heading);
            expect (text.contains ("Test microphone"));
            accept = std::move (action);
        };
        page.setSize (1000, 500);
        page.refresh (true);
        auto* toggle = find (page, tr (Text::stop));
        auto* mute = find (page, tr (Text::mute));
        expect (toggle && mute && toggle->isEnabled() && toggle->getRight() < mute->getX());
        if (toggle)
        {
            toggle->onClick();
            expect (routes.areEffectsStopped() && route.isEnabled() && ! accept);
            expectEquals (toggle->getButtonText(), tr (Text::start));
            toggle->onClick();
            expect (! routes.areEffectsStopped() && route.isEnabled() && ! accept);
            expectEquals (toggle->getButtonText(), tr (Text::stop));
        }
        auto* button = find (page, tr (Text::captureUpdate)); // the test DLL is not the one in this program
        expect (button != nullptr && route.setup().installed && route.setup().outdated);
        if (button == nullptr)
            return;

        button->onClick();
        expect (question == Text::captureUpdate && accept != nullptr && route.setup().installed, "nothing happens before the answer");
        setup.change (firstMicrophone, false);
        routes.refresh();
        expectEquals (button->getButtonText(), tr (Text::installApo));
        expect (! button->isEnabled(), "a device that is not there cannot be enabled");
    }

    static juce::TextButton* find (juce::Component& parent, const juce::String& text)
    {
        for (auto* child : parent.getChildren())
        {
            if (auto* button = dynamic_cast<juce::TextButton*> (child); button != nullptr && button->getButtonText() == text)
                return button;
            if (auto* inner = find (*child, text))
                return inner;
        }
        return nullptr;
    }

    void verifyIdleMeter()
    {
        beginTest ("Only a visible idle APO microphone needs a meter client");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        test::Studio devices (firstMicrophone, speakers);
        const auto prefix = "Local\\VstcMeter-" + juce::Uuid().toString() + "-";
        AppController::Options options { { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"),
                                         juce::File (TEST_APP_PATH), 60.0, registry.places, prefix, &devices };
        struct Meter final : WasapiStream::Client {};
        int opens = 0;
        options.openMeter = [&] (const juce::String& id)
        {
            expect (id == firstMicrophone);
            ++opens;
            return std::make_unique<Meter>();
        };
        AppController app (options);
        app.launch();
        auto& routes = app.directRoutes();
        auto& route = routes.add (EndpointDirection::capture, { firstMicrophone, "Test" });
        expect (CaptureSetup (registry.places).change (firstMicrophone, true).kind == Kind::done);
        routes.refresh();
        MainView view (app);
        view.setSize (MainView::minimumWidth, MainView::minimumHeight);
        view.showDirectPage (true);
        expectEquals (opens, 0);
        view.setShowing (true);
        view.refresh();
        expectEquals (opens, 1);
        view.setShowing (false);
        view.setShowing (true);
        expectEquals (opens, 2);
        view.showDirectPage (false);
        view.showPage (AppController::Page::voice);
        expectEquals (opens, 3);
        app.setMuted (true);
        view.refresh();
        view.showDirectPage (true);
        expectEquals (opens, 3);
        app.setMuted (false);
        view.refresh();
        expectEquals (opens, 4);
        view.setShowing (false);
        Stream stream (prefix, firstMicrophone);
        if (! stream.bridge)
            return expect (false);
        expect (stream.gives (0.25f));
        view.setShowing (true);
        expectEquals (opens, 4, "An existing recording application supplies packets");
        expect (test::pumpUntil ([&] { return opens == 5; }, 2000), "An idle graph can still be connected");
        expect (stream.gives (0.25f));
        routes.updateMeterInput (&route);
        routes.updateMeterInput (&route);
        expectEquals (opens, 5, "Own packets do not cycle the client");
    }

    void verifyProcessing()
    {
        beginTest ("An enabled microphone is processed without any window, before and after a restart");
        PluginHost host;
        juce::OwnedArray<juce::PluginDescription> found;
        host.describe (PluginHost::vst3FormatName, TEST_VST3_PATH, found);
        expect (! found.isEmpty());
        if (found.isEmpty())
            return;

        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const auto prefix = "Local\\VstcTest-" + juce::Uuid().toString() + "-";
        const AppController::Options options { { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"), juce::File (TEST_APP_PATH),
                                               60.0, registry.places, prefix };
        juce::String effect;
        {
            AppController controller (options);
            controller.launch();
            auto& routes = controller.directRoutes();
            auto& earlier = routes.add (EndpointDirection::capture);
            auto& route = routes.add (EndpointDirection::capture, { firstMicrophone, "Test" });
            route.addEffect (*found.getFirst(), 0);
            effect = route.chain()[0].record.id;
            test::pumpMessages (200);
            expect (route.link() == CaptureHost::Link::off && ! route.chain()[0].isLoaded(), "a chain that is not used costs nothing");

            CaptureSetup (registry.places, dll ("one")).change (firstMicrophone, true);
            routes.refresh();
            expect (route.setup().installed && route.link() == CaptureHost::Link::waiting);
            Stream stream (prefix, firstMicrophone);
            expect (stream.bridge != nullptr);
            if (stream.bridge == nullptr)
                return;
            expect (test::pumpUntil ([&] { return route.chain()[0].isLoaded(); }, 10000));
            if (! route.chain()[0].isLoaded())
                return;
            route.chain()[0].processor()->getParameters()[0]->setValueNotifyingHost (0.75f);
            const auto bypassedLevel = 0.25f;
            route.setBypassed (effect, true);
            expect (stream.gives (bypassedLevel));
            route.setBypassed (effect, false);
            expect (test::pumpUntil ([&] { return std::abs (stream.send (0.25f) - bypassedLevel) > 0.01f; }, 5000), "the effect is audible");
            processedLevel = settledLevel (stream);

            earlier.chooseDevice ({ firstMicrophone, "Test", EndpointDirection::capture });
            expect (! earlier.device().isSet() && route.isEnabled() && stream.gives (processedLevel));
            routes.remove (earlier);
            controller.dismissNotice (AppController::Page::direct);
            auto& other = routes.add (EndpointDirection::capture, { firstMicrophone, "Test" });
            expect (other.isDuplicate() && other.link() == CaptureHost::Link::off);
            expect (! routes.move (static_cast<int> (routes.all().size()) - 1, 0));
            expect (other.isDuplicate() && route.isEnabled() && stream.gives (processedLevel));
            other.chooseDevice ({ secondMicrophone, "Other", EndpointDirection::capture });
            expect (! other.isDuplicate() && other.device().id == secondMicrophone);
            routes.remove (other);
            auto& output = routes.add (EndpointDirection::render);
            output.addEffect (*found.getFirst(), 0);
            auto& linked = routes.linkDevice (output);
            expect (linked.group().isNotEmpty() && output.group() == linked.group());
            expect (linked.chain()[0].record.id != output.chain()[0].record.id);
            linked.setBypassed (linked.chain()[0].record.id, true);
            expect (output.chain()[0].record.bypassed);
            linked.setUnloaded (linked.chain()[0].record.id, true);
            expect (output.chain()[0].record.unloaded && output.chain()[0].record.bypassed);
            output.setUnloaded (output.chain()[0].record.id, false);
            expect (! linked.chain()[0].record.unloaded && linked.chain()[0].record.bypassed);
            routes.saveProfile (output, "Linked devices");
            const auto linkedId = linked.chain()[0].record.id;
            expect (linked.sourceProfile().isNotEmpty() && output.sourceProfile() == linked.sourceProfile());
            expect (output.copyProfile ({}).wasOk() && output.sourceProfile().isEmpty() && linked.sourceProfile().isEmpty());
            expect (linked.group() == output.group() && linked.chain().size() == 1
                    && linked.chain()[0].record.id == linkedId && linked.chain()[0].record.bypassed);
            output.removeEffect (output.chain()[0].record.id);
            expect (linked.chain().size() == 0);
            linked.unlink();
            linked.addEffect (*found.getFirst(), 0);
            expect (linked.group().isEmpty() && output.chain().size() == 0);
            routes.remove (linked);
            beginTest ("Playback and capture run independently; mute only affects the microphone");
            output.chooseDevice ({ speakers, "Speakers", EndpointDirection::render });
            const CaptureSetup setup (registry.places, dll ("one"));
            expect (setup.change (speakers, true).kind == Kind::done);
            routes.refresh();
            expect (routes.uses (speakers) && routes.uses (firstMicrophone));
            Stream music (prefix, speakers);
            expect (music.bridge != nullptr);
            if (! music.bridge)
                return;
            expect (music.gives (0.25f) && stream.gives (processedLevel));
            expect (output.metrics().contains ("48000"));
            const auto stats = routes.summary();
            expect (stats.enabled == 2 && stats.inputs == 1 && stats.outputs == 1);
            expect (stats.lowestRate == 48000 && stats.highestRate == 48000 && stats.longestPacketMs == 10);
            expect (stats.activePlugins == route.chain().activeCount() && stats.maxTotalMs == 10 + stats.maxPluginMs);
            output.addEffect (*found.getFirst(), 0);
            expect (test::pumpUntil ([&] { return output.chain()[0].isLoaded(); }, 5000));
            if (! output.chain()[0].isLoaded())
                return;
            output.chain()[0].processor()->getParameters()[0]->setValueNotifyingHost (0.75f);
            expect (music.gives (processedLevel));
            beginTest ("Device power is independent of the master switch, mute and plugin bypass");
            route.setEffectsOn (false);
            expect (route.isEnabled() && route.status() == Status::stopped && output.status() == Status::running);
            expect (stream.gives (bypassedLevel) && music.gives (processedLevel) && routes.summary().activePlugins == 1);
            auto& peer = routes.linkDevice (route);
            expect (peer.areEffectsOn() && ! route.areEffectsOn() && peer.group() == route.group());
            peer.setAllBypassed (true);
            peer.setAllBypassed (false);
            expect (! route.areEffectsOn() && ! route.chain().isAllBypassed());
            routes.remove (peer);
            route.unlink();
            routes.setEffectsStopped (true);
            expect (routes.status() == Status::stopped && routes.summary().activePlugins == 0);
            expect (stream.gives (bypassedLevel) && music.gives (bypassedLevel));
            expect (! route.chain()[0].record.bypassed && ! output.chain()[0].record.bypassed);
            controller.setMuted (true);
            expect (stream.gives (0.0f) && music.gives (0.25f));
            route.outputPeak();
            output.outputPeak();
            routes.setEffectsStopped (false);
            expect (stream.gives (0.0f) && music.gives (processedLevel));
            expectEquals (route.outputPeak(), 0.0f, "the capture meter is after mute");
            expectWithinAbsoluteError (output.outputPeak(), processedLevel, 0.0001f, "the output meter is after its own VST");
            controller.setMuted (false);
            expect (! route.areEffectsOn() && stream.gives (bypassedLevel));
            output.setEffectsOn (false);
            route.setEffectsOn (true);
            expect (stream.gives (processedLevel) && music.gives (bypassedLevel));
            output.setEffectsOn (true);
            expect (music.gives (processedLevel));
            expect (setup.change (speakers, false).kind == Kind::done);
            routes.refresh();
            expect (! routes.uses (speakers) && routes.uses (firstMicrophone));
            expect (routes.summary().enabled == 1 && routes.summary().outputs == 0);
            routes.remove (output);
            routes.remove (route);
            expectEquals (routes.all().size(), size_t { 1 }, "an enabled microphone has to be disabled first");
            route.chooseDevice ({ secondMicrophone, "Other", EndpointDirection::capture });
            expectEquals (route.device().id, juce::String (firstMicrophone));
        }

        {
            Stream stream (prefix, firstMicrophone);
            AppController controller (options);
            controller.launch();
            expect (stream.gives (processedLevel), "with the settings of the plugin");
            const auto& route = *controller.directRoutes().all().front();
            expect (route.link() == CaptureHost::Link::connected);

            beginTest ("Mute, status and tray menu include the microphone that needs no cable");
            MainView view (controller);
            const auto tray = [&] { return menus::tray (controller, view, [] {}, [] {}); };
            expect (controller.status() == Status::stopped && route.status() == Status::running);
            expectEquals (currentStatus (controller, "\n").text, tr (Text::directMode) + ": " + tr (Text::running));
            choose (tray(), tr (Text::mute));
            expect (controller.appSettings().muted && stream.gives (0.0f));
            expect (currentStatus (controller, "\n").status == Status::muted);
            {
                Stream replacement (prefix, firstMicrophone);
                expect (replacement.bridge != nullptr);
                if (! replacement.bridge)
                    return;
                for (int i = 0; i < 145; ++i)
                {
                    expect (stream.send (0.25f) == 0.0f && replacement.send (0.25f) == 0.0f);
                    test::pumpMessages (10);
                }
                expect (replacement.isSilentFor (2.35));
                controller.setMuted (false);
                expect (replacement.gives (processedLevel), "an idle old stream must not block its successor");
                controller.setMuted (true);
                expect (replacement.gives (0.0f));
            }
            choose (tray(), tr (Text::mute));
            expect (stream.gives (processedLevel));

            choose (tray(), tr (Text::bypassAll));
            expect (route.chain().isAllBypassed() && stream.gives (0.25f));
            choose (tray(), tr (Text::bypassAll));
            expect (stream.gives (processedLevel));

            beginTest ("Editing the chain of a running microphone neither stops it nor lets the raw sound through");
            controller.directRoutes().save();
            expect (stream.gives (processedLevel));
            stream.session.close();
            expect (test::pumpUntil ([&] { return route.link() == CaptureHost::Link::waiting; }, 5000));
            expect (route.status() == Status::waiting, "the test device does not exist");
        }

        verifyProgressiveLoading (options.paths.directDrafts());
        verifyCableOutput (options.paths.directDrafts());
        verifyBackground (options.paths.directDrafts());

        beginTest ("A muted microphone stays silent when the program ends, until it returns");
        {
            Stream stream (prefix, firstMicrophone);
            {
                AppController controller (options);
                controller.launch();
                expect (stream.gives (processedLevel));
                controller.setMuted (true);
                expect (stream.gives (0.0f));
            }
            expect (stream.isSilentFor (3.0));
            AppController controller (options);
            controller.launch();
            const auto& route = *controller.directRoutes().all().front();
            expect (test::pumpUntil ([&] { return stream.send (0.25f) == 0.0f && route.status() == Status::muted; }, 5000));
            expect (stream.isSilentFor (3.0));
            controller.setMuted (false);
            expect (stream.gives (processedLevel));
        }

        beginTest ("A direct route takes priority over cable autostart without loading the cable plugins twice");
        {
            Profile profile;
            profile.name = "Cable";
            profile.effects.emplace_back().plugin = *found.getFirst();
            profile.effects.emplace_back().plugin = *found.getFirst();
            expect (ProfileStore (options.paths.profiles()).save (profile).wasOk());
            Settings settings;
            settings.input = { firstMicrophone, "Test" };
            settings.activeProfileId = profile.id;
            settings.startProcessing = true;
            settings.confirmedStart = settings.startSignature();
            expect (settings.save (options.paths.settings()).wasOk());
            AppController app (options);
            app.launch();
            MainView view (app);
            view.showDirectPage (true);
            view.showDirectPage (false);
            expect (test::pumpUntil ([&] { return app.directRoutes().all().front()->chain()[0].isLoaded(); }, 5000));
            test::pumpMessages (150);
            expect (app.cableInUseByApo() && ! app.cableActive() && app.chain().size() == 2 && ! app.chain()[0].isLoaded());
            app.start();
            expect (! app.cableActive() && app.notice() && app.notice()->text == tr (Text::captureTwice));
            app.openEditor (profile.effects[1].id);
            expect (test::pumpUntil ([&] { return app.chain()[1].isLoaded(); }, 5000));
            expect (! app.chain()[0].isLoaded(), "editing one effect leaves the others asleep");
            app.chooseDevice (EndpointDirection::capture, { secondMicrophone, "Other", EndpointDirection::capture });
            app.start();
            expect (test::pumpUntil ([&] { return app.chain()[0].isLoaded(); }, 5000));
        }

        beginTest ("After a crash no plugin is loaded for the microphone until the user has chosen");
        {
            SessionGuard guard (options.paths.session());
            guard.enter ("loading", effect, "Test Gain");
        }
        Stream stream (prefix, firstMicrophone);
        AppController controller (options);
        controller.launch();
        auto& route = *controller.directRoutes().all().front();
        test::pumpMessages (300);
        expect (controller.safeStartOffer().has_value() && route.link() == CaptureHost::Link::off && ! route.chain()[0].isLoaded());
        expect (stream.gives (0.25f), "the microphone itself keeps working");
        expect (route.status() == Status::stopped);
        controller.setMuted (true);
        expect (stream.gives (0.0f) && stream.isSilentFor (3.0) && ! route.chain()[0].isLoaded(), "mute needs no plugin");
        expect (route.loadingEffect().isEmpty());
        controller.setMuted (false);
        expect (stream.gives (0.25f) && route.link() == CaptureHost::Link::off);
        controller.resolveSafeStart (AppController::SafeStartChoice::withoutSuspect);
        expect (test::pumpUntil ([&] { stream.send (0.25f); return route.link() == CaptureHost::Link::connected; }, 5000));
        expect (stream.gives (0.25f) && ! route.chain()[0].isLoaded());
        route.loadEffect (effect);
        CaptureSetup (registry.places, dll ("one")).change (firstMicrophone, false);
        controller.directRoutes().refresh();
        expect (route.link() == CaptureHost::Link::off);
    }

    void verifyGuitarMix (AppController& app, Stream& stream)
    {
        beginTest ("Only the selected APO input gets the processed ASIO signal, after the voice effects");
        auto& guitar = app.asioRoute();
        auto driver = std::make_unique<test::FakeAsio>();
        auto& asio = *driver;
        guitar.refreshDrivers (std::move (driver));
        guitar.selectDriver (guitar.drivers()[0]);
        guitar.configure (guitar.format(), speakers);
        guitar.start();
        expect (! asio.callback, "Playback cannot be a microphone");
        guitar.addEffect (app.directRoutes().all().front()->chain()[0].record.plugin, 0);
        if (! test::pumpUntil ([&] { return guitar.chain().activeCount() == 1; }, 5000))
            return expect (false, "Guitar gain failed to load");
        guitar.chain()[0].processor()->getParameters()[0]->setValueNotifyingHost (0.75f);
        for (const double rate : { 48000.0, 44100.0 })
        {
            guitar.configure ({ 1, 0, rate, 128 }, firstMicrophone);
            guitar.start();
            if (! asio.callback)
                return expect (false, guitar.report());
            app.setListening (true, firstMicrophone);
            expect (app.audioEngine().monitoredInput().isEmpty(), "No delayed second monitor");
            app.dismissNotice (AppController::Page::direct);
            float input[128], left[128], right[128];
            std::fill_n (input, 128, 0.125f);
            const float* in[] { input };
            float* out[] { left, right };
            const auto gives = [&] (float mic, float headphones)
            {
                int stable = 0;
                return test::pumpUntil ([&]
                {
                    if (! asio.callback)
                        return false;
                    for (int part = 0; part < 4; ++part)
                        asio.callback->audioDeviceIOCallbackWithContext (in, 1, out, 2, 128, {});
                    const auto ok = std::abs (stream.send (0.25f) - mic) < 0.0002f
                                 && std::abs (left[127] - headphones) < 0.0001f && left[127] == right[127];
                    stable = ok ? stable + 1 : 0;
                    return stable >= 3;
                }, 4000);
            };
            constexpr float processedGuitar = 0.1875f;
            expect (gives (processedLevel + processedGuitar, processedGuitar), "Two independent VST chains, one sum");
            for (const int db : { -12, 6, 0 })
            {
                guitar.setSendLevelDb (db);
                const auto sent = processedGuitar * juce::Decibels::decibelsToGain (static_cast<float> (db));
                expect (gives (processedLevel + sent, processedGuitar), "Send level changes only the guitar in the microphone");
            }
            guitar.toggleMute();
            expect (gives (processedLevel, 0), "Voice stays live when guitar is muted");
            expect (guitar.report().contains ("Microphone mix: muted"));
            guitar.toggleMute();
            expect (gives (processedLevel + processedGuitar, processedGuitar));
            app.setMuted (true);
            expect (gives (0, processedGuitar), "Mic mute covers the whole mix and keeps headphones");
            expect (guitar.mixStatus() == AsioRoute::Mix::muted);
            app.setMuted (false);
            expect (gives (processedLevel + processedGuitar, processedGuitar));
            app.directRoutes().setEffectsStopped (true);
            expect (gives (0.25f, processedGuitar) && guitar.report().contains ("Microphone mix: paused"));
            app.directRoutes().setEffectsStopped (false);
            expect (gives (processedLevel + processedGuitar, processedGuitar));
            expect (test::pumpUntil ([&] { return guitar.mixStatus() == AsioRoute::Mix::on; }, 1000));
            guitar.stop();
            expect (stream.gives (processedLevel), "ASIO stop restores just the voice");
        }
    }

    void verifyProgressiveLoading (const juce::File& savedGain)
    {
        beginTest ("The microphone and output take turns, and a slow VST3 cannot silence the ready prefix");
        std::vector<DirectDraft> drafts;
        if (DirectDrafts::load (savedGain, drafts) != DirectDrafts::Status::loaded || drafts.empty() || drafts[0].effects.empty())
            return expect (false);
        const auto gain = drafts[0].effects.front();
        const auto copy = [&]
        {
            auto effect = gain;
            effect.id = juce::Uuid().toDashedString();
            return effect;
        };
        auto bypass = copy();
        bypass.bypassed = true;
        const auto second = copy(), output = copy();
        auto third = copy();
        {
            PluginHost host;
            juce::String error;
            auto source = host.create (gain.plugin, 48000, 480, error);
            if (! source)
                return expect (false, error);
            source->prepareToPlay (48000, 480);
            source->setStateInformation (gain.state.getData(), static_cast<int> (gain.state.getSize()));
            source->getParameters()[2]->setValueNotifyingHost (0.5f); // 2400 samples, five packets
            source->getStateInformation (third.state);
            source->releaseResources();
        }
        drafts[0].effects = { bypass, gain, second, third };
        drafts.push_back ({ EndpointDirection::render, { speakers, "Output" }, {}, { output } });
        // The first row uses the same VST3 module, but must not take the active instance's turn.
        const auto stopped = copy();
        drafts.insert (drafts.begin(), DirectDraft { EndpointDirection::capture, { secondMicrophone, "Stopped" }, {}, { stopped } });
        drafts.front().effectsOn = false;
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        const CaptureSetup setup (registry.places, dll ("one"));
        for (const auto* id : { firstMicrophone, secondMicrophone, speakers })
            expect (setup.change (id, true).kind == Kind::done);
        const auto prefix = "Local\\VstcTest-" + juce::Uuid().toString() + "-";
        Stream voice (prefix, firstMicrophone), music (prefix, speakers);
        if (! voice.bridge || ! music.bridge)
            return expect (false);
        AppController controller ({ { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"),
                                    juce::File (TEST_APP_PATH), 60.0, registry.places, prefix });
        expect (DirectDrafts::save (controller.paths().directDrafts(), drafts, false).wasOk());
        auto& routes = controller.directRoutes();
        juce::StringArray order;
        const auto twice = processedLevel * processedLevel / 0.25f;
        const auto full = twice * processedLevel / 0.25f;
        routes.onRiskyStage = [&] (const char* stage, const EffectInstance* effect)
        {
            if (! stage || ! effect || ! order.addIfNotAlreadyThere (effect->record.id))
                return;
            const auto joined = effect->record.id == bypass.id;
            if (! joined && effect->record.id != third.id)
                return;

            // Block the loader here. Only the two host threads can answer these packets.
            const auto answered = [] (Stream& stream) { return stream.session.exchange()->state.load() == apo::Exchange::State::output; };
            const auto deadline = GetTickCount64() + 2000;
            for (int packet = 0; packet < 10; ++packet)
            {
                const auto micLevel = voice.send (0.25f);
                const auto outLevel = music.send (0.25f);
                if (joined || packet > 0)
                {
                    // The bridge returns the preceding packet, so packet 6 contains the first wet samples.
                    expectWithinAbsoluteError (micLevel, joined && packet >= 6 ? full : twice, 0.0001f);
                    expectWithinAbsoluteError (outLevel, processedLevel, 0.0001f);
                    if (joined && packet == 6)
                        expectWithinAbsoluteError (voice.samples[119], (twice + full) * 0.5f, 0.0001f);
                }
                while (! answered (voice) || ! answered (music))
                {
                    if (GetTickCount64() >= deadline)
                        return expect (false, "the running chains stopped answering during plugin loading");
                    juce::Thread::sleep (1);
                }
            }
        };
        controller.launch();
        expect (test::pumpUntil ([&] { return order.size() == 6; }, 5000));
        expect (order == juce::StringArray { gain.id, output.id, second.id, third.id, stopped.id, bypass.id });
        expect (voice.gives (full) && music.gives (processedLevel));
        routes.onRiskyStage = nullptr;
    }

    void verifyCableFeedback()
    {
        beginTest ("Recognise a cable loop by SAR ID across processing, voice and monitoring");
        struct Source final : EndpointCatalog::Source
        {
            std::vector<Endpoint> devices;
            std::vector<Endpoint> list() const override { return devices; }
            juce::Result format (const juce::String&, EndpointFormat& result) const override
            {
                result = { 48000.0, 2, 480, 48, 96, 480 };
                return juce::Result::ok();
            }
        } source;
        for (auto number : { "1", "2", "3" })
        {
            const auto pair = VirtualCable { number }.endpoints().value();
            source.devices.push_back ({ juce::String ("i") + number, "Line", EndpointDirection::capture, false, pair.recording.id });
            source.devices.push_back ({ juce::String ("o") + number, "Line", EndpointDirection::render, false, pair.playback.id });
        }
        const auto identity = source.devices[1].sarId;
        source.devices[1].sarId.clear();
        EndpointCatalog late (&source);
        expect (! late.wouldFeedBack ("i1", "o1", {}));
        expect (! late.wouldFeedBack ("i1", "o2", { { "i2", "o1" } }));
        source.devices[1].sarId = identity.toUpperCase();
        late.refresh();
        expect (late.wouldFeedBack ("i1", "o1", {}));
        expect (late.wouldFeedBack ("i1", "o2", { { "i2", "o1" } }));
        expect (! late.wouldFeedBack ("i1", "o2", {}));
        expect (late.replacementOutput ("missing", identity) == late.find ("o1", EndpointDirection::render));
        expect (! late.replacementOutput ("o1", identity) && ! late.replacementOutput ("missing", {}));
        source.devices.push_back ({ "other", "Line", EndpointDirection::render, false, identity });
        late.refresh();
        expect (! late.replacementOutput ("missing", identity));
        source.devices.pop_back();

        const test::TemporaryFolder folder;
        auto options = BackgroundAudio::testOptions (folder.path, juce::File (TEST_APP_PATH));
        options.role = AppController::Role::local;
        options.devices = &source;
        AppController app (options);
        app.launch();
        const auto& catalog = app.endpoints();
        expect (! catalog.wouldFeedBack ("i1", "o2", {}));
        expect (catalog.wouldFeedBack ("i1", "o2", { { "i3", "o1" }, { "i2", "o3" } }));
        expect (! catalog.wouldFeedBack ("i1", "o2", { { "i3", "o2" }, { "i2", "o3" } }));
        const auto& input = source.devices[0];
        const auto& output = source.devices[1];
        app.chooseDevice (input.direction, input);
        app.chooseDevice (output.direction, output);
        app.start();
        expect (app.notice() && app.notice()->text == tr (Text::cableLoop) && ! app.cableActive());
        app.chooseVoiceDevice (input);
        app.chooseVoiceDevice (output);
        app.setVoice ({}, { 80, 5, 2, true });
        const auto& voice = app.notice (AppController::Page::voice);
        expect (voice && voice->text == tr (Text::cableLoop) && ! app.voiceCable().isOpen());
        app.chooseMonitor (output);
        app.setListening (true, input.id);
        const auto& monitor = app.notice (AppController::Page::direct);
        expect (monitor && monitor->text == tr (Text::cableLoop) && ! app.isListening());
    }

    void verifyVirtualCables()
    {
        beginTest ("Seven simulated cables survive closing the interface without an APO or a real driver");
        const test::TemporaryFolder folder;
        test::Studio devices (firstMicrophone, speakers);
        auto options = BackgroundAudio::testOptions (folder.path, juce::File (TEST_APP_PATH));
        options.devices = &devices;
        TestRegistry registry (options.captureSetup.folder, juce::String::toHexString (folder.path.hashCode64()));
        options.paths.root.createDirectory();
        options.startupFolder.createDirectory();
        const StartupEntry startup (options.startupFolder, options.executable, true, folder.path);
        CableStore::List list;
        for (auto cableName : { "Discord", "Music", "Games", "Web", "Voice chat", "OBS", "Microphone" })
            list.push_back ({ cableName });
        // Only the test writes playback; only the child writes capture. Read it after stopBackground().
        // A mapped view alone does not keep the Windows object name available for a later open.
        const VirtualCable browser { "Browser" };
        std::array<apo::Handle, 8> mappings;
        std::array<std::unique_ptr<sar::Section, apo::ViewCloser>, 8> rings;
        const auto level = [] (size_t i) { return i == 7 ? 1 : static_cast<int> (i + 2); };
        constexpr size_t ringBytes = 960 * sar::frameBytes;
        for (size_t i = 0; i < rings.size(); ++i)
        {
            const auto key = options.capturePrefix + "SAR-" + (i == 7 ? browser.id : list[i].id);
            auto& mapping = mappings[i];
            mapping.reset (CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                               sizeof (sar::Section), key.toWideCharPointer()));
            if (mapping)
                rings[i].reset (static_cast<sar::Section*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (sar::Section))));
            expect (rings[i] != nullptr);
            if (! rings[i])
                return;
            for (int frame = 0; frame < 960; ++frame)
            {
                const std::int16_t stereo[] { static_cast<std::int16_t> (frame + 1),
                                              static_cast<std::int16_t> (-4096 * level (i)) };
                std::memcpy (rings[i]->audio.data() + frame * sar::frameBytes, stereo, sizeof (stereo));
            }
        }
        const auto expectedPeak = [&] (size_t i)
        {
            return static_cast<float> (level (list[i].id == browser.id ? 7 : i)) / 8.0f;
        };
        const auto attached = [&] (AppController& app)
        {
            return test::pumpUntil ([&]
            {
                for (size_t i = 0; i < list.size(); ++i)
                {
                    const auto* reading = app.cableReading (list[i]);
                    if (! reading || reading->state != CableEngine::State::simulated || reading->instance <= 0
                        || ! reading->playback || ! reading->recording)
                        return false;
                    if (reading->peak != expectedPeak (i) || reading->inputPeak != expectedPeak (i))
                        return false;
                }
                return true;
            }, 5000);
        };
        const auto openPanel = [&] (MainView& view)
        {
            view.setSize (MainView::minimumWidth, MainView::minimumHeight + 220);
            view.setShowing (true);
            if (auto* button = find (view, tr (Text::virtualDevices)))
                button->onClick();
        };
        const auto metersMatch = [&] (MainView& view, bool hidden = false)
        {
            std::vector<LevelMeter*> meters;
            for (auto* row : view.virtualCablePage().listPanel().getChildren())
                for (auto* item : row->getChildren())
                    if (auto* meter = dynamic_cast<LevelMeter*> (item); meter && meter->isVisible())
                        meters.push_back (meter);
            if (meters.size() != list.size())
                return false;
            std::sort (meters.begin(), meters.end(), [] (auto* a, auto* b)
            {
                return a->getParentComponent()->getY() < b->getParentComponent()->getY();
            });
            for (size_t i = 0; i < meters.size(); ++i)
            {
                const auto db = hidden ? LevelMeter::silence : juce::Decibels::gainToDecibels (expectedPeak (i));
                if (std::abs (meters[i]->levelDb() - db) > 0.1f || std::abs (meters[i]->heldPeakDb() - db) > 0.1f)
                    return false;
            }
            return true;
        };
        int replacement = 0;
        {
            AppController app (options);
            app.launch();
            expect (! app.directRoutes().hasDevices() && app.simulatesCables() && ! app.needsCables());
            expect (app.saveCables (list).wasOk());
            const auto running = attached (app);
            expect (running && ! startup.isEnabled() && ! app.cableEngineOffline());
            if (running)
            {
                expect (currentStatus (app, "\n").status == AppController::Status::running,
                        "A cable carrying audio must not report Stopped when no APO is configured");
                MainView view (app);
                openPanel (view);
                expectEquals (view.header().displayedStatus(), statusName (AppController::Status::running));
                view.showDirectPage (false);
                expectEquals (view.header().displayedStatus(), statusName (AppController::Status::stopped));
                if (auto* speed = find (view, tr (Text::voiceSpeed)))
                {
                    speed->onClick();
                    expectEquals (view.header().displayedStatus(), tr (Text::voiceIdle));
                }
                view.openVirtualDevices();
                expect (test::pumpUntil ([&] { return metersMatch (view); }, 2000), "All seven cable levels reach their own rows");
                for (auto* row : view.virtualCablePage().listPanel().getChildren())
                    if (auto* button = dynamic_cast<juce::Button*> (row); button && button->onClick)
                    {
                        button->onClick();
                        expect (metersMatch (view), "Selecting a different cable keeps every row's level and marker");
                    }
                std::array<int, 7> before {};
                for (size_t i = 0; i < list.size(); ++i)
                    before[i] = app.cableReading (list[i])->instance;
                for (const int workers : { 2, 4, 1 })
                {
                    expect (app.setCableOptions ({ 0, workers, 1000, workers }).wasOk());
                    expect (test::pumpUntil ([&] { return static_cast<int> (app.virtualTiming().workers) == workers; }, 2500));
                    expect (attached (app), "All seven pairs keep passing their own signal");
                    for (size_t i = 0; i < list.size(); ++i)
                    {
                        const auto* reading = app.cableReading (list[i]);
                        expect (reading && reading->instance == before[i] && reading->rightPeak == expectedPeak (i)
                                && reading->leftPeak > 0 && reading->leftPeak < reading->rightPeak);
                    }
                }
                list[1].mix.db = -6;
                list[1].mix.balance = -10;
                expect (app.saveCables (list).wasOk() && app.cableReading (list[1]), "Moving the sliders keeps the last meter reading");
                expect (test::pumpUntil ([&]
                {
                    const auto* reading = app.cableReading (list[1]);
                    return reading && reading->instance == before[1] && reading->peak > 0 && reading->peak < 0.21f;
                }, 3000), "The meter follows the changed gain without reopening the pair");
                list[1].mix = {};
                list[1].range.low = { 8000, 8, 2 };
                expect (app.saveCables (list).wasOk() && attached (app));
                const auto* music = app.cableReading (list[1]);
                expect (music && music->instance == before[1], "Wider bounds still select 48 kHz / 16 bit");
                list[1].processing = sar::Format { 8000, 8, 1 };
                expect (app.saveCables (list).wasOk());
                expect (test::pumpUntil ([&]
                {
                    const auto* reading = app.cableReading (list[1]);
                    return reading && reading->instance == before[1] && reading->inputPeak == expectedPeak (1)
                        && reading->peak > 0.15f && reading->peak < 0.22f;
                }, 5000), "Live 8 kHz / 8-bit mono processing changes only the output of the existing pair");
                list[1].processing.reset();
                list[1].mix = { 12, 0, sar::Mix::swap };
                expect (app.saveCables (list).wasOk());
                expect (test::pumpUntil ([&]
                {
                    const auto* r = app.cableReading (list[1]);
                    return r && r->instance == before[1] && r->stats.clipped > 0 && r->stats.left == 1
                        && r->clippedChannels == 1
                        && r->stats.sourceFrames && r->stats.sinkFrames && r->stats.sourceChannels == 2
                        && r->stats.sinkChannels == 2 && app.virtualTiming().longestUs;
                }, 5000), "Per-cable peaks, overloads, rings and clock data reach the UI");
                auto& page = view.virtualCablePage();
                for (auto* child : page.listPanel().getChildren())
                    if (auto* row = dynamic_cast<juce::Button*> (child); row && row->getButtonText() == list[1].name)
                        row->onClick();
                const auto checkMute = [&] (bool muted)
                {
                    const auto status = app.virtualCableStatus();
                    const auto* previous = app.cableReading (list[1]);
                    const int listenState = previous ? previous->listening : -2;
                    auto* button = find (page, tr (muted ? Text::mute : Text::unmute));
                    if (! button || ! button->onClick || ! button->getTooltip().contains (list[1].name))
                        return expect (false, "Mute must follow the selected cable");
                    button->onClick();
                    list[1].mix.muted = muted;
                    expect (app.virtualCables() == list, "Mute changes only Music");
                    page.refresh();
                    const auto* r = app.cableReading (list[1]);
                    expect (r && r->instance == before[1] && r->playback && r->recording
                            && r->listening == listenState && app.virtualCableStatus() == status,
                            "Mute retains connection and Listen status before the next engine update");
                };
                checkMute (true);
                checkMute (false);
                checkMute (true);
                expect (test::pumpUntil ([&]
                {
                    const auto* r = app.cableReading (list[1]);
                    return r && r->inputPeak == expectedPeak (1) && r->peak == 0 && r->stats.clipped > 0 && r->clippedChannels == 0;
                }, 5000), "Mute keeps the input live");
                std::atomic_ref (rings[0]->recording.generation).store (3u);
                expect (test::pumpUntil ([&]
                {
                    const auto* r = app.cableReading (list[0]);
                    return r && r->stats.breaks == 1;
                }, 5000), "Reopening a running stream is counted once");
                app.resetCableCounters (list[1].id);
                expect (test::pumpUntil ([&]
                {
                    const auto* r = app.cableReading (list[1]);
                    return r && r->stats.clipped == 0 && r->stats.left == 0 && r->stats.right == 0;
                }, 5000), "Reset clears peaks and overloads without unmuting");
                const auto* other = app.cableReading (list[0]);
                expect (other && other->stats.breaks == 1, "Resetting Music leaves Discord untouched");
                app.resetCableCounters ({});
                expect (test::pumpUntil ([&]
                {
                    const auto* r = app.cableReading (list[0]);
                    return r && r->stats.breaks == 0 && r->instance == before[0] && app.virtualTiming().longestUs;
                }, 5000), "Global reset clears stream changes while the clock keeps running");
                checkMute (false);
                expect (test::pumpUntil ([&]
                {
                    const auto* r = app.cableReading (list[1]);
                    return r && r->instance == before[1] && r->peak > 0.9f;
                }, 3000), "Unmute restores the processed signal on the same pair");
                list[1].mix = {};
                expect (app.saveCables (list).wasOk() && attached (app));
                for (size_t i = 0; i < list.size(); ++i)
                    expect (app.cableReading (list[i]) && app.cableReading (list[i])->instance == before[i]);
                for (auto rate : { 44100u, 48000u })
                {
                    list[1].range.high.hz = rate;
                    expect (app.saveCables (list).wasOk() && attached (app));
                    for (size_t i = 0; i < list.size(); ++i)
                    {
                        const auto* reading = app.cableReading (list[i]);
                        expect (reading && (reading->instance != before[i]) == (i == 1), "Only Music restarts for a new rate");
                        if (reading)
                            before[i] = reading->instance;
                    }
                }
                for (bool enabled : { true, false })
                {
                    list[2].listen = enabled;
                    expect (app.saveCables (list).wasOk());
                    const bool updated = attached (app);
                    expect (updated, "Listen preferences reach the engine without disconnecting a cable");
                    if (updated)
                        for (size_t i = 0; i < list.size(); ++i)
                        {
                            const auto& reading = *app.cableReading (list[i]);
                            expectEquals (reading.instance, before[i]);
                            expectEquals (reading.listening, i == 2 && enabled ? 1 : 0);
                            expect (! reading.listenFailed);
                        }
                    const auto previous = backupOf (app.paths().cables()).loadFileAsString();
                    expect (previous.isNotEmpty() && app.saveCables (list, list[2].id).wasOk());
                    expectEquals (backupOf (app.paths().cables()).loadFileAsString(), previous,
                                  "Reapplying the Windows checkbox must not rotate the saved cable backup");
                }
                {
                    const auto file = app.paths().cables();
                    const auto staged = file.getSiblingFile ("cables.in-progress");
                    juce::InterProcessLock writer (CableStore::lockName (file));
                    const bool stagedSave = writer.enter (500) && file.moveFileTo (staged);
                    expect (stagedSave);
                    if (stagedSave)
                    {
                        expect (app.saveCables (list, list[2].id).wasOk());
                        test::pumpMessages (250);
                        expect (staged.moveFileTo (file));
                        const auto* pendingMusic = app.cableReading (list[1]);
                        expect (pendingMusic && pendingMusic->instance == before[1], "A pending save must not disconnect Music");
                    }
                }
                const auto old = list[3];
                list[3] = browser;
                expect (app.saveCables (list).wasOk() && ! app.cableReading (old));
                const bool changed = attached (app);
                expect (changed);
                if (changed)
                {
                    replacement = app.cableReading (list[3])->instance;
                    expect (replacement > 7);
                    for (size_t i = 0; i < list.size(); ++i)
                        if (i != 3)
                            expectEquals (app.cableReading (list[i])->instance, before[i]);
                    expect (test::pumpUntil ([&] { return metersMatch (view); }, 2000), "Only the fourth meter changes");
                    view.setShowing (false);
                    test::pumpMessages (200);
                    expect (metersMatch (view, true) && attached (app), "Hiding the window stops only the visible meters");
                    view.setShowing (true);
                    expect (test::pumpUntil ([&] { return metersMatch (view); }, 2000), "Levels return after showing the window");
                    bool quit = false;
                    choose (menus::tray (app, view, [] {}, [&] { quit = true; }), tr (Text::exitProgram));
                    expect (quit && attached (app));
                }
            }
        }
        test::pumpMessages (650);
        {
            AppController app (options);
            app.launch();
            MainView view (app);
            expect (attached (app));
            bool quit = false;
            choose (menus::tray (app, view, [] {}, [&] { quit = true; }), tr (Text::exitApo));
            expect (quit && attached (app) && app.cableReading (list[3])->instance == replacement,
                    "Stopping APO leaves the current cable instances running");
        }
        {
            AppController app (options);
            app.launch();
            expect (app.virtualCables() == list && attached (app) && app.cableReading (list[3])->instance == replacement);
            bool stopped = false;
            {
                MainView view (app);
                bool shown = false;
                const auto show = [&]
                {
                    shown = true;
                    view.setSize (MainView::minimumWidth, MainView::minimumHeight + 220);
                    view.setShowing (true);
                };
                const auto tray = [&] { return menus::tray (app, view, show, [&] { stopped = true; }); };
                choose (tray(), tr (Text::virtualDevices));
                expect (shown && view.canOpenSheet() && view.virtualCablePage().isVisible());
                expect (test::pumpUntil ([&] { return metersMatch (view); }, 2000), "A new interface finds every meter");
                choose (tray(), tr (Text::exitAll));
            }
            expect (stopped);
            if (stopped)
                for (const auto& ring : rings)
                    expect (std::memcmp (ring->audio.data(), ring->audio.data() + sar::cell, ringBytes) == 0,
                            "The background engine should copy all 960 stereo frames to the correct cable");
        }
        {
            AppController app (options);
            app.launch();
            const auto restarted = app.virtualCables() == list && attached (app);
            expect (restarted && app.cableReading (list[3])->instance <= 7);
            if (restarted)
            {
                MainView view (app);
                openPanel (view);
                const auto checkEnds = [&] (bool playback, bool recording, Text status)
                {
                    // Change only the run bits. The child owns the ring positions.
                    std::atomic_ref (rings[7]->playback.generation).store (playback ? 1u : 0u);
                    std::atomic_ref (rings[7]->recording.generation).store (recording ? 1u : 0u);
                    expect (test::pumpUntil ([&]
                    {
                        const auto* reading = app.cableReading (list[3]);
                        if (! reading || reading->playback != playback || reading->recording != recording)
                            return false;
                        int matches = 0;
                        for (auto* row : view.virtualCablePage().listPanel().getChildren())
                            for (auto* item : row->getChildren())
                                if (auto* label = dynamic_cast<TextLabel*> (item);
                                    label && label->getText() == tr (playback && recording ? Text::cableConnected : Text::cableWaiting))
                                    if (auto* button = dynamic_cast<juce::Button*> (row);
                                        button && ((playback && recording) || button->getTooltip().contains (tr (status))))
                                        ++matches;
                        return matches == (playback && recording ? 7 : 1);
                    }, 2000), tr (status));
                };
                checkEnds (false, false, Text::cableIdle);
                for (auto* row : view.virtualCablePage().listPanel().getChildren())
                    if (auto* button = dynamic_cast<juce::Button*> (row);
                        button && button->getButtonText() == browser.name && button->onClick)
                        button->onClick();
                view.virtualCablePage().resetMeters();
                checkEnds (true, false, Text::cableNoReceiver);
                app.resetCableCounters (list[3].id);
                expect (test::pumpUntil ([&]
                {
                    const auto* r = app.cableReading (list[3]);
                    int live = 0;
                    for (auto* child : view.virtualCablePage().settingsPanel().getChildren())
                        if (auto* meter = dynamic_cast<LevelMeter*> (child); meter && meter->isVisible()
                            && meter->levelDb() > LevelMeter::silence)
                            ++live;
                    return r && r->listening == 0 && r->playback && ! r->recording && ! r->stats.vst
                           && r->stats.left == 0 && r->stats.right == 0
                           && r->inputPeak == expectedPeak (3) && r->peak == 0 && r->leftPeak > 0
                           && r->leftPeak < r->rightPeak && r->rightPeak == expectedPeak (3) && live == 2 && metersMatch (view);
                }, 3000), "Browser meters show the input without a listener or recording client");
                expect (test::snapshot (view, "virtual-browser-input"));
                list[3].mix.db = -6;
                expect (app.saveCables (list).wasOk());
                expect (test::pumpUntil ([&]
                {
                    const auto* r = app.cableReading (list[3]);
                    return r && r->cable.mix.db == -6 && r->rightPeak == expectedPeak (3);
                }, 3000), "Without a receiver, the display stays at the input level");
                checkEnds (true, true, Text::cableConnected);
                expect (test::pumpUntil ([&]
                {
                    const auto* r = app.cableReading (list[3]);
                    return r && r->listening == 0 && r->peak > 0.062f && r->peak < 0.063f
                           && r->rightPeak == r->peak && r->stats.right == r->peak;
                }, 3000), "Reconnecting with Listen off meters only the attenuated output in output statistics");
                list[3].mix.db = 0;
                expect (app.saveCables (list).wasOk() && attached (app));
                checkEnds (false, true, Text::cableNoSource);
                checkEnds (true, true, Text::cableConnected);
                const auto toggle = [&] (Text command)
                {
                    for (auto* row : view.virtualCablePage().listPanel().getChildren())
                        for (auto* item : row->getChildren())
                            if (auto* button = dynamic_cast<juce::Button*> (item); button && button->getTitle() == tr (command, { list[3].name })
                                && button->isEnabled() && button->onClick)
                                return button->onClick();
                    expect (false, "Missing power button");
                };
                const auto previous = app.cableReading (list[3])->instance;
                const auto neighbour = app.cableReading (list[2])->instance;
                toggle (Text::cableDisable);
                expect (! app.virtualCables()[3].enabled && ! app.cableReading (list[3]));
                test::pumpMessages (500);
                expect (! app.cableReading (list[3]) && app.cableReading (list[2]) && app.cableReading (list[2])->instance == neighbour);
                toggle (Text::cableEnable);
                list = app.virtualCables();
                expect (list[3].enabled && list[3].id == browser.id && attached (app)
                        && app.cableReading (list[3])->instance > previous && app.cableReading (list[2])->instance == neighbour,
                        "Switching one cable back on reopens only that pair");
                std::atomic_ref (rings[1]->recording.generation).store (0u);
                std::atomic_ref (rings[2]->playback.generation).store (0u);
                std::atomic_ref (rings[4]->playback.generation).store (0u);
                std::atomic_ref (rings[4]->recording.generation).store (0u);
                if (auto* panel = &view.virtualCablePage().listPanel(); panel->isVisible())
                    {
                        expect (test::pumpUntil ([&]
                        {
                            int idle = 0;
                            for (auto* row : panel->getChildren())
                                for (auto* item : row->getChildren())
                                    if (auto* meter = dynamic_cast<LevelMeter*> (item); meter && meter->levelDb() == LevelMeter::silence)
                                        ++idle;
                            return idle == 2;
                        }, 3000), "Only the two cables without a source should fall silent");
                        const auto previousLanguage = currentLanguage();
                        for (const auto& [language, code] : { std::pair (Language::russian, "ru"), std::pair (Language::english, "en") })
                        {
                            app.setLanguage (language);
                            view.refresh();
                            expect (test::snapshot (view, juce::String ("virtual-levels-") + code));
                        }
                        app.setLanguage (previousLanguage);
                    }
            }
            expect (app.saveCables ({}).wasOk() && ! app.needsCables() && ! app.cableReading (list.front()));
            test::pumpMessages (600);
            expect (app.directRoutes().stopBackground());
        }
        expect (options.paths.cables().replaceWithText ("{"));
        {
            AppController app (options);
            app.launch();
            expect (app.cableFileStatus() == CableStore::Status::recovered && app.virtualCables() == list);
            expect (! app.needsCables() && ! app.cableReading (list.front()));
            expect (app.saveCables (list).wasOk() && attached (app));
            expect (app.directRoutes().stopBackground() && ! startup.isEnabled());
        }

        beginTest ("Service transfer requires a fresh check and a safe pair");
        {
            cableService::Shared shared;
            shared.gate = static_cast<unsigned> (CableEngine::State::ready);
            expect (! shared.allows (100));
            shared.checked = 100;
            expect (shared.allows (99) && shared.allows (1599) && ! shared.allows (1600));
            shared.gate = static_cast<unsigned> (CableEngine::State::defaultOutput);
            expect (! shared.allows (200));
            expect (shared.lock (300) && ! shared.lock (299) && ! shared.lock (301) && shared.lock (2301));
        }
        beginTest ("The supervised engine only transfers while permitted and clears the meter on silence");
        std::atomic<bool> permit { false };
        {
            CableEngine engine (options.capturePrefix, [&] { return permit.load(); });
            engine.apply ({ list.front() });
            const auto peakIs = [&] (float value)
            {
                return test::pumpUntil ([&]
                {
                    const auto values = engine.readings();
                    return values.size() == 1 && values.front().state == CableEngine::State::simulated
                           && values.front().peak == value && values.front().inputPeak == value;
                }, 2000);
            };
            expect (peakIs (0.0f));
            permit = true;
            expect (peakIs (0.25f));
            auto guarded = list.front();
            guarded.requireEffects = true;
            engine.apply ({ guarded });
            expect (test::pumpUntil ([&]
            {
                const auto values = engine.readings();
                return values.size() == 1 && values.front().cable.requireEffects && values.front().inputPeak == 0.25f
                    && values.front().peak == 0;
            }, 2000), "No VST route: silence only when explicitly selected");
            for (const int workers : { 2, 4, 1 })
            {
                engine.apply ({ list.front() }, {}, { 1, workers, 500, workers });
                expect (test::pumpUntil ([&] { return static_cast<int> (engine.timing().workers) == workers; }, 2000));
                expect (peakIs (0.25f));
            }
            permit = false;
            expect (peakIs (0.0f));
            test::pumpMessages (200);
            expect (peakIs (0.0f));
        }
        const auto* capture = rings.front()->audio.data() + sar::cell;
        expect (std::all_of (capture, capture + ringBytes, [] (std::byte value) { return value == std::byte {}; }));

        beginTest ("Six and eight channels preserve PCM by index even above one mapping cell");
        for (const auto width : { 6u, 8u })
        {
            auto wide = list.front();
            wide.range.low = wide.range.high = { 192000, 32, width };
            const auto bytes = 3840 * width * 4;
            auto* audio = rings.front()->audio.data();
            for (unsigned byte = 0; byte < bytes; ++byte)
                audio[byte] = static_cast<std::byte> (byte % 251);
            {
                CableEngine engine (options.capturePrefix);
                engine.apply ({ wide });
                expect (test::pumpUntil ([&]
                {
                    const auto values = engine.readings();
                    return values.size() == 1 && values.front().stats.sinkChannels == width
                        && values.front().peak > 0 && values.front().inputPeak == values.front().peak;
                }, 2000));
                test::pumpMessages (100);
            }
            expect (std::memcmp (audio, audio + 3 * sar::cell, bytes) == 0);
            std::fill_n (audio, bytes, std::byte {});
            for (unsigned frame = 0; frame < 3840; ++frame)
            {
                sar::pack (audio + (frame * width + 2) * 4, 4, 0.5f);
                sar::pack (audio + (frame * width + 3) * 4, 4, 0.75f);
            }
            wide.downmix = true;
            CableEngine downmix (options.capturePrefix);
            downmix.apply ({ wide });
            expect (test::pumpUntil ([&]
            {
                const auto values = downmix.readings();
                if (values.empty()) return false;
                const auto& levels = values.front().stats.levels;
                const auto expected = width == 6 ? 0.14645f : 0.11327f;
                return std::abs (levels[0] - expected) < 0.0001f && levels[0] == levels[1]
                    && levels[2] == 0 && levels[3] == 0;
            }, 2000));
            wide.downmix = false;
            auto& weights = wide.matrix.emplace();
            weights[0][2] = 50;
            weights[0][3] = 50;
            weights[1][2] = -100;
            weights[1][3] = 100;
            downmix.apply ({ wide });
            expect (test::pumpUntil ([&]
            {
                const auto values = downmix.readings();
                if (values.empty()) return false;
                const auto& levels = values.front().stats.levels;
                return levels[0] == 0.625f && levels[1] == 0.25f && levels[2] == 0 && levels[3] == 0;
            }, 2000), "Sum and subtract two input channels");
        }

        beginTest ("The smallest PCM16 level is distinct from digital silence on both ends");
        std::fill_n (rings.front()->audio.data(), ringBytes, std::byte {});
        for (size_t offset = 0; offset < ringBytes; offset += sar::frameBytes)
            rings.front()->audio[offset] = std::byte { 1 };
        CableEngine quiet (options.capturePrefix);
        quiet.apply ({ list.front() });
        expect (test::pumpUntil ([&]
        {
            const auto values = quiet.readings();
            return values.size() == 1 && values.front().inputPeak == 1.0f / 32768 && values.front().peak == 1.0f / 32768;
        }, 2000));
    }

    void verifyCableOutput (const juce::File& savedGain)
    {
        beginTest ("A render VST processes the matching SAR pair once when Windows has no APO session");
        const test::TemporaryFolder folder;
        auto options = BackgroundAudio::testOptions (folder.path, juce::File (TEST_APP_PATH));
        test::Studio devices (firstMicrophone, speakers);
        options.devices = &devices;
        TestRegistry registry (options.captureSetup.folder, juce::String::toHexString (folder.path.hashCode64()));
        options.paths.root.createDirectory();
        options.startupFolder.createDirectory();
        std::vector<DirectDraft> drafts;
        if (DirectDrafts::load (savedGain, drafts) != DirectDrafts::Status::loaded || drafts.empty() || drafts[0].effects.empty())
            return expect (false);
        const DirectDraft output { EndpointDirection::render, { speakers, "Discord" }, {}, { drafts[0].effects.front() } };
        constexpr auto musicId = "{0.0.0.00000000}.{11111111-2222-3333-4444-555555555555}";
        registry.setNumber (TestRegistry::device (musicId), "DeviceState", 1);
        const DirectDraft musicOutput { EndpointDirection::render, { musicId, "Music" }, {}, { drafts[0].effects.front() } };
        expect (DirectDrafts::save (options.paths.directDrafts(), { output, musicOutput }, false).wasOk());
        const VirtualCable cable { "Discord", "66666666777788889999aaaaaaaaaaaa" };
        const VirtualCable music { "Music", "11111111222233334444555555555555", {},
                                   { { 32000, 16, 1 }, { 44100, 24, 1 } } };
        // Reverse the order to catch accidental binding by list position.
        expect (CableStore::save (options.paths.cables(), { music, cable }).wasOk());
        std::array<apo::Handle, 2> mappings;
        const auto preload = [&] (const VirtualCable& pair, apo::Handle& mapping, std::array<std::int16_t, 2> input)
        {
            const auto key = options.capturePrefix + "SAR-" + pair.id;
            mapping.reset (CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                               sizeof (sar::Section), key.toWideCharPointer()));
            std::unique_ptr<sar::Section, apo::ViewCloser> view (static_cast<sar::Section*> (
                MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (sar::Section))));
            if (view && pair.range.selected().bits == 24)
            {
                for (int i = 0; i < 882; ++i)
                    view->audio[i * 3 + 2] = std::byte { 0x10 }; // +0.125 in packed mono PCM24.
            }
            else if (view)
                for (int i = 0; i < 960; ++i)
                    std::memcpy (view->audio.data() + i * sar::frameBytes, input.data(), sar::frameBytes);
            return view;
        };
        const auto ring = preload (cable, mappings[0], { 8192, -4096 });
        const auto musicRing = preload (music, mappings[1], { -2048, 4096 });
        if (! ring || ! musicRing)
            return expect (false);

        AppController app (options);
        app.launch();
        auto& routes = app.directRoutes();
        if (routes.all().size() < 2)
            return expect (false, "Missing saved output");
        auto& route = *routes.all().front();
        routes.changeDevice (route, Action::install);
        expect (test::pumpUntil ([&] { return ! routes.isChangingSetup(); }, 5000));
        routes.showMeters (true);
        const auto gives = [&] (float level)
        {
            return test::pumpUntil ([&]
            {
                const auto* reading = app.cableReading (cable);
                return reading && reading->inputPeak == 0.25f && std::abs (reading->peak - level) < 0.0001f;
            }, 5000);
        };
        const auto processed = [&]
        {
            return gives (processedLevel) && route.metrics().contains ("SAR") && route.metrics().contains ("48000");
        };
        expect (processed(), "Stereo signal reaches the saved gain through SAR");
        expect (test::pumpUntil ([&]
        {
            const auto usage = route.hostUsage();
            return route.workerCpu() >= 0 && usage.pid && usage.pid != GetCurrentProcessId()
                && usage.cpu >= 0 && usage.residentMiB > 0;
        }, 5000), "Receive worker and shared process usage from the separate audio host");
        const auto checkTiming = [&] (double packetMs)
        {
            const auto stats = routes.summary();
            expect (stats.outputs == 1 && stats.longestPacketMs == packetMs && stats.maxTotalMs == 10 + stats.maxPluginMs);
        };
        checkTiming (5);
        route.setEffectsOn (false);
        expect (gives (0.25f), "Stopping effects leaves the cable connected");
        expect (test::pumpUntil ([&]
        {
            const auto* reading = app.cableReading (cable);
            return reading && ! reading->stats.vst && route.link() == CaptureHost::Link::waiting
                && routes.summary().maxTotalMs == 0;
        }, 3000), "Power off removes both SAR buffers");
        route.setEffectsOn (true);
        expect (processed());
        checkTiming (5);
        route.setAllBypassed (true);
        expect (gives (0.25f), "Bypassing the configured chain passes the original signal");
        route.setAllBypassed (false);
        expect (processed());
        auto& second = *routes.all()[1];
        routes.changeDevice (second, Action::install);
        expect (test::pumpUntil ([&] { return ! routes.isChangingSetup(); }, 5000));
        const auto musicProcessed = [&]
        {
            return test::pumpUntil ([&]
            {
                const auto* reading = app.cableReading (music);
                return reading && reading->inputPeak == 0.125f
                    && std::abs (reading->peak - processedLevel / 2) < 0.0001f
                    && second.metrics().contains ("SAR") && second.metrics().contains ("44100");
            }, 5000);
        };
        expect (musicProcessed() && processed(), "Each output processes its own cable");
        {
            Stream windows (options.capturePrefix, speakers);
            expect (windows.bridge && windows.gives (processedLevel), "Windows takes the chain");
            expect (gives (0.25f) && ! route.metrics().contains ("SAR"), "No second gain on the cable");
            expect (musicProcessed(), "Music remains processed through SAR while Discord uses Windows");
            expectEquals (routes.summary().outputs, 2);
            expectEquals (routes.summary().maxTotalMs, 10.0 + routes.summary().maxPluginMs);
            std::atomic_ref (musicRing->recording.generation).store (0u);
            expect (test::pumpUntil ([&] { return second.link() == CaptureHost::Link::waiting; }, 3000));
            checkTiming (10);
        }
        expect (processed(), "The cable resumes when Windows closes its session");
        checkTiming (5);
        // Freeze the receiver while VST is still active. Engine shutdown can write dry frames.
        test::pumpMessages (100);
        std::atomic_ref (ring->recording.generation).store (0u);
        expect (test::pumpUntil ([&] { return route.link() == CaptureHost::Link::waiting; }, 3000));
        int correct = 0;
        for (int i = 0; i < 960; ++i)
        {
            std::int16_t stereo[2];
            std::memcpy (stereo, ring->audio.data() + sar::cell + i * sar::frameBytes, sizeof (stereo));
            if (std::abs (stereo[0] / 32768.0f - processedLevel) < 0.0001f
                && std::abs (stereo[1] / 32768.0f + processedLevel / 2) < 0.0001f)
                ++correct;
        }
        expect (correct >= 480, "The receiver gets processed samples in both channels: " + juce::String (correct));
        std::atomic_ref (ring->recording.generation).store (3u);
        expect (processed(), "Reattaching the receiver resumes the chain");
        expect (routes.stopForExit (false) && gives (0.25f), "Stopping APO keeps a live cable playing the original signal");
        expect (routes.stopBackground());
    }

    void verifyBackground (const juce::File& savedGain)
    {
        beginTest ("The same background VST processes a stream across interface exit, reconnect and bypass");
        const test::TemporaryFolder folder;
        test::Studio original (firstMicrophone, speakers), devices (secondMicrophone, speakers);
        auto options = BackgroundAudio::testOptions (folder.path, juce::File (TEST_APP_PATH));
        options.devices = &original;
        TestRegistry registry (options.captureSetup.folder, juce::String::toHexString (folder.path.hashCode64()));
        options.paths.root.createDirectory();
        options.startupFolder.createDirectory();
        expect (savedGain.copyFileTo (options.paths.directDrafts()));
        Stream stream (options.capturePrefix, firstMicrophone);
        expect (stream.bridge != nullptr);
        if (! stream.bridge)
            return;
        const StartupEntry startup (options.startupFolder, options.executable, true, folder.path);
        {
            AppController app (options);
            app.launch();
            auto& routes = app.directRoutes();
            auto& route = *routes.all().front();
            app.chooseDevice (EndpointDirection::capture, { firstMicrophone, "Test", EndpointDirection::capture });
            const auto profile = app.createProfile ("Cable", route.chain().records(), AppController::ProfileUse::cable);
            expect (profile.isNotEmpty());
            expect (test::pumpUntil ([&] { return app.chain().size() == 1 && app.chain()[0].isLoaded(); }, 5000));
            if (app.chain().size() != 1 || ! app.chain()[0].isLoaded())
                return;
            app.openEditor (app.chain()[0].record.id);
            app.chain()[0].processor()->getParameters()[0]->setValueNotifyingHost (0.4f);
            expect (! startup.isEnabled());
            routes.changeDevice (route, Action::install);
            expect (test::pumpUntil ([&] { return ! routes.isChangingSetup(); }, 5000));
            expect (route.isEnabled() && startup.isEnabled());
            expect (app.loadsOnDemand() && ! app.chain()[0].isLoaded() && ! app.chain()[0].editorWindow,
                    "the stopped cable editor must not remain open on the same microphone");
            expect (test::pumpUntil ([&] { return route.link() == CaptureHost::Link::connected && route.chain()[0].isAvailable(); }, 5000));
            expect (route.status() == Status::ready, "Windows connected but has not sent any audio yet");
            routes.showMeters (true);
            expectEquals (route.outputPeak(), 0.0f);
            expect (stream.gives (processedLevel), "VST in a separate process");
            expect (test::pumpUntil ([&] { return std::abs (route.outputPeak() - processedLevel) < 0.0001f; }, 2000),
                    "the interface receives the peak from the engine");
            expect (test::pumpUntil ([&] { return route.outputPeak() == 0.0f; }, 2000), "idle packets do not replay a peak");
            routes.showMeters (false);
            test::pumpMessages (200);
            routes.showMeters (true);
            stream.send (0.125f);
            juce::Thread::sleep (180); // Miss several UI ticks while the separate engine processes one short burst.
            expect (test::pumpUntil ([&] { return std::abs (route.outputPeak() - processedLevel * 0.5f) < 0.0001f; }, 2000),
                    "the first peak after returning to the tab survives a delayed first paint");
            routes.showMeters (false);
            expect (test::pumpUntil ([&] { return route.status() == Status::running && routes.summary().activePlugins == 1; }, 5000));
            expect (! route.chain()[0].isLoaded() && route.metrics().contains ("48000"));
            const VirtualCable cable { "Music" };
            expect (app.saveCables ({ cable }).wasOk());
            expect (test::pumpUntil ([&]
            {
                const auto* reading = app.cableReading (cable);
                return reading && reading->state == CableEngine::State::simulated;
            }, 5000));
            expect (stream.gives (processedLevel) && startup.isEnabled());
            expect (app.saveCables ({}).wasOk());
            test::pumpMessages (300);
            expect (stream.gives (processedLevel) && startup.isEnabled() && ! app.cableReading (cable));
            stream.session.exchange()->lost.fetch_add (7);
            expect (stream.gives (processedLevel));
            expect (test::pumpUntil ([&] { return routes.summary().lost >= 7; }, 5000));
            routes.resetDropouts();
            expect (test::pumpUntil ([&] { return routes.summary().lost == 0; }, 5000));
            expect (stream.session.exchange()->lost.load() >= 7 && stream.session.exchange()->left == 0);
            stream.session.exchange()->lost.fetch_add (1);
            expect (stream.gives (processedLevel));
            expect (test::pumpUntil ([&] { return route.lostPackets() > 0 && route.lostPackets() < 7; }, 5000));
            verifyGuitarMix (app, stream);
            app.setVoice (firstMicrophone, { 80, 5, 2, true });
            expect (test::pumpUntil ([&]
            {
                stream.send (0.25f);
                return route.voiceStatus().speech && route.voiceStatus().delayMs > 80;
            }, 4000), "The background engine applies microphone speed and reports the queue");
            app.setVoice (firstMicrophone, { 100, 5, 2, true }, true);
            expect (test::pumpUntil ([&] { return route.voiceStatus().delayMs == 0; }, 2000));
        }
        options.devices = &devices;
        test::pumpMessages (700);
        expect (stream.session.exchange()->left == 0 && stream.gives (processedLevel), "no interface or tray");
        {
            AppController app (options);
            app.launch();
            auto& routes = app.directRoutes();
            auto& route = *routes.all().front();
            expect (! app.safeStartOffer() && stream.gives (processedLevel));
            expect (app.appSettings().voice (firstMicrophone) == VoiceSpeed::Options { 100, 5, 2, true },
                    "Reopening the window reconnects to the same live controls");
            expect (app.chain().size() == 1 && app.chain()[0].record.state != route.chain()[0].record.state,
                    "the last cable edit was saved separately");
            expect (test::pumpUntil ([&] { return route.chain()[0].isAvailable(); }, 5000));
            route.setAllBypassed (true);
            expect (stream.gives (0.25f));
            route.setAllBypassed (false);
            expect (stream.gives (processedLevel));
            const auto firstId = route.chain()[0].record.id;
            route.setBypassed (firstId, true);
            expect (stream.gives (0.25f));
            route.setUnloaded (firstId, true);
            expect (test::pumpUntil ([&] { return ! route.chain()[0].isAvailable(); }, 5000));
            expect (route.chain()[0].record.unloaded && stream.gives (0.25f));
            route.setBypassed (firstId, false);
            expect (stream.gives (processedLevel), "enable restores the saved gain in the engine");
            const auto plugin = route.chain()[0].record.plugin;
            route.addEffect (plugin, 1);
            expect (test::pumpUntil ([&] { return route.chain()[1].isAvailable() && routes.summary().activePlugins == 2; }, 5000));
            route.setBypassed (route.chain()[1].record.id, true);
            expect (stream.gives (processedLevel));
            route.setUnloaded (route.chain()[1].record.id, true);
            expect (test::pumpUntil ([&] { return ! route.chain()[1].isAvailable(); }, 5000));
            expect (stream.gives (processedLevel), "unloading another plugin keeps the first one active");
            route.setEffectsOn (false);
            expect (stream.gives (0.25f) && ! route.chain().isAllBypassed());
            routes.setEffectsStopped (true);
            expect (stream.gives (0.25f) && ! route.chain()[0].record.bypassed && route.chain()[1].record.bypassed);
        }
        expect (stream.session.exchange()->left == 0 && stream.gives (0.25f));
        {
            AppController app (options);
            app.launch();
            auto& routes = app.directRoutes();
            auto& route = *routes.all().front();
            expect (routes.areEffectsStopped() && route.chain().size() == 2 && stream.gives (0.25f));
            routes.setEffectsStopped (false);
            expect (! route.areEffectsOn() && stream.gives (0.25f));
            route.setEffectsOn (true);
            expect (stream.gives (processedLevel) && route.chain()[1].record.bypassed);
            expect (route.chain()[1].record.unloaded && ! route.chain()[1].isAvailable());
            route.setUnloaded (route.chain()[1].record.id, false);
            expect (test::pumpUntil ([&] { return route.chain()[1].isAvailable(); }, 5000));
            expect (route.chain()[1].record.bypassed && stream.gives (processedLevel));
            route.moveEffect (route.chain()[1].record.id, 0);
            expect (routes.save());
            route.removeEffect (route.chain()[0].record.id);
            expect (test::pumpUntil ([&] { return routes.summary().activePlugins == 1; }, 5000));
            expect (stream.gives (processedLevel));
            app.setMuted (true);
            expect (stream.gives (0.0f));
        }
        expect (stream.isSilentFor (1.2));
        {
            AppController app (options);
            app.launch();
            expect (app.appSettings().muted && stream.isSilentFor (0.5));
            app.setMuted (false);
            expect (stream.gives (processedLevel));
            bool quit = false;
            MainView view (app);
            choose (menus::tray (app, view, [] {}, [&] { quit = true; }), tr (Text::exitApo));
            expect (quit && ! options.paths.engineSession().existsAsFile());
            expect (startup.isEnabled() && stream.gives (0.25f));
        }
        beginTest ("The interface starts APO automatically with stale markers for both processes");
        expect (options.paths.session().replaceWithText (R"({"stage":"running"})"));
        expect (options.paths.engineSession().replaceWithText (R"({"stage":"running"})"));
        {
            AppController app (options);
            app.launch();
            expect (! app.safeStartOffer() && stream.gives (processedLevel));
            expect (app.appSettings().voice (firstMicrophone) == VoiceSpeed::Options { 100, 5, 2, false },
                    "A fresh engine keeps the values but starts with voice speed off");
            app.setVoice (firstMicrophone, {});
            expect (app.directRoutes().stopBackground());
        }
        beginTest ("A plugin interrupted in this logon waits for safe start; mute and resuming still work");
        SessionGuard (options.paths.engineSession()).enter ("loading", "test", "Test Gain");
        {
            AppController app (options);
            app.launch();
            auto& routes = app.directRoutes();
            expect (app.safeStartOffer().has_value() && stream.gives (0.25f));
            app.resolveSafeStart (AppController::SafeStartChoice::withoutPlugins);
            app.setMuted (true);
            expect (stream.gives (0.0f) && stream.isSilentFor (0.5));
            app.setMuted (false);
            expect (stream.gives (0.25f));
            app.runNoticeAction();
            expect (stream.gives (processedLevel));
            expect (routes.stopBackground());
        }
        beginTest ("Stop all also waits for an engine that is still starting");
        {
            AppController app (options);
            app.launch();
            expect (app.directRoutes().stopBackground());
            test::pumpMessages (700);
            expect (! options.paths.engineSession().existsAsFile() && stream.gives (0.25f));
        }
        beginTest ("Login starts the engine alone even after a plugin was interrupted in another logon");
        expect (options.paths.engineSession().replaceWithText (
            R"({"logon":"older","stage":"loading","effectId":"test","effectName":"Test Gain"})"));
        expect (options.startupFolder.getChildFile ("VST Connector APO.lnk").startAsProcess());
        expect (stream.gives (processedLevel));
        {
            SessionGuard loading (options.paths.engineSession());
            loading.enter ("loading", "test", "Test Gain");
            AppController app (options);
            app.launch();
            expect (! app.safeStartOffer(), "a live engine may still be loading a plugin when the interface opens");
            loading.settled();
            auto& routes = app.directRoutes();
            routes.all().front()->setEffectsOn (false);
            expect (stream.gives (0.25f));
            expect (routes.stopBackground());
        }
        beginTest ("Device power survives a full restart and does not prevent APO removal");
        {
            AppController app (options);
            app.launch();
            auto& routes = app.directRoutes();
            auto& route = *routes.all().front();
            expect (test::pumpUntil ([&] { return route.chain()[0].isAvailable(); }, 5000));
            expect (! route.areEffectsOn() && stream.gives (0.25f), "the device stays off after a full engine restart");
            beginTest ("A confirmed device move preserves the sleeping chain and its VST state in the engine");
            Stream destination (options.capturePrefix, secondMicrophone);
            DirectPage page (app, routes);
            page.setSize (1000, 500);
            page.refresh (true);
            std::function<void()> confirm;
            page.onQuestion = [&] (Text heading, const juce::String& text, Text action, std::function<void()> accept)
            {
                expect (heading == Text::moveApo && action == Text::moveApo);
                expect (text.contains (route.device().label) && text.contains (devices.mic.name));
                confirm = std::move (accept);
            };
            auto* uninstall = find (page, tr (Text::uninstallApo));
            DeviceBox* picker = nullptr;
            if (uninstall)
                for (auto* child : uninstall->getParentComponent()->getChildren())
                    if (auto* box = dynamic_cast<DeviceBox*> (child))
                        picker = box;
            expect (picker && picker->isEnabled() && destination.bridge);
            if (picker && destination.bridge)
            {
                const auto before = registry.content();
                const auto first = picker->getSelectedItemIndex();
                picker->setSelectedItemIndex (0, juce::sendNotificationSync);
                expect (confirm && picker->getSelectedItemIndex() == first && registry.content() == before);
                if (confirm)
                    confirm();
                expect (test::pumpUntil ([&] { return ! routes.isChangingSetup() && routes.uses (secondMicrophone); }, 5000));
                expect (! routes.uses (firstMicrophone) && ! route.areEffectsOn() && destination.gives (0.25f));
                route.setEffectsOn (true);
                page.refresh();
                expect (! picker->isEnabled() && destination.gives (processedLevel) && stream.gives (0.25f));
            }
            routes.disableAll();
            expect (test::pumpUntil ([&] { return ! routes.isChangingSetup() && ! options.paths.engineSession().existsAsFile(); }, 5000));
            expect (! startup.isEnabled() && ! routes.hasDevices() && stream.gives (0.25f));
            expect (test::pumpUntil ([&] { return ! app.loadsOnDemand() && app.chain().size() == 1 && app.chain()[0].isLoaded(); }, 5000),
                    "the cable profile loads again when APO releases the device");
        }
    }

    /** With a device that exists, but in a registry and with session names of the test's own. */
    void verifyIdleStatus()
    {
        beginTest ("An enabled microphone that nobody uses is ready, not stopped");
        const test::TemporaryFolder folder;
        TestRegistry registry (folder.path.getChildFile ("Program"));
        AppController controller ({ { folder.path.getChildFile ("data") }, folder.path.getChildFile ("startup"), juce::File (TEST_APP_PATH),
                                     60.0, registry.places, "Local\\VstcTest-" + juce::Uuid().toString() + "-" });
        controller.launch();
        const auto& devices = controller.endpoints().endpoints();
        const auto microphone = std::find_if (devices.begin(), devices.end(), [] (const auto& device) { return device.direction == EndpointDirection::capture; });
        if (microphone == devices.end())
        {
            logMessage ("Skipped: this computer has no microphone");
            return;
        }

        const auto id = microphone->id;
        registry.setNumber (TestRegistry::device (id), "DeviceState", 1);
        auto& route = controller.directRoutes().add (EndpointDirection::capture, { id, "Real" });
        expect (route.status() == Status::stopped);
        expectEquals (currentStatus (controller, "\n").text, tr (Text::stopped));
        expect (CaptureSetup (registry.places).change (id, true).kind == Kind::done);
        controller.directRoutes().refresh();
        expect (route.status() == Status::ready && currentStatus (controller, "\n").status == Status::ready);
        controller.setMuted (true);
        expect (route.status() == Status::muted);
        controller.setMuted (false);
        registry.setNumber ("Audio", "DisableProtectedAudioDG", 0);
        controller.directRoutes().refresh();
        expect (route.status() == Status::error, "Windows would not load the effect");
    }

    void choose (const juce::PopupMenu& menu, const juce::String& text)
    {
        for (juce::PopupMenu::MenuItemIterator item (menu, true); item.next();)
            if (item.getItem().text == text)
            {
                item.getItem().action();
                return;
            }
        expect (false, "not in the menu: " + text);
    }

    static float settledLevel (Stream& stream)
    {
        auto last = 0.0f;
        test::pumpUntil ([&] { return std::abs (std::exchange (last, stream.send (0.25f)) - last) < 1.0e-6f && last != 0.0f; }, 3000);
        return last;
    }

    float processedLevel = 0.0f;
};

CaptureTests captureTests;

} // namespace

void test::Studio::run (const juce::File& root, const std::function<void (const Studio&, const AppController::Options&)>& check)
{
    TestRegistry registry (root.getChildFile ("Program"));
    Studio devices (firstMicrophone, speakers);
    const auto prefix = "Local\\VstcStudio-" + juce::Uuid().toString() + "-";
    Stream microphone (prefix, devices.mic.id);
    devices.speak = [&] (int packets)
    {
        // Each language installs the APO again. Do not expect a reply from the previous host.
        if (! microphone.bridge)
            return false;
        microphone.startStream();
        const auto lost = microphone.session.exchange()->lost.load();
        const auto deadline = GetTickCount64() + 3000;
        for (int i = 0; i < packets; ++i)
        {
            microphone.send (0.25f);
            while (microphone.session.exchange()->state.load() != apo::Exchange::State::output)
            {
                if (GetTickCount64() >= deadline)
                    return false;
                juce::Thread::sleep (1);
            }
        }
        return microphone.session.exchange()->lost.load() == lost;
    };
    check (devices, { { root.getChildFile ("data") }, root.getChildFile ("startup"), juce::File (TEST_APP_PATH),
                      60.0, registry.places, prefix, &devices });
}
