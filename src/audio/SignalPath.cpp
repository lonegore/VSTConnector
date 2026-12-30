#include "audio/SignalPath.h"

namespace
{

constexpr auto editTimeoutMs = 2000;

} // namespace

void SignalPath::prepare (double sampleRateHz, int maxBlockFrames)
{
    chain.prepare (maxBlockFrames);
    fade.reset (sampleRateHz, fadeSeconds);
    fade.setCurrentAndTargetValue (0.0f);
}

void SignalPath::process (juce::AudioBuffer<float>& stereo) noexcept
{
    const auto request = requested.load (std::memory_order_acquire);
    const auto editing = editIsRequested (request);

    // From here on the message thread may be changing everything below.
    if (editing && acknowledged.load (std::memory_order_relaxed) == request)
    {
        stereo.clear();
        return;
    }

    fade.setTargetValue (editing ? 0.0f : 1.0f);

    if (editing && ! fade.isSmoothing() && fade.getCurrentValue() == 0.0f)
    {
        acknowledged.store (request, std::memory_order_release);
        stereo.clear();
        return;
    }

    chain.process (stereo);
    voice.process (stereo);
    fade.applyGain (stereo, stereo.getNumSamples());
}

void SignalPath::processProfile (juce::AudioBuffer<float>& stereo) noexcept
{
    const auto request = requested.load (std::memory_order_acquire);
    if (editIsRequested (request))
        acknowledged.store (request, std::memory_order_release);
    else
        chain.process (stereo);
}

void SignalPath::idle() noexcept
{
    const auto request = requested.load (std::memory_order_acquire);

    const auto editing = editIsRequested (request);

    if (editing && acknowledged.load (std::memory_order_relaxed) == request)
        return;

    fade.setCurrentAndTargetValue (0.0f);

    if (editing)
        acknowledged.store (request, std::memory_order_release);
}

SignalPath::ScopedEdit::ScopedEdit (SignalPath& owner, const std::function<bool()>& isAudioRunning)
    : path (owner)
{
    if (path.editDepth++ == 0)
        path.requested.fetch_add (1, std::memory_order_acq_rel);

    const auto request = path.requested.load (std::memory_order_relaxed);
    const auto deadline = juce::Time::getMillisecondCounter() + editTimeoutMs;

    for (;;)
    {
        if (path.acknowledged.load (std::memory_order_acquire) == request || ! isAudioRunning())
        {
            safe = true;
            return;
        }

        if (juce::Time::getMillisecondCounter() > deadline)
            return;

        juce::Thread::sleep (1);
    }
}

SignalPath::ScopedEdit::~ScopedEdit()
{
    if (--path.editDepth == 0)
        path.requested.fetch_add (1, std::memory_order_acq_rel);
}
