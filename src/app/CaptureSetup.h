#pragma once

#include <juce_core/juce_core.h>

#include <functional>
#include <optional>

struct HKEY__;
namespace streamAudio { struct OutputCheck; }

/** Puts our effect into the signal path of one audio device and takes it out again.

    An explicit replacement can first save and detach Equalizer APO's legacy pair on one device.
    Compatible playback devices can also share their existing endpoint effect list. Removing
    the effect deletes exactly those values, unless someone else has changed them meanwhile. To let Windows load
    the unsigned DLL, enabling APO or SFX also turns off the Protected Audio check for the whole system, keeping the
    previous setting and restoring it when the last effect is removed. Nothing else is ever overwritten and no
    permission is changed.
*/
class CaptureSetup
{
public:
    /** Tests use a branch of their own. Without a hive nothing is installed and nothing can be. */
    struct Places
    {
        HKEY__* hive = nullptr;
        juce::String devices;  // the capture devices of Windows
        juce::String audio;    // the settings of the audio service
        juce::String classes;  // registered components
        juce::String own;      // what we have enabled, read by the APO
        juce::File folder;     // for the DLL; must not be writable for ordinary users
        bool needsElevation = false;
        std::function<bool (const juce::String& endpointId)> restartDevice;
        juce::String outputs;
        std::function<bool (const juce::String& endpointId, bool enabled)> setEndpointEnabled;
        std::function<juce::uint32 (const juce::String&)> checkStream;
        std::function<juce::uint32()> restartAudio;
        std::function<streamAudio::OutputCheck (const juce::String&)> verifyEffect;

        static Places ofWindows();
        const juce::String& rootFor (const juce::String& id) const;
    };

    enum class Obstacle
    {
        none,
        unknownDevice,
        occupied,       // another effect works in the same place
        effectsOff      // the user has switched off the effects of this device
    };

    enum class Action { install, uninstall, replaceEqualizer, restartEndpoint, move, restartAudio, streamOn, streamOff, streamOnWithEffects,
                        streamCreate, streamCreateWithEffects, streamSingle, streamComposite, streamLegacy, restoreLegacy,
                        joinOutput, joinOutputWithEffects };
    enum class Trial { none, composite, compositeWithLegacy, single, legacy };
    Trial streamTrial (const juce::String& endpointId) const;
    juce::String streamReport (const juce::String& endpointId) const;
    enum class StreamState { unsupported, protectedAudio, available, installed, outdated, effectsOff, installedEffectsOff, empty, emptyEffectsOff };
    StreamState streamState (const juce::String& endpointId) const;
    static std::optional<Action> streamConnection (StreamState state)
    {
        if (state == StreamState::available || state == StreamState::protectedAudio) return Action::streamOn;
        if (state == StreamState::effectsOff || state == StreamState::installedEffectsOff) return Action::streamOnWithEffects;
        if (state == StreamState::empty) return Action::streamCreate;
        if (state == StreamState::emptyEffectsOff) return Action::streamCreateWithEffects;
        return {};
    }

    struct State
    {
        bool enabled = false;   // by the user, until they disable it again
        bool installed = false; // the device uses the effect. Windows or a driver can reset its settings
        bool outdated = false;  // enabled, but not installed or by another version or for another user
        Obstacle obstacle = Obstacle::none;
        juce::String conflictingEffects;
        juce::File replaceableEqualizer;
        std::optional<Action> joinOutput;
        bool compositeOutput = false;
    };

    struct Outcome
    {
        enum class Kind { done, reconnect, cancelled, blocked, failed };
        Kind kind = Kind::done;
        juce::uint32 code = 0; // a Windows error, or the obstacle

        int toExitCode() const noexcept { return static_cast<int> (kind) + 16 * static_cast<int> (code & 0xffffff); }
        static Outcome fromExitCode (juce::uint32 value) noexcept { return { static_cast<Kind> (value % 16), value / 16 }; }
    };

    /** The DLL is a resource of the program. Tests supply their own bytes. */
    explicit CaptureSetup (Places places, juce::MemoryBlock dll = embeddedDll());

    State state (const juce::String& endpointId) const;
    juce::String installedBuild() const;
    // Observed on both capture and render when the shared audio graph could no longer be opened.
    static constexpr juce::uint32 graphFailure = 0x887c003a;
    juce::uint32 checkStream (const juce::String& endpointId) const;

    struct Microphone
    {
        juce::String id, name;
        bool isOurs = false; // enabled by the current user
    };

    /** All that are enabled, also absent ones and those that no chain mentions. */
    std::vector<Microphone> enabled() const;

    /** Changes the system and lets Windows open the devices again. With places that need it, this asks for
        administrator rights and waits for a second instance of the program. Not on the message thread.
        The task does not refer to this object. The program may end meanwhile; the second instance finishes its work. */
    std::function<Outcome()> changeTask (const juce::StringArray& endpointIds, Action) const;
    Outcome change (const juce::String& endpointId, bool install) const
    {
        return changeTask (juce::StringArray (endpointId), install ? Action::install : Action::uninstall)();
    }

    /** That second instance: --capture-setup on|off|replace-equalizer|restart|move|restart-audio <user> <endpoint>... */
    static constexpr auto commandLineSwitch = "--capture-setup";
    static int runSetup (const juce::StringArray& arguments);

    static juce::String currentUser(); // the SID

private:
    static juce::MemoryBlock embeddedDll();
    struct OutputRefresh;
    Outcome joinOutput (const juce::String&, const juce::String& user, Action) const;
    Outcome changeStream (const juce::String&, Action) const;
    Outcome selectStream (const juce::String&) const;
    Outcome changeDirectly (const juce::StringArray& endpointIds, Action, const juce::String& user) const;
    Outcome move (const juce::String& from, const juce::String& to, const juce::String& user) const;
    Outcome install (const juce::String& endpointId, const juce::String& user, bool replaceEqualizer, void* transaction = nullptr) const;
    juce::uint32 remove (const juce::String& endpointId, void* transaction = nullptr) const;
    bool isActive (const juce::String& endpointId) const;
    Outcome restartEndpoint (const juce::String& endpointId) const;
    juce::uint32 registerDll() const;
    juce::uint32 disableProtectedAudio (std::function<juce::uint32()>* undo = nullptr) const;
    juce::uint32 restoreProtectedAudio() const;
    juce::uint32 unregisterUnused() const;
    bool classesInUse (juce::StringArray& result) const;
    juce::File dllOf (const juce::String& classId) const;
    juce::File equalizerDll() const;
    bool isCurrent (const juce::File& file) const;
    bool discard (const juce::File& oldDll, bool uninstalling) const;

    Places places;
    juce::MemoryBlock dll;
    juce::String currentClass;
    bool streamDll = false;
};
