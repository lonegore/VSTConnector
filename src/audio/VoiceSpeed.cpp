#include "audio/VoiceSpeed.h"

int VoiceSpeed::Options::pack() const noexcept
{
    return std::clamp (percent, 75, 125) | (std::clamp (limitSeconds, 1, 30) << 8)
         | ((std::clamp (sensitivityDb, -18, 18) + 18) << 14) | (enabled ? 1 << 20 : 0);
}

VoiceSpeed::Options VoiceSpeed::Options::unpack (int value) noexcept
{
    return { std::clamp (value & 255, 75, 125), std::clamp ((value >> 8) & 63, 1, 30),
             std::clamp (((value >> 14) & 63) - 18, -18, 18), (value & (1 << 20)) != 0 };
}

int VoiceSpeed::Status::pack() const noexcept
{
    return delayMs | (speech << 16) | (buffering << 17) | (limited << 18) | (draining << 19);
}

VoiceSpeed::Status VoiceSpeed::Status::unpack (int value) noexcept
{
    return { value & 65535, (value & 65536) != 0, (value & 131072) != 0, (value & 262144) != 0, (value & 524288) != 0 };
}

void VoiceSpeed::prepare (double sampleRate, Output destination)
{
    output = destination;
    if (sampleRate != rate || ! options().enabled)
    {
        ring.reset();
        speech.reset();
        rate = sampleRate;
    }
    clear();
    configure (options());
}

void VoiceSpeed::configure (Options value)
{
    if (value.enabled && value.percent != 100 && rate > 0 && ! ring)
    {
        step = std::max (1, juce::roundToInt (0.005 * rate));
        slots = static_cast<int> (std::ceil (31.0 * rate / step));
        capacity = slots * step;
        // The extra second covers interpolation, the detector and a speed change at the limit.
        ring.reset (new Frame[static_cast<size_t> (capacity)]);
        speech.reset (new bool[static_cast<size_t> (slots)]);
    }
    control.store (value.pack());
}

void VoiceSpeed::clear() noexcept
{
    head = 0;
    written = 0;
    lastVoice = waitingAt = -1;
    active = speaking = inPhrase = limited = false;
    onsetBlocks = 0;
    speed = target = 1;
    gain = energy = 0;
    noise = 1.e-6f;
    lowest = 1;
    highest = 0;
    previous = {};
    fade = 0;
    report.store (0);
}

void VoiceSpeed::classify (int sensitivity) noexcept
{
    const auto power = energy / static_cast<float> (step);
    energy = 0;
    // A fan already running at startup can stay above the initial threshold indefinitely.
    lowest = std::min (lowest, power);
    highest = std::max (highest, power);
    if ((written / step) % 60 == 0)
    {
        if (highest < 4 * lowest && highest < 0.0004f)
            noise = lowest;
        lowest = 1;
        highest = 0;
    }
    // Track the floor quickly downwards, slowly upwards. Hysteresis keeps quiet endings together.
    const auto threshold = std::clamp (noise * 12.0f, 4.e-6f, 0.0004f)
                         * juce::Decibels::decibelsToGain (-2.0f * static_cast<float> (sensitivity));
    const auto above = power > threshold * (speaking ? 0.4f : 1.0f);
    // A single key click can straddle two blocks. The look-back keeps the start of a word.
    if (! above)
        onsetBlocks = 0;
    else if (onsetBlocks < 3)
        ++onsetBlocks;
    const auto detected = above && (onsetBlocks == 3 || speaking);
    if (! above || power < noise)
        noise += (power - noise) * (power < noise ? 0.08f : 0.004f);
    if (detected)
        lastVoice = written;
    speaking = lastVoice >= 0 && written - lastVoice <= 14 * step;

    const auto slot = written / step - 1;
    speech[slot % slots] = speaking;
    // Keep the 20 ms just before the threshold crossing, including unvoiced consonants.
    if (detected)
        for (int i = 1; i <= 4 && slot >= i; ++i)
            speech[(slot - i) % slots] = true;
}

bool VoiceSpeed::voiced (Index position) const noexcept
{
    return position >= 0 && position / step < written / step && speech[(position / step) % slots];
}

const VoiceSpeed::Frame& VoiceSpeed::at (Index position) const noexcept
{
    return ring[std::clamp (position, Index (0), written - 1) % capacity];
}

