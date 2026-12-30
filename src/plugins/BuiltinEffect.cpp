#include "plugins/BuiltinEffect.h"
#include "app/Strings.h"
#include <juce_dsp/juce_dsp.h>

namespace
{
using Settings = BuiltinEffect::Settings;

bool valid (Settings p)
{
    switch (p.kind)
    {
        case BuiltinEffect::compressor:
        {
            const auto& d = p.dynamics;
            return p.first >= 0 && p.first <= 100 && (p.second == 0 || p.second == 1) && ! p.third
                && (d == BuiltinEffect::Compression {} || (d[0] >= -6000 && d[0] <= 0 && d[1] >= 100 && d[1] <= 2000
                    && d[2] >= 1 && d[2] <= 2000 && d[3] >= 1 && d[3] <= 2000
                    && std::abs (d[4]) <= 2400 && (d[5] == 0 || (d[5] >= 20 && d[5] <= 2000))));
        }
        case BuiltinEffect::equalizer:  return std::abs (p.first) <= 12 && std::abs (p.second) <= 12 && std::abs (p.third) <= 12
            && p.cuts <= 3 && std::ranges::all_of (p.hz, [] (auto hz) { return hz >= 20 && hz <= 20000; });
        case BuiltinEffect::limiter:    return p.first >= -30 && p.first <= 0 && ! p.second && ! p.third;
    }
    return false;
}

void appendValues (juce::MemoryBlock& state, Settings p, bool extended)
{
    const int8_t values[] { p.kind, p.first, p.second, p.third };
    state.append (values, sizeof (values));
    if (! extended) return;
    juce::MemoryOutputStream out (state, true);
    if (p.kind == BuiltinEffect::compressor)
        for (const auto v : p.dynamics) out.writeShort (v);
    else
    {
        for (const auto hz : p.hz) out.writeShort (short (hz));
        out.writeByte (char (p.cuts));
    }
}

bool readValues (const int8_t* raw, bool extended, Settings& p)
{
    p = { BuiltinEffect::Kind (raw[0]), raw[1], raw[2], raw[3] };
    if (extended && p.kind == BuiltinEffect::compressor)
    {
        for (size_t i = 0; i < p.dynamics.size(); ++i)
            p.dynamics[i] = int16_t (juce::ByteOrder::littleEndianShort (raw + 4 + 2 * i));
    }
    else if (extended)
    {
        for (size_t i = 0; i < p.hz.size(); ++i)
            p.hz[i] = juce::ByteOrder::littleEndianShort (raw + 4 + 2 * i);
        p.cuts = uint8_t (raw[14]);
        if (p.kind != BuiltinEffect::equalizer && (p.hz != Settings {}.hz || p.cuts)) return false;
    }
    return valid (p);
}

bool decode (const void* data, int bytes, Settings& p, BuiltinEffect::Selection& selected)
{
    if (! data) return false;
    const auto* raw = static_cast<const int8_t*> (data);
    if (bytes == 8 && ! std::memcmp (raw, "VCF1", 4)) return readValues (raw + 4, false, p);
    if (bytes == 19 && ! std::memcmp (raw, "VCF2", 4) && raw[4] == BuiltinEffect::equalizer)
        return readValues (raw + 4, true, p);
    if (bytes == 20 && ! std::memcmp (raw, "VCF2", 4) && raw[4] == BuiltinEffect::compressor)
        return readValues (raw + 4, true, p);
    // VCF3: two full settings records of the same kind, then the library UUID.
    if ((bytes != 50 && bytes != 52) || std::memcmp (raw, "VCF3", 4)) return false;
    const int size = raw[4] == BuiltinEffect::compressor ? 16 : 15;
    if (bytes != 20 + 2 * size || ! readValues (raw + 4, true, p)) return false;
    const auto* manual = raw + 4 + size;
    if (manual[0] != 0)
    {
        if (manual[0] != p.kind || ! readValues (manual, true, selected.manual)) return false;
    }
    else if (! std::all_of (manual, manual + size, [] (auto b) { return b == 0; })) return false;
    selected.id = juce::Uuid (static_cast<const uint8_t*> (data) + bytes - 16);
    return true;
}

void publishPeak (std::atomic<float>& destination, float value)
{
    auto old = destination.load (std::memory_order_relaxed);
    while (old < value && ! destination.compare_exchange_weak (old, value, std::memory_order_relaxed)) {}
}
}

