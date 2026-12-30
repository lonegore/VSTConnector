#include "audio/LiveProfile.h"
#include "app/Strings.h"
#include "state/ProfileStore.h"

namespace liveProfile
{
namespace
{
using Key = juce::uint64;
Key key (const juce::String& id) { return Key (id.hashCode64()) | (Key (1) << 63); }
constexpr size_t capacity = 4 * 1024 * 1024;
enum class Mode : int { unchanged = -1, active, bypassed, unloaded, loadBypassed };
struct Slot
{
    std::atomic<Key> effect {};
    std::atomic<Mode> mode { Mode::unchanged };
    std::atomic<DWORD> open {};
    unsigned size {}, version {};
};
}

struct Controls
{
    std::atomic<unsigned> revision {}, capture {}, complete {}, published {};
    std::atomic<DWORD> editor {};
    std::atomic<bool> all {}, error {};
    std::atomic<bool> russian {};
    Slot slots[512];
    std::atomic_flag busy {};
    std::byte states[capacity];

    Slot* find (Key id, bool create = false)
    {
        for (auto& s : slots)
        {
            if (s.effect == id) return &s;
            if (! s.effect)
            {
                if (! create) break;
                s.effect = id; // Only the UI allocates slots.
                return &s;
            }
        }
        return nullptr;
    }

    // Compact state snapshots on editor close / explicit save only, never on an audio thread.
    bool transfer (Slot& slot, juce::MemoryBlock& bytes, unsigned& version, bool write)
    {
        const auto deadline = GetTickCount64() + 50;
        while (busy.test_and_set())
        {
            if (GetTickCount64() >= deadline) return false;
            Sleep (1);
        }
        struct Unlock { std::atomic_flag& flag; ~Unlock() { flag.clear(); } } unlock { busy };
        size_t used = 0, offset = 0, old = 0;
        for (auto& s : slots)
        {
            const auto length = s.size;
            if (length > capacity - used) return false;
            if (&s == &slot) { offset = used; old = length; }
            used += length;
        }
        if (write)
        {
            const auto size = bytes.getSize();
            if (! size || size > capacity - (used - old)) return false;
            std::memmove (states + offset + size, states + offset + old, used - offset - old);
            std::memcpy (states + offset, bytes.getData(), size);
            slot.size = unsigned (size);
            version = ++slot.version;
        }
        else if (old && version != slot.version)
        {
            bytes = juce::MemoryBlock (states + offset, old);
            version = slot.version;
        }
        return true;
    }
};

Channel::Channel (const juce::String& name, bool create)
{
    const auto token = name + "-Live";
    mapping.reset (create ? CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof (Controls), token.toWideCharPointer())
                          : OpenFileMappingW (FILE_MAP_WRITE, FALSE, token.toWideCharPointer()));
    if (! mapping || (create && GetLastError() == ERROR_ALREADY_EXISTS)) return;
    data = static_cast<Controls*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (Controls)));
    if (create && data) new (data) Controls;
}

Channel::Channel (HANDLE inherited) : mapping (inherited)
{
    data = static_cast<Controls*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (Controls)));
}

Channel::~Channel() { if (data) UnmapViewOfFile (data); }
DWORD Channel::editing() const { return data->editor.load(); }
bool Channel::failed() const { return data->error.load(); }

bool Channel::bypass (const juce::String& id, bool value)
{
    if (id.isEmpty()) data->all = value;
    else if (auto* slot = data->find (key (id), true)) slot->mode = value ? Mode::bypassed : Mode::active;
    else return false;
    ++data->revision;
    return true;
}

bool Channel::unload (const juce::String& id, bool value)
{
    auto* slot = data->find (key (id), true);
    if (! slot) return false;
    slot->mode = value ? Mode::unloaded : Mode::loadBypassed;
    ++data->revision;
    return true;
}

bool Channel::apply (const EffectRecord& effect)
{
    auto* slot = data->find (key (effect.id), true);
    auto bytes = effect.state;
    unsigned version {};
    if (! slot || ! PluginHost::isKnownState (effect.plugin, bytes)
        || ! data->transfer (*slot, bytes, version, true)) return false;
    ++data->revision;
    return true;
}

bool Channel::open (const juce::String& id, DWORD host)
{
    if (! host || host == ASFW_ANY || id.isEmpty()) return false;
    auto* slot = data->find (key (id), true);
    if (! slot) return false;
    AllowSetForegroundWindow (host);
    data->russian = currentLanguage() == Language::russian;
    data->editor = host;
    slot->open = host;
    ++data->revision;
    return true;
}

bool Channel::changed() const { return data->published != collected; }

bool Channel::collect (std::vector<EffectRecord>& records, bool flush)
{
    if (flush && editing())
    {
        DWORD pid = editing();
        sar::Handle host (OpenProcess (SYNCHRONIZE, FALSE, pid));
        if ((! host && GetLastError() == ERROR_INVALID_PARAMETER)
            || (host && WaitForSingleObject (host.get(), 0) == WAIT_OBJECT_0))
            data->editor.compare_exchange_strong (pid, 0);
        const auto ticket = ++data->capture;
        const auto deadline = GetTickCount64() + 1500;
        while (editing() && data->complete != ticket && GetTickCount64() < deadline) Sleep (5);
        if (editing() && data->complete != ticket) return false;
    }
    if (failed()) return false;
    if (! changed()) return true;
    const auto version = data->published.load();
    for (auto& effect : records)
        if (auto* s = data->find (key (effect.id)))
        {
            juce::MemoryBlock bytes;
            unsigned serial {};
            if (! data->transfer (*s, bytes, serial, false)) return false;
            if (bytes.isEmpty() || bytes == effect.state) continue;
            if (! PluginHost::isKnownState (effect.plugin, bytes)) return false;
            effect.state = std::move (bytes);
            effect.verifyState = false;
        }
    collected = version;
    return true;
}

