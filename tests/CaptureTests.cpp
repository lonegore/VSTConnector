#include "CaptureTest.h"
#include "FakeAsio.h"
#include "app/AsioRoute.h"
#include "Studio.h"
#include "TestSupport.h"
#include "app/BackgroundAudio.h"
#include "effects/PlainEffect.h"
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
        verifyProtectedAudio();
        verifyForeignEffects();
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
        expect (voice.gives (0.0f) && voice.isSilentFor (1.2));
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
            choose (menus::tray (app, view, [] {}, [&] { quit = true; }), tr (Text::exitAll));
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