const std::array<juce::PluginDescription, 3>& BuiltinEffect::list()
{
    static const auto plugins = []
    {
        std::array<juce::PluginDescription, 3> result;
        constexpr const char* names[] { "Compressor", "Equalizer", "Limiter" };
        for (int i = 0; i < 3; ++i)
        {
            auto& d = result[i];
            d.name = d.descriptiveName = names[i];
            d.manufacturerName = "VST Connector";
            d.pluginFormatName = format;
            d.fileOrIdentifier = "vstc:" + d.name.toLowerCase();
            d.version = "1";
            d.uniqueId = i + 1;
            d.numInputChannels = d.numOutputChannels = 2;
        }
        return result;
    }();
    return plugins;
}

const juce::PluginDescription* BuiltinEffect::resolve (const juce::PluginDescription& d)
{
    if (d.pluginFormatName == format)
        for (const auto& plugin : list())
            if (plugin.uniqueId == d.uniqueId && plugin.fileOrIdentifier == d.fileOrIdentifier)
                return &plugin;
    return nullptr;
}

juce::String BuiltinEffect::name (Kind type)
{
    return tr (type == compressor ? Text::compressor : type == equalizer ? Text::equalizer : Text::limiter);
}

BuiltinEffect::Settings BuiltinEffect::defaults (Kind type)
{
    if (type == compressor) return { type, 55, 1 };
    if (type == limiter) return { type, -3 };
    return { type, 0 };
}

BuiltinEffect::Compression BuiltinEffect::simpleCompression (int amount, bool compensate)
{
    return { int16_t (-36 * amount), int16_t (100 + 5 * amount), 40, 120, int16_t (compensate ? 6 * amount : 0), 0 };
}

BuiltinEffect::BuiltinEffect (Kind type)
    : AudioPluginInstance (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo(), true)
                                            .withOutput ("Out", juce::AudioChannelSet::stereo(), true)),
      kind (type)
{
    store (defaults (type));
    if (kind == equalizer) spectrum = std::make_unique<SpectrumFrame[]> (fifo.getTotalSize());
}

bool BuiltinEffect::isBusesLayoutSupported (const BusesLayout& layout) const
{
    const auto& input = layout.getMainInputChannelSet();
    return input == layout.getMainOutputChannelSet() && input.size() >= 1 && input.size() <= 8;
}

BuiltinEffect::Settings BuiltinEffect::settings() const
{
    const auto p = levels.load();
    Settings result { kind, p.first, p.second, p.third };
    result.cuts = p.cuts;
    if (kind == equalizer)
        for (size_t i = 0; i < frequencies.size(); ++i)
            result.hz[i] = frequencies[i].load (std::memory_order_relaxed);
    if (kind == compressor)
        for (size_t i = 0; i < dynamics.size(); ++i)
            result.dynamics[i] = dynamics[i].load (std::memory_order_relaxed);
    return result;
}

void BuiltinEffect::store (const Settings& p)
{
    if (kind == equalizer)
        for (size_t i = 0; i < frequencies.size(); ++i)
            frequencies[i].store (p.hz[i], std::memory_order_relaxed);
    if (kind == compressor)
        for (size_t i = 0; i < dynamics.size(); ++i)
            dynamics[i].store (p.dynamics[i], std::memory_order_relaxed);
    levels.store ({ p.first, p.second, p.third, p.cuts });
}

void BuiltinEffect::change (Settings next)
{
    choose (next, { next, selection.id });
}

void BuiltinEffect::choose (Settings next, Selection selected)
{
    if (next.kind != kind || ! valid (next) || (next == settings() && selected == selection)) return;
    selection = selected;
    store (next);
    updateHostDisplay (ChangeDetails().withNonParameterStateChanged (true));
}

juce::MemoryBlock BuiltinEffect::encodeSettings (Settings p)
{
    const auto extended = p.detailed() || (p.kind == equalizer && (p.hz != defaults (p.kind).hz || p.cuts));
    juce::MemoryBlock state (extended ? "VCF2" : "VCF1", 4);
    appendValues (state, p, extended);
    return state;
}

bool BuiltinEffect::decodeSettings (const juce::MemoryBlock& state, Settings& p)
{
    Selection unused;
    return state.getSize() <= 20 && decode (state.getData(), int (state.getSize()), p, unused);
}

