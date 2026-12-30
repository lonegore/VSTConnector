#include "state/CableStore.h"
#include "state/AtomicFile.h"

namespace
{
constexpr auto format = "vst-connector-cables";
using Status = CableStore::Status;

constexpr int maxFileBytes = 512 * 1024;

bool validBindings (const CableStore::List& cables, const CableStore::Bindings& bindings)
{
    if (bindings.size() > 256)
        return false;
    juce::StringArray paths;
    for (const auto& b : bindings)
    {
        const auto key = (b.capture ? "i:" : "o:") + b.path;
        if (! juce::File::isAbsolutePath (b.path) || b.path.length() > 32767 || b.path.containsAnyOf ("\r\n")
            || paths.contains (key, true) || std::ranges::find (cables, b.id, &VirtualCable::id) == cables.end()
            || (b.previousId.isNotEmpty() && (b.previousId.length() != 32 || ! b.previousId.containsOnly ("0123456789abcdef"))))
            return false;
        paths.add (key);
    }
    return true;
}

Status readList (const juce::File& file, CableStore::List& cables, CableOptions* options, CableStore::Bindings* bindings)
{
    return file.getSize() > maxFileBytes ? Status::unreadable : CableStore::decode (file.loadFileAsString(), cables, options, bindings);
}
}

CableStore::Status CableStore::decode (const juce::String& text, List& cables, CableOptions* options, Bindings* bindings)
{
    juce::var root;
    if (text.getNumBytesAsUTF8() > maxFileBytes || juce::JSON::parse (text, root).failed() || ! root.isObject())
        return Status::unreadable;
    if (root["format"].toString() != format || ! root["version"].isInt() || static_cast<int> (root["version"]) != 1)
        return Status::unsupported;
    const auto* items = root["cables"].getArray();
    if (! items || items->size() > static_cast<int> (CableStore::limit))
        return Status::unreadable;
    CableStore::List result;
    CableOptions tuning;
    if (root.hasProperty ("engine"))
    {
        const auto& values = root["engine"];
        if (! values.isArray() || values.size() != 4 || ! values[0].isInt() || ! values[1].isInt()
            || ! values[2].isInt() || ! values[3].isInt())
            return Status::unreadable;
        tuning = { values[0], values[1], values[2], values[3] };
        if (root.hasProperty ("logLevel"))
        {
            if (! root["logLevel"].isInt()) return Status::unreadable;
            tuning.logLevel = root["logLevel"];
        }
        if (! tuning.valid())
            return Status::unreadable;
    }
    for (const auto& item : *items)
    {
        if (! item["name"].isString() || ! item["id"].isString())
            return Status::unreadable;
        result.push_back ({ item["name"].toString(), item["id"].toString() });
        if (item.hasProperty ("requireEffects"))
        {
            if (! item["requireEffects"].isBool())
                return Status::unreadable;
            result.back().requireEffects = item["requireEffects"];
        }
        if (item.hasProperty ("ppm"))
        {
            if (! item["ppm"].isInt())
                return Status::unreadable;
            result.back().ppm = item["ppm"];
        }
        if (item.hasProperty ("enabled"))
        {
            if (! item["enabled"].isBool())
                return Status::unreadable;
            result.back().enabled = static_cast<bool> (item["enabled"]);
        }
        if (item.hasProperty ("range") && ! result.back().readFormat (item["range"]))
            return Status::unreadable;
        if (item.hasProperty ("processing") && ! result.back().readProcessing (item["processing"]))
            return Status::unreadable;
        if (item.hasProperty ("mix") && ! result.back().readMix (item["mix"]))
            return Status::unreadable;
        if (item.hasProperty ("options") && ! result.back().readOptions (item["options"]))
            return Status::unreadable;
        if (item.hasProperty ("listen"))
        {
            if (! item["listen"].isBool())
                return Status::unreadable;
            result.back().listen = static_cast<bool> (item["listen"]);
        }
    }
    if (! CableStore::valid (result))
        return Status::unreadable;
    CableStore::Bindings routes;
    if (root.hasProperty ("outputs"))
    {
        const auto* outputs = root["outputs"].getArray();
        if (! outputs || outputs->size() > 256)
            return Status::unreadable;
        for (const auto& item : *outputs)
        {
            if (! item["path"].isString() || ! item["id"].isString()
                || (item.hasProperty ("previousId") && ! item["previousId"].isString()))
                return Status::unreadable;
            if (item.hasProperty ("capture") && ! item["capture"].isBool())
                return Status::unreadable;
            routes.push_back ({ item["path"].toString(), item["id"].toString(), item["previousId"].toString(),
                                static_cast<bool> (item["capture"]) });
        }
        if (! validBindings (result, routes))
            return Status::unreadable;
    }
    cables = std::move (result);
    if (bindings)
        *bindings = std::move (routes);
    if (options)
        *options = tuning;
    return Status::loaded;
}

juce::var VirtualCable::formatValues() const
{
    juce::Array<juce::var> values;
    for (auto bound : { range.low, range.high })
        for (auto value : { bound.hz, bound.bits, bound.count })
            values.add (static_cast<int> (value));
    return values;
}