Host::Host (ChainRunner& runner, Channel& channel) : engine (runner), controls (*channel.data), rack (engine)
{
    rack.onEditorClosed = [this]
    {
        capture();
        // Another row may have published this effect while its editor was open.
        revision = controls.revision.load() - 1;
    };
}

bool Host::load (const AppPaths& paths, const juce::String& profile, int frames)
{
    Profile saved;
    juce::String warning;
    if (ProfileStore (paths.profiles()).load (profile, saved, warning).failed() || saved.id != profile) return false;
    catalog = PluginCatalog::load (paths.catalog());
    for (const auto& effect : saved.effects) keys.push_back (key (effect.id));
    applied.resize (keys.size());
    if (! rack.setRecords (std::move (saved.effects))) return false;
    rack.prepare (48000, frames);
    for (int i = 0; i < rack.size(); ++i)
        if (! rack[i].record.bypassed && ! rack[i].record.unloaded && ! ensureLoaded (i)) return false;
    update();
    return true;
}

bool Host::ensureLoaded (int index)
{
    const auto& fx = rack[index];
    if (fx.isLoaded()) return true;
    const auto* plugin = catalog.resolve (fx.record.plugin);
    if (! plugin || fx.record.suspended || (! fx.record.state.isEmpty()
        && ! PluginHost::isKnownState (*plugin, fx.record.state))) return false;
    rack.reload (fx.record.id, *plugin);
    return fx.isLoaded() && fx.problem.isEmpty();
}

void Host::reset()
{
    for (int i = 0; i < rack.size(); ++i)
        if (auto* p = rack[i].processor()) p->reset();
}

void Host::capture()
{
    const auto ticket = controls.capture.load();
    bool changed = false;
    if (! rack.captureApplicationEditors ([&] (const EffectRecord& record)
    {
        auto* slot = controls.find (key (record.id));
        auto bytes = record.state;
        if (! slot || ! controls.transfer (*slot, bytes, applied[size_t (rack.indexOf (record.id))], true))
            controls.error = true;
        else changed = true;
    })) controls.error = true;
    if (changed) { ++controls.revision; ++controls.published; }
    bool open = false;
    for (int i = 0; i < rack.size(); ++i)
        open |= rack[i].editorWindow != nullptr;
    if (! open && std::ranges::none_of (controls.slots, [] (const Slot& s) { return s.open == GetCurrentProcessId(); }))
    {
        DWORD mine = GetCurrentProcessId();
        controls.editor.compare_exchange_strong (mine, 0);
    }
    controls.complete = ticket;
}

void Host::release()
{
    if (controls.editor == GetCurrentProcessId())
    {
        capture();
        controls.editor = 0;
    }
    rack.release();
}

void Host::update()
{
    const auto pid = GetCurrentProcessId();
    if (controls.editor == pid && captured != controls.capture)
    {
        captured = controls.capture;
        capture();
    }
    const auto next = controls.revision.load();
    if (next == revision) return;
    revision = next;
    if (! rack.setAllBypassed (controls.all)) controls.error = true;
    for (int i = 0; i < rack.size(); ++i)
    {
        auto* s = controls.find (keys[size_t (i)]);
        if (! s) continue;
        const auto& fx = rack[i];
        const auto mode = s->mode.load();
        DWORD requested = pid;
        const bool open = s->open.compare_exchange_strong (requested, 0);
        if (mode == Mode::unloaded)
        {
            if (! fx.record.unloaded)
            {
                if (! rack.setBypassed (fx.record.id, true)) { controls.error = true; continue; }
                const bool editing = fx.editorWindow != nullptr;
                if (editing) capture();
                if (controls.error || ! rack.setUnloaded (fx.record.id, true)) { controls.error = true; continue; }
                applied[size_t (i)] = 0;
                if (editing || open) capture();
            }
            continue;
        }
        if ((open || mode == Mode::active || mode == Mode::loadBypassed) && ! ensureLoaded (i))
        {
            controls.error = true;
            if (open) controls.editor = 0;
            continue;
        }
        if (mode != Mode::unchanged && ! rack.setBypassed (fx.record.id, mode != Mode::active)) controls.error = true;
        if (fx.isLoaded() && ! fx.editorWindow)
        {
            juce::MemoryBlock bytes;
            if (! controls.transfer (*s, bytes, applied[size_t (i)], false)) revision = next - 1;
            else if (! bytes.isEmpty() && PluginHost::isKnownState (fx.record.plugin, bytes))
                if (! engine.editChain ([&] (EffectChain&)
                    {
                        fx.processor()->setStateInformation (bytes.getData(), int (bytes.getSize()));
                        fx.processor()->reset();
                    })) controls.error = true;
        }
        if (open)
        {
            setCurrentLanguage (controls.russian ? Language::russian : Language::english);
            if (! rack.openApplicationEditor (fx.record.id))
            {
                controls.editor = 0;
                controls.error = true;
            }
            else fx.editorWindow->setLookAndFeel (&look);
        }
    }
}
}