void BuiltinEffect::getStateInformation (juce::MemoryBlock& state)
{
    const auto p = settings();
    if (selection == Selection {}) { state = encodeSettings (p); return; }
    state = juce::MemoryBlock ("VCF3", 4);
    appendValues (state, p, true);
    if (selection.manual.kind != 0) appendValues (state, selection.manual, true);
    else state.setSize (kind == compressor ? 36 : 34, true);
    state.append (selection.id.getRawData(), 16);
}

bool BuiltinEffect::validState (const juce::PluginDescription& d, const juce::MemoryBlock& state)
{
    Settings p {};
    Selection selected;
    return resolve (d) && state.getSize() <= 52 && decode (state.getData(), int (state.getSize()), p, selected)
           && p.kind == d.uniqueId;
}

void BuiltinEffect::setStateInformation (const void* data, int bytes)
{
    Settings p {};
    Selection selected;
    if (decode (data, bytes, p, selected) && p.kind == kind)
    {
        selection = selected;
        store (p);
    }
}

void BuiltinEffect::prepareToPlay (double hz, int)
{
    sampleRateHz = hz;
    attack = float (1 - std::exp (-1 / (0.004 * hz)));
    release = float (1 - std::exp (-1 / (0.120 * hz)));
    reset();
}

void BuiltinEffect::reset()
{
    gain = makeup = 1;
    std::fill_n (detectorLow, 8, 0.0f);
    firstBlock = true;
    for (auto& band : bands) band = {};
    written = 0;
}

std::array<double, 6> BuiltinEffect::coefficients (double rate, int band, double db, double hz)
{
    using IIR = juce::dsp::IIR::ArrayCoefficients<double>;
    // Keep the original treble shelf for existing profiles on low-rate devices.
    hz = std::min (hz, rate * (band == 2 && rate < 12500 ? 0.4 : 0.49));
    const auto level = juce::Decibels::decibelsToGain (db);
    if (band == 0) return IIR::makeLowShelf (rate, hz, 0.707, level);
    if (band == 1) return IIR::makePeakFilter (rate, hz, 0.65, level);
    if (band == 2) return IIR::makeHighShelf (rate, hz, 0.707, level);
    return band == 3 ? IIR::makeHighPass (rate, hz) : IIR::makeLowPass (rate, hz);
}

void BuiltinEffect::processEq (juce::AudioBuffer<float>& audio, Settings p)
{
    const double targets[] { double (p.first), double (p.second), double (p.third), 0, 0 };
    const auto sampleRate = rate();
    for (int i = 0; i < 5; ++i)
    {
        auto& band = bands[i];
        const auto enabled = p.enabled (i);
        const double frequency = p.hz[i];
        if (firstBlock) band.mix = enabled ? 1 : 0;
        const auto fade = (enabled ? 1.0 : -1.0) / (0.008 * sampleRate);
        for (int pos = 0; pos < audio.getNumSamples();)
        {
            if (! enabled && band.mix == 0)
            {
                if (band.hz != 0) band = {};
                break;
            }
            const auto changing = band.db != targets[i] || band.hz != frequency;
            const int count = std::min (audio.getNumSamples() - pos, changing || band.mix < 1 || ! enabled ? 16 : audio.getNumSamples());
            if (changing)
            {
                const double step = count * 1200.0 / sampleRate;
                band.db = band.hz == 0 ? targets[i] : juce::jlimit (band.db - step, band.db + step, targets[i]);
                if (band.hz == 0) band.hz = frequency;
                else if (band.hz != frequency)
                {
                    const auto ratio = std::exp (count * 75.0 / sampleRate);
                    band.hz = juce::jlimit (band.hz / ratio, band.hz * ratio, frequency);
                }
                band.filter = coefficients (sampleRate, i, band.db, band.hz);
                const auto a0 = band.filter[3];
                for (auto& c : band.filter) c /= a0;
            }
            // Direct form I retains the actual input/output history across coefficient changes.
            const auto& c = band.filter;
            for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            {
                auto* samples = audio.getWritePointer (ch, pos);
                auto& s = band.delay[ch];
                auto mix = band.mix;
                for (int n = 0; n < count; ++n)
                {
                    const double x = samples[n];
                    const double y = c[0] * x + c[1] * s.x1 + c[2] * s.x2 - c[4] * s.y1 - c[5] * s.y2;
                    s = { x, s.x1, y, s.y1 };
                    if (enabled && mix == 1) samples[n] = float (y);
                    else
                    {
                        mix = juce::jlimit (0.0, 1.0, mix + fade);
                        samples[n] = float (x + (y - x) * mix);
                    }
                }
            }
            band.mix = juce::jlimit (0.0, 1.0, band.mix + count * fade);
            pos += count;
        }
    }
}