bool VirtualCable::readFormat (const juce::var& values)
{
    if (! values.isArray() || values.size() != 6)
        return false;
    sar::FormatRange parsed;
    int i = 0;
    for (auto* bound : { &parsed.low, &parsed.high })
        for (auto* value : { &bound->hz, &bound->bits, &bound->count })
        {
            const auto& item = values[i++];
            if (! item.isInt() || static_cast<int> (item) <= 0)
                return false;
            *value = static_cast<unsigned> (static_cast<int> (item));
        }
    if (! parsed.valid())
        return false;
    range = parsed;
    return true;
}

juce::var VirtualCable::processingValues() const
{
    if (! processing)
        return {};
    return juce::Array<juce::var> { static_cast<int> (processing->hz), static_cast<int> (processing->bits),
                                    static_cast<int> (processing->count) };
}

bool VirtualCable::readProcessing (const juce::var& values)
{
    if (! values.isArray() || values.size() != 3 || ! values[0].isInt() || ! values[1].isInt() || ! values[2].isInt())
        return false;
    const sar::Format parsed { static_cast<unsigned> (static_cast<int> (values[0])),
                               static_cast<unsigned> (static_cast<int> (values[1])),
                               static_cast<unsigned> (static_cast<int> (values[2])) };
    if (! sar::FormatRange { parsed, range.selected() }.valid())
        return false;
    processing = parsed;
    return true;
}

juce::var VirtualCable::mixValues() const
{
    return juce::Array<juce::var> { mix.db, mix.balance, mix.mode, mix.muted };
}

bool VirtualCable::readMix (const juce::var& values)
{
    if (! values.isArray() || values.size() != 4 || ! values[0].isInt() || ! values[1].isInt()
        || ! values[2].isInt() || ! values[3].isBool())
        return false;
    const sar::Mix parsed { values[0], values[1], values[2], values[3] };
    if (! parsed.valid())
        return false;
    mix = parsed;
    return true;
}

juce::var VirtualCable::options() const
{
    juce::Array<juce::var> values { destination, bufferMs, downmix, autoClock };
    for (auto channel : channels)
        values.add (channel);
    if (isolatedProfile.isNotEmpty() || matrix)
        values.add (isolatedProfile);
    if (matrix)
    {
        juce::Array<juce::var> weights;
        for (const auto& row : *matrix)
            for (const auto weight : row) weights.add (weight);
        values.add (juce::var (weights));
    }
    return values;
}

bool VirtualCable::readOptions (const juce::var& values)
{
    if (! values.isArray() || values.size() < 12 || values.size() > 14 || ! values[0].isString() || ! values[1].isInt()
        || ! values[2].isBool() || ! values[3].isBool())
        return false;
    destination = values[0].toString();
    bufferMs = values[1];
    downmix = values[2];
    autoClock = values[3];
    if (values.size() >= 13 && ! values[12].isString())
        return false;
    isolatedProfile = values.size() >= 13 ? values[12].toString() : juce::String();
    matrix.reset();
    if (values.size() == 14)
    {
        const auto& weights = values[13];
        if (! weights.isArray() || weights.size() != 64) return false;
        int i = 0;
        for (auto& row : matrix.emplace())
            for (auto& weight : row)
            {
                if (! weights[i].isInt()) return false;
                weight = weights[i++];
                if (weight < -100 || weight > 100) return false;
            }
    }
    for (int i = 0; i < 8; ++i)
    {
        if (! values[4 + i].isInt())
            return false;
        channels[static_cast<size_t> (i)] = values[4 + i];
    }
    return true;
}

std::optional<sar::Endpoints> VirtualCable::endpoints() const
{
    if (id.length() != 32 || ! id.containsOnly ("0123456789abcdef") || juce::Uuid (id).isNull()
        || name.trim() != name || ! range.valid() || ! mix.valid() || ppm < -500 || ppm > 500
        || (destination.isNotEmpty() && destination != "*" && (! destination.startsWith ("{0.0.0.00000000}.{")
            || ! destination.endsWithChar ('}') || destination.length() != 55 || ! destination.containsOnly ("{}.0123456789abcdefABCDEF-")))
        || (bufferMs != 0 && bufferMs != 5 && bufferMs != 10 && bufferMs != 20 && bufferMs != 40)
        || range.selected().framesPerBlock (static_cast<unsigned> (bufferMs)) > 1024
        || std::ranges::any_of (channels, [] (int c) { return c < 0 || c > 8; })
        || (downmix && range.selected().count <= 2)
        || (matrix && (range.selected().count <= 2 || std::ranges::any_of (*matrix, [] (const auto& row)
            { return std::ranges::any_of (row, [] (int value) { return value < -100 || value > 100; }); })))
        || (isolatedProfile.isNotEmpty() && (isolatedProfile.length() != 36
            || ! isolatedProfile.containsOnly ("0123456789abcdef-") || juce::Uuid (isolatedProfile).isNull()
            || juce::Uuid (isolatedProfile).toDashedString() != isolatedProfile))
        || (range.selected().count > 2 && processing)
        || (processing && ! sar::FormatRange { *processing, range.selected() }.valid()))
        return std::nullopt;
    for (auto p = name.getCharPointer(); ! p.isEmpty();)
    {
        const auto c = p.getAndAdvance();
        if (c < 32 || (c >= 127 && c <= 159))
            return std::nullopt;
    }
    // Both Windows device lists show the same label. Only the stable ID identifies each end.
    const auto label = name.toWideCharPointer();
    auto pair = sar::Endpoints::make (("VstcOut" + id).toWideCharPointer(), ("VstcIn" + id).toWideCharPointer(), label, label);
    if (pair)
        pair->playback.channelCount = pair->recording.channelCount = range.selected().count;
    return pair;
}

