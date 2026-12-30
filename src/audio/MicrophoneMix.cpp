#include "audio/MicrophoneMix.h"
#include "audio/ClockBridge.h"
#include "audio/WasapiStream.h"

#include <bit>
#include <windows.h>

namespace
{
constexpr auto prefix = "Local\\VstConnector-Mix-1-";
constexpr uint64_t capacity = 131072;
using Frame = std::array<float, 2>;
static_assert (std::atomic<uint64_t>::is_always_lock_free);
}

// Keep only recent audio: an idle microphone must never stall ASIO or replay an earlier take.
struct MicrophoneMix::Shared
{
    std::atomic<uint64_t> format {}, written {}, generation {};
    std::atomic<double> time {};
    std::atomic<int> drops {};
    std::atomic<uint64_t> samples[capacity] {};
};

struct MicrophoneMix::Reader
{
    ClockBridge bridge;
    juce::AudioBuffer<float> block;
    uint64_t format = 0, generation = 0, position = 0;
    double rate = 0, last = 0;
};

MicrophoneMix::MicrophoneMix() = default;
MicrophoneMix::~MicrophoneMix() { close(); }
uint64_t MicrophoneMix::sourceFormat() const noexcept { return view ? view->format.load() : 0; }
void MicrophoneMix::Unmap::operator() (Shared* data) const noexcept { UnmapViewOfFile (data); }

void MicrophoneMix::open()
{
    const auto id = juce::Uuid().toString();
    const auto mapping = CreateFileMappingW (INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof (Shared),
                                             (prefix + id).toWideCharPointer());
    if (! mapping)
        return;
    if (GetLastError() != ERROR_ALREADY_EXISTS)
        if (auto* data = MapViewOfFile (mapping, FILE_MAP_WRITE, 0, 0, sizeof (Shared)))
        {
            view.reset (new (data) Shared());
            name = id;
            handle = mapping;
            return;
        }
    CloseHandle (mapping);
}

void MicrophoneMix::close()
{
    reader.reset();
    view.reset();
    if (handle)
        CloseHandle (std::exchange (handle, nullptr));
    name.clear();
}

bool MicrophoneMix::Send::open (const juce::String& token, double rate, int frames)
{
    if (token.length() != 32 || ! token.containsOnly ("0123456789abcdefABCDEF"))
        return false;
    const auto mapping = OpenFileMappingW (FILE_MAP_WRITE, FALSE, (prefix + token).toWideCharPointer());
    if (! mapping)
        return false;
    view.reset (static_cast<Shared*> (MapViewOfFile (mapping, FILE_MAP_WRITE, 0, 0, sizeof (Shared))));
    CloseHandle (mapping);
    if (! view)
        return false;
    format = (static_cast<uint64_t> (juce::roundToInt (rate)) << 16) | static_cast<uint64_t> (frames);
    level.reset (rate, 0.01);
    level.setCurrentAndTargetValue (target.load());
    view->drops = 0;
    return true;
}

void MicrophoneMix::Send::close()
{
    setMuted (true);
    view.reset();
}

void MicrophoneMix::Send::setMuted (bool muted)
{
    if (view)
    {
        ++view->generation;
        view->format.store (muted ? 0 : format);
    }
}

int MicrophoneMix::Send::drops() const { return view ? view->drops.load() : 0; }

void MicrophoneMix::Send::push (const juce::AudioBuffer<float>& block, double now) noexcept
{
    if (! view || ! view->format.load())
        return;
    auto end = view->written.load (std::memory_order_relaxed);
    const auto* left = block.getReadPointer (0);
    const auto* right = block.getReadPointer (1);
    level.setTargetValue (target.load());
    for (int i = 0; i < block.getNumSamples(); ++i)
    {
        const auto gain = level.getNextValue();
        const Frame pair { left[i] * gain, right[i] * gain };
        view->samples[end++ % capacity].store (std::bit_cast<uint64_t> (pair), std::memory_order_relaxed);
    }
    view->time.store (now, std::memory_order_relaxed);
    view->written.store (end, std::memory_order_release);
}

void MicrophoneMix::prepare (double micRate, int maxFrames)
{
    if (! view || micRate <= 0 || maxFrames <= 0)
        return;
    const auto format = view->format.load();
    if (reader && reader->format == format && reader->rate == micRate && reader->block.getNumSamples() == maxFrames)
        return;
    const auto hz = format >> 16;
    const auto frames = static_cast<int> (format & 0xffff);
    std::unique_ptr<Reader> next;
    if (hz >= 8000 && hz <= 768000 && frames >= 8 && frames <= 32768)
    {
        next = std::make_unique<Reader>();
        next->format = format;
        next->rate = micRate;
        next->block.setSize (2, maxFrames);
        next->bridge.prepare (static_cast<double> (hz), micRate, frames, maxFrames);
        next->position = view->written.load();
        next->generation = view->generation.load();
    }
    // Allocate and free on the message thread. The audio thread can skip a mix during this swap.
    const juce::SpinLock::ScopedLockType guard (lock);
    reader.swap (next);
}

float MicrophoneMix::mix (juce::AudioBuffer<float>& mic, bool enabled, bool mono) noexcept
{
    if (! view || ! view->format.load())
        return 0;
    const juce::SpinLock::ScopedTryLockType guard (lock);
    if (! guard.isLocked() || ! reader || reader->format != view->format.load())
        return 0;
    auto& r = *reader;
    const auto frames = mic.getNumSamples();
    const auto now = WasapiStream::nowSeconds();
    const auto end = view->written.load (std::memory_order_acquire);
    const auto generation = view->generation.load();
    const auto time = view->time.load();
    const auto timeout = std::max (0.1, 3.0 * static_cast<double> (r.format & 0xffff) / static_cast<double> (r.format >> 16));
    if (! enabled || frames <= 0 || frames > r.block.getNumSamples() || r.generation != generation
        || now - time > timeout || (r.last && now - r.last > std::max (timeout, 3.0 * frames / r.rate))
        || end - r.position > capacity / 2)
    {
        r.bridge.discard();
        r.position = end;
        r.generation = generation;
        r.last = now;
        return 0;
    }
    r.last = now;
    auto* const* data = r.block.getArrayOfWritePointers();
    while (r.position != end)
    {
        const auto count = static_cast<int> (std::min<uint64_t> (end - r.position, frames));
        for (int i = 0; i < count; ++i)
        {
            const auto pair = std::bit_cast<Frame> (view->samples[r.position++ % capacity].load (std::memory_order_relaxed));
            for (int ch = 0; ch < 2; ++ch)
                data[ch][i] = std::isfinite (pair[ch]) ? std::clamp (pair[ch], -1.0f, 1.0f) : 0.0f;
        }
        r.bridge.push (data, count, time);
    }
    r.bridge.pull (data, frames, now);
    const auto stats = r.bridge.stats();
    view->drops = stats.underruns + stats.overruns;
    if (! view->format.load() || generation != view->generation.load())
        return 0;
    float peak = 0;
    // Windows takes only the first channel for mono. Include both sides of stereo guitar effects.
    for (int ch = 0; ch < (mono ? 1 : 2); ++ch)
    {
        auto* voice = mic.getWritePointer (ch);
        for (int i = 0; i < frames; ++i)
        {
            const auto guitar = mono ? 0.5f * (data[0][i] + data[1][i]) : data[ch][i];
            const auto sum = voice[i] + guitar;
            peak = std::max (peak, std::abs (sum));
            voice[i] = std::clamp (sum, -1.0f, 1.0f);
        }
    }
    return peak;
}