float BuiltinEffect::processDynamics (juce::AudioBuffer<float>& audio, Settings p)
{
    const auto limiting = kind == limiter;
    const auto d = p.compression();
    const auto threshold = juce::Decibels::decibelsToGain (limiting ? float (p.first) : d[0] * 0.01f);
    const auto exponent = limiting ? 0.0f : 1.0f - 100.0f / d[1];
    const auto boost = juce::Decibels::decibelsToGain (d[4] * 0.01f);
    const auto timeFactor = -10000.0 / rate();
    const auto rise = p.detailed() ? float (-std::expm1 (timeFactor / std::max<int> (1, d[2]))) : attack;
    const auto fall = p.detailed() ? float (-std::expm1 (timeFactor / (10 * std::max<int> (1, d[3])))) : release;
    const auto cut = d[5] ? float (-std::expm1 (-juce::MathConstants<double>::twoPi * d[5] / rate())) : 0.0f;
    if (! d[5]) std::fill_n (detectorLow, 8, 0.0f);
    if (firstBlock) makeup = boost;
    auto* const* data = audio.getArrayOfWritePointers();
    float minimum = 1;
    for (int n = 0; n < audio.getNumSamples(); ++n)
    {
        float peak = 0;
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
        {
            float detector = data[ch][n];
            if (d[5])
            {
                detectorLow[ch] += cut * (detector - detectorLow[ch]);
                detector -= detectorLow[ch];
            }
            peak = std::max (peak, std::abs (detector));
        }

        // Link channels. The sample limiter attacks immediately, without delaying the chain.
        const auto target = peak <= threshold ? 1.0f : limiting ? threshold / peak : std::pow (threshold / peak, exponent);
        if (limiting && target < gain) gain = target;
        else gain += (target - gain) * (target < gain ? rise : fall);
        minimum = std::min (minimum, gain);
        makeup += (boost - makeup) * attack;
        for (int ch = 0; ch < audio.getNumChannels(); ++ch)
            data[ch][n] *= gain * makeup;
    }
    return 1 - minimum;
}

void BuiltinEffect::processBlock (juce::AudioBuffer<float>& audio, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const auto frames = audio.getNumSamples();
    if (! frames || audio.getNumChannels() < 1 || audio.getNumChannels() > 8) return;
    const bool show = watching.load (std::memory_order_relaxed);
    if (show) publishPeak (inputPeak, audio.getMagnitude (0, frames));
    float reduction = 0;
    if (kind == equalizer) processEq (audio, settings());
    else reduction = processDynamics (audio, settings());
    firstBlock = false;
    if (! show) { written = 0; return; }
    publishPeak (outputPeak, audio.getMagnitude (0, frames));
    publishPeak (reductionPeak, reduction);
    if (! spectrum) return;

    // Send complete stereo frames to the editor. A slow display never blocks the audio thread.
    for (int pos = 0; pos < frames;)
    {
        int start, count, unused, unusedCount;
        fifo.prepareToWrite (1, start, count, unused, unusedCount);
        if (! count) break;
        const auto n = std::min (frames - pos, fftSize - written);
        for (int ch = 0; ch < 2; ++ch)
            std::copy_n (audio.getReadPointer (std::min (ch, audio.getNumChannels() - 1), pos), n,
                         spectrum[start][ch].data() + written);
        pos += n;
        written += n;
        if (written == fftSize) { fifo.finishedWrite (1); written = 0; }
    }
}

void BuiltinEffect::monitor (bool enabled)
{
    watching.store (enabled);
    if (! enabled)
    {
        takePeaks();
        fifo.finishedRead (fifo.getNumReady());
    }
}

BuiltinEffect::Peaks BuiltinEffect::takePeaks()
{
    return { inputPeak.exchange (0), outputPeak.exchange (0), reductionPeak.exchange (0) };
}

bool BuiltinEffect::readSpectrum (SpectrumFrame& frame)
{
    const auto ready = fifo.getNumReady();
    if (! ready) return false;
    auto read = fifo.read (ready);
    frame = spectrum[read.blockSize2 ? read.startIndex2 + read.blockSize2 - 1 : read.startIndex1 + read.blockSize1 - 1];
    return true;
}