bool CableStore::valid (const List& cables)
{
    if (cables.size() > limit)
        return false;
    juce::StringArray ids, names;
    for (const auto& cable : cables)
    {
        if (! cable.endpoints() || ids.contains (cable.id) || names.contains (cable.name, true))
            return false;
        ids.add (cable.id);
        names.add (cable.name);
    }
    return true;
}

CableStore::Status CableStore::load (const juce::File& file, List& cables, CableOptions* options, Bindings* bindings)
{
    const auto backup = backupOf (file);
    if (! file.exists() && ! backup.exists())
    {
        cables.clear();
        if (bindings)
            bindings->clear();
        if (options)
            *options = {};
        return Status::missing;
    }
    const auto status = readList (file, cables, options, bindings);
    if (status != Status::unreadable || ! backup.existsAsFile())
        return status;
    const auto fallback = readList (backup, cables, options, bindings);
    return fallback == Status::loaded ? Status::recovered : fallback;
}

std::optional<CableStore::Status> CableStore::loadWhenIdle (const juce::File& file, List& list, CableOptions* options, Bindings* bindings)
{
    // A rotating backup is not a request to disconnect the running devices.
    juce::InterProcessLock lock (lockName (file));
    if (! lock.enter (0))
        return std::nullopt;
    return load (file, list, options, bindings);
}

juce::Result CableStore::save (const juce::File& file, const List& cables, CableOptions tuning, const Bindings& bindings)
{
    if (! valid (cables) || ! tuning.valid() || ! validBindings (cables, bindings))
        return juce::Result::fail ("Invalid virtual cable list");
    List previous;
    const auto status = load (file, previous);
    if (status == Status::unsupported || status == Status::unreadable)
        return juce::Result::fail ("Cannot safely replace " + file.getFullPathName());
    const auto text = encode (cables, tuning, bindings);
    if (text.getNumBytesAsUTF8() > maxFileBytes)
        return juce::Result::fail ("Virtual cable configuration too large");
    return writeFileAtomically (file, text, status == Status::recovered);
}

juce::String CableStore::encode (const List& cables, CableOptions tuning, const Bindings& bindings)
{
    juce::Array<juce::var> items;
    for (const auto& cable : cables)
    {
        auto* item = new juce::DynamicObject();
        item->setProperty ("id", cable.id);
        item->setProperty ("name", cable.name);
        if (cable.requireEffects)
            item->setProperty ("requireEffects", true);
        if (cable.destination.isNotEmpty() || cable.bufferMs || cable.downmix || cable.autoClock || cable.isolatedProfile.isNotEmpty()
            || cable.matrix || cable.channels != std::array<int, 8> { 1, 2, 3, 4, 5, 6, 7, 8 })
            item->setProperty ("options", cable.options());
        if (cable.ppm)
            item->setProperty ("ppm", cable.ppm);
        if (! cable.enabled)
            item->setProperty ("enabled", false);
        if (cable.range != sar::FormatRange{})
            item->setProperty ("range", cable.formatValues());
        if (cable.processing)
            item->setProperty ("processing", cable.processingValues());
        if (cable.mix != sar::Mix {})
            item->setProperty ("mix", cable.mixValues());
        if (cable.listen)
            item->setProperty ("listen", *cable.listen);
        items.add (juce::var (item));
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("format", format);
    root->setProperty ("version", 1);
    if (tuning != CableOptions {})
        root->setProperty ("engine", juce::Array<juce::var> { tuning.priority, tuning.interval, tuning.timerUs, tuning.workers });
    if (tuning.logLevel)
        root->setProperty ("logLevel", tuning.logLevel);
    root->setProperty ("cables", items);
    if (! bindings.empty())
    {
        juce::Array<juce::var> outputs;
        for (const auto& binding : bindings)
        {
            auto* item = new juce::DynamicObject();
            item->setProperty ("path", binding.path);
            item->setProperty ("id", binding.id);
            if (binding.capture)
                item->setProperty ("capture", true);
            if (binding.previousId.isNotEmpty())
                item->setProperty ("previousId", binding.previousId);
            outputs.add (juce::var (item));
        }
        root->setProperty ("outputs", outputs);
    }
    return juce::JSON::toString (juce::var (root));
}