VoiceSpeed::Frame VoiceSpeed::interpolate (double position) const noexcept
{
    const auto i = static_cast<Index> (position);
    const auto t = static_cast<float> (position - static_cast<double> (i));
    const auto& a = at (i - 1);
    const auto& b = at (i);
    const auto& c = at (i + 1);
    const auto& d = at (i + 2);
    const auto cubic = [t] (float w, float x, float y, float z)
    {
        return x + 0.5f * t * (y - w + t * (2 * w - 5 * x + 4 * y - z + t * (3 * (x - y) + z - w)));
    };
    return { cubic (a.left, b.left, c.left, d.left), cubic (a.right, b.right, c.right, d.right) };
}

void VoiceSpeed::adjust (Options settings) noexcept
{
    const auto cursor = static_cast<Index> (head);
    const auto queued = written - cursor;
    const auto requested = settings.enabled ? settings.percent * 0.01 : 1.0;
    limited = false;
    target = 1.0;
    if (! voiced (cursor))
    {
        // Only jump over confirmed background. Keep an edge on both sides of the gap.
        if (queued > 9 * step)
        {
            auto next = (cursor / step + 1) * step;
            const auto end = written - 6 * step;
            while (next < end && ! voiced (next))
                next += step;
            if (next - cursor > 3 * step)
            {
                from = previous;
                fade = step;
                head = static_cast<double> (next - step);
            }
        }
        inPhrase = false;
        waitingAt = -1;
        return;
    }

    if (requested > 1.0 && ! inPhrase)
    {
        if (waitingAt < 0)
            waitingAt = cursor;
        const auto reserve = 10.0 * rate * (1.0 - 1.0 / requested);
        const auto ended = lastVoice >= waitingAt && written - lastVoice >= 30 * step;
        if (! ended && static_cast<double> (queued) < reserve + 6 * step)
            return;
    }
    waitingAt = -1;
    inPhrase = true;
    target = requested;
    if (requested < 1)
    {
        const auto remaining = settings.limitSeconds * rate - static_cast<double> (queued);
        target = 1.0 - (1.0 - requested) * std::clamp (remaining / (0.08 * rate), 0.0, 1.0);
        limited = target > requested + 0.001;
    }
    else if (requested > 1)
    {
        // No future samples exist at the live edge. Ease off until the next word boundary.
        target = 1.0 + (requested - 1.0) * std::clamp ((static_cast<double> (queued) - 6 * step) / (0.04 * rate), 0.0, 1.0);
        limited = target < requested - 0.001;
    }
}

void VoiceSpeed::process (juce::AudioBuffer<float>& stereo) noexcept
{
    if (discard.exchange (false))
        clear();
    const auto settings = options();
    // On Stop the independent cable drains queued speech without taking any new words.
    // An APO microphone instead returns to its regular live signal.
    if (output == Output::cable && ! settings.enabled)
        stereo.clear();
    const auto changing = settings.enabled && settings.percent != 100;
    if ((! active && ! changing) || silent.load() || ! ring)
        return;

    active = true;
    auto* left = stereo.getWritePointer (0);
    auto* right = stereo.getWritePointer (1);
    const auto increment = 1.0f / static_cast<float> (step);
    for (int i = 0; i < stereo.getNumSamples(); ++i)
    {
        const Frame input { left[i], right[i] };
        ring[written % capacity] = input;
        ++written;
        energy += std::max (input.left * input.left, input.right * input.right);
        if (written % step == 0)
        {
            classify (settings.sensitivityDb);
            if (written >= 6 * step)
                adjust (settings);
        }

        const auto delay = static_cast<double> (written) - head;
        const auto done = ! changing && delay <= 9 * step && ! voiced (static_cast<Index> (head)) && ! speaking;
        const auto play = written >= 6 * step && waitingAt < 0;
        gain = std::clamp (gain + (play && ! done ? increment : -increment), 0.0f, 1.0f);
        auto out = previous;
        if (play)
        {
            speed += std::clamp (target - speed, -0.02 / step, 0.02 / step);
            out = interpolate (head);
            head += speed;
            if (fade > 0)
            {
                const auto t = 1.0f - static_cast<float> (--fade) * increment;
                out = { std::lerp (from.left, out.left, t), std::lerp (from.right, out.right, t) };
            }
            previous = out;
        }
        left[i] = gain * out.left + (done ? (1 - gain) * input.left : 0);
        right[i] = gain * out.right + (done ? (1 - gain) * input.right : 0);
        if (done && gain == 0)
        {
            clear();
            return;
        }
    }
    // The delay indicator measures queued speech beyond the detector's fixed look-ahead.
    const auto queued = static_cast<double> (written) - head - 6 * step;
    const auto delayMs = queued <= 3 * step && ! speaking && ! inPhrase ? 0
                       : std::max (0, juce::roundToInt (queued * 1000.0 / rate));
    report.store (Status { delayMs,
                           speaking, waitingAt >= 0, limited, ! changing }.pack());
}
