#include "CaptureTest.h"
#include "Studio.h"
#include "TestSupport.h"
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
    explicit TestRegistry (const juce::File& folder) : root ("Software\\VstcTest-" + juce::Uuid().toString())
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
            bridge = std::make_unique<apo::CaptureBridge> (*session.exchange(), format, session.requestEvent());
    }

    /** The loudness of the answer to a steady signal. */
    float send (float level)
    {
        std::vector<float> samples (format.maxFrames, level);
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
            if (send (0.25f) != 0.0f)
                return false;
            if (packet % 20 == 0)
                test::pumpMessages (5);
        }
        return true;
    }

    static constexpr apo::BlockFormat format { 480, 1, 48000 };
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
        verifyUpdates();
        verifyRefusals();
        verifyLostNotes();
        verifyRecovery();
        verifyExitDuringSetup();
        verifyPage();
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
            occupied.setText (occupied.effects (firstMicrophone), effectName + juce::String (number), foreign);
            const auto untouched = occupied.content();
            const auto outcome = other.change (firstMicrophone, true);
            expect (outcome.kind == Kind::blocked && static_cast<Obstacle> (outcome.code) == Obstacle::occupied);
            expect (occupied.content() == untouched && ! occupied.places.folder.exists() && occupied.restarts == 0);
        }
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
        expect (next.state (firstMicrophone).installed && next.state (firstMicrophone).outdated);
        expect (next.change (firstMicrophone, true).kind == Kind::done && ! next.state (firstMicrophone).outdated);
        expect (classOf (firstMicrophone) != oldClass, "Windows would keep using the old file");
        expect (classOf (secondMicrophone) == oldClass && next.state (secondMicrophone).outdated && ! previous.state (secondMicrophone).outdated);
        expect (next.change (secondMicrophone, true).kind == Kind::done);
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
        expect (controller.notice().has_value(), "the user is told");
        if (routes.all().empty())
            return;
        const auto& route = *routes.all().front();
        expectEquals (route.device().label, juce::String ("Test Microphone"));
        Stream stream (prefix, firstMicrophone);
        expect (stream.gives (0.25f) && route.status() == Status::running);

        beginTest ("The user hears about a microphone whose settings Windows has reset");
        stream.session.close();
        expect (test::pumpUntil ([&] { return route.link() == CaptureHost::Link::waiting; }, 5000));
        controller.dismissNotice();
        registry.remove (registry.effects (firstMicrophone));
        routes.refresh();
        expect (controller.notice().has_value() && controller.notice()->isError);
        controller.dismissNotice();
        routes.refresh();
        expect (! controller.notice().has_value(), "once is enough");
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
        expect (! controller.notice().has_value());
        registry.setText (registry.effects (firstMicrophone), effectName + juce::String ("7"), "{564DCB87-CD1F-4AC3-A040-000000000001}"); // another build
        routes.refresh();
        page.refresh();
        expect (controller.notice().has_value() && find (page, tr (Text::captureRepair)) != nullptr, "the page shows the notice too");
        controller.runNoticeAction();
        expect (test::pumpUntil (isDone, 5000));
        expect (! route.needsRepair() && ! controller.notice().has_value());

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
        press (Text::captureDisableAll);
        expectEquals (routes.namesEnabled().size(), 2, "nothing happens before the answer");
        press (Text::captureDisable);
        expect (test::pumpUntil (isDone, 5000));
        expect (routes.namesEnabled().isEmpty() && ! registry.places.folder.exists() && ! route.isEnabled());
        expectEquals (routes.all().size(), size_t { 1 }, "the chain stays");
        expect (route.link() == CaptureHost::Link::off);

        beginTest ("One refused microphone does not hold up the others; an absent one is not restarted");
        registry.setText (registry.effects (firstMicrophone), effectName + juce::String ("7"), foreign);
        registry.setNumber (TestRegistry::device (secondMicrophone), "DeviceState", 0x10000004);
        const auto restarts = registry.restarts;
        const auto outcome = setup.changeTask ({ firstMicrophone, secondMicrophone }, true)();
        expect (outcome.kind == Kind::blocked && setup.state (secondMicrophone).installed && ! setup.state (firstMicrophone).enabled);
        expectEquals (registry.restarts, restarts);
        expect (setup.change (secondMicrophone, false).kind == Kind::done);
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
        routes.setEnabled (routes.add (EndpointDirection::capture, { firstMicrophone, "Test" }), true);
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
        page.onQuestion = [&] (Text heading, const juce::String& text, Text, std::function<void()> action)
        {
            question = heading;
            expect (text.contains ("Test microphone"));
            accept = std::move (action);
        };
        page.setSize (1000, 500);
        page.refresh (true);
        auto* button = find (page, tr (Text::captureUpdate)); // the test DLL is not the one in this program
        expect (button != nullptr && route.setup().installed && route.setup().outdated);
        if (button == nullptr)
            return;

        button->onClick();
        expect (question == Text::captureEnable && accept != nullptr && route.setup().installed, "nothing happens before the answer");
        setup.change (firstMicrophone, false);
        routes.refresh();
        expectEquals (button->getButtonText(), tr (Text::captureEnable));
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
            controller.dismissNotice();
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
            controller.setMuted (true);
            expect (stream.gives (0.0f) && music.gives (0.25f));
            controller.setMuted (false);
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
    check (devices, { { root.getChildFile ("data") }, root.getChildFile ("startup"), juce::File (TEST_APP_PATH),
                      60.0, registry.places, prefix, &devices });
}
