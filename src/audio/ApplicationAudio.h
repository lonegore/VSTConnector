#pragma once

#include "app/AppPaths.h"
#include "audio/AppOutputs.h"
#include "audio/ProfileRecovery.h"
#include <juce_events/juce_events.h>

struct EffectRecord;
struct Endpoint;
class ApplicationAudio final : private juce::Timer
{
public:
    struct Rule
    {
        juce::String path, output, profile;
        bool enabled = false;
        bool automatic = false;
        bool sfx = false;
        bool bypassed = false;
        juce::StringArray others;
        static constexpr auto windowsDefault = "*";
        static Rule forNewApplication (const juce::String& path)
        {
            Rule rule;
            rule.path = path;
            rule.output = windowsDefault;
            rule.enabled = true;
            rule.sfx = true;
            return rule;
        }
        bool needsProfile() const { return sfx && profile.isEmpty(); }
        bool usesVoiceOutput() const { return automatic && ! sfx && appOutputs::communicationsOnly (path); }
        bool followsWindows() const { return output == windowsDefault; }
        juce::String resolveOutput (const std::vector<Endpoint>& devices) const;
        juce::String currentOutput() const;
        bool includes (const juce::String& exe) const { return path.equalsIgnoreCase (exe) || others.contains (exe, true); }
        juce::StringArray paths() const { auto all = others; all.insert (0, path); return all; }
        Rule individual (const juce::String& exe) const
        {
            return { exe, output, profile, enabled, automatic, sfx, bypassed };
        }
        bool operator== (const Rule&) const = default;
    };
    enum class State { off, starting, waiting, ambiguous, sameOutput, audible, playing, deviceError, profileError, failed, paused,
                       switching, routingConflict, bypassed, sinkError, linkError, ready,
                       sfxMissing, sfxAccess, sfxWaiting, sfxHost, sfxEmpty, sfxUnsupported,
                       sarMissing, sarInactive, sarVersion, sfxUnmatched, sfxOtherOutput, sfxNoPackets };
    static std::optional<State> sarProblem();
    struct SwitchTimeout
    {
        bool expired (State state, juce::uint64 now)
        {
            if (state != State::switching) deadline = 0;
            else if (! deadline) deadline = now + 3000;
            return deadline && now >= deadline;
        }
    private:
        juce::uint64 deadline = 0;
    };
    struct Reconnect
    {
        unsigned delay (State state, juce::uint64 now)
        {
            if (state == State::playing || state == State::ready)
            {
                if (! healthySince) healthySince = now;
                if (now - healthySince >= 60000) attempt = 0;
                return 0;
            }
            healthySince = 0;
            if (state != State::deviceError && state != State::sinkError && state != State::linkError)
                return 0;
            // A disconnected output may return long after the last backoff step.
            const auto& delays = sar::ProfileRecovery::delayMs;
            const auto ms = delays[attempt];
            if (attempt + 1 < delays.size()) ++attempt;
            return ms;
        }
    private:
        size_t attempt = 0;
        juce::uint64 healthySince = 0;
    };
    enum class VoiceOutput { none, communications, fallback };
    struct Reading
    {
        State state = State::off;
        float input = 0, output = 0;
        int dropouts = 0;
        unsigned editorHost = 0;
        VoiceOutput voiceOutput = VoiceOutput::none;
    };
    explicit ApplicationAudio (const AppPaths&);
    ~ApplicationAudio() override;
    std::function<bool()> pluginsPaused;
    std::function<void (const juce::String&)> onProfileEdit;
    const std::vector<Rule>& rules() const { return saved; }
    bool readable() const { return valid; }
    bool save (const Rule&, bool remove = false, const juce::String& previous = {});
    Reading read (const juce::String& path) const;
    Reading read (const Rule&) const;
    bool bypass (const Rule&, const juce::String& effect, bool value);
    bool openEditor (const Rule&, const juce::String& effect);
    bool collect (const Rule&, std::vector<EffectRecord>&, bool flush);
    void profileChanged (const Rule& source, const std::vector<EffectRecord>& previous,
                         const std::vector<EffectRecord>& effects, bool reload, bool local);
    static State check (const Rule&, const appOutputs::Session*, bool muted, const juce::String& sink = {});
    static VoiceOutput voiceOutputFor (const Rule&, const appOutputs::Session&, const juce::String& sink, VoiceOutput current);
    static bool decode (const juce::String&, std::vector<Rule>&);
    // Read without starting the session watcher or assigning any Windows outputs.
    static std::optional<Rule> streamRule (const AppPaths&, const juce::String& executable, const juce::String& endpoint);
    static constexpr auto command = "--app-audio";
    static int run (const juce::StringArray&, const AppPaths&);

private:
    void timerCallback() override;
    struct Worker;
    Worker* workerFor (const Rule&) const;
    juce::File file;
    std::vector<Rule> saved;
    bool valid;
    std::vector<std::unique_ptr<Worker>> workers;
};
