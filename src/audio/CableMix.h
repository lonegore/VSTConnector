#pragma once

#include <algorithm>
#include <cmath>

namespace sar
{
struct Mix
{
    enum Mode { stereo, swap, mono, leftOnly, rightOnly };
    int db = 0, balance = 0, mode = stereo;
    bool muted = false;
    bool valid() const noexcept
    {
        return db >= -60 && db <= 12 && balance >= -100 && balance <= 100 && mode >= stereo && mode <= rightOnly;
    }
    bool operator== (const Mix&) const = default;
};

// Interpolate the four channel gains together so a new setting can interrupt a ramp.
class CableMix
{
    struct Matrix
    {
        float ll = 1, lr = 0, rl = 0, rr = 1;
        bool operator== (const Matrix&) const = default;
    };
    Matrix current, target;
    unsigned remaining = 0;

public:
    void set (Mix mix, unsigned rampFrames) noexcept
    {
        const auto gain = mix.muted ? 0.0f : std::pow (10.0f, static_cast<float> (mix.db) / 20);
        const auto l = gain * (1 - static_cast<float> (std::max (0, mix.balance)) / 100);
        const auto r = gain * (1 + static_cast<float> (std::min (0, mix.balance)) / 100);
        switch (mix.mode)
        {
            case Mix::swap:      target = { 0, l, r, 0 }; break;
            case Mix::mono:      target = { l / 2, l / 2, r / 2, r / 2 }; break;
            case Mix::leftOnly:  target = { l, 0, r, 0 }; break;
            case Mix::rightOnly: target = { 0, l, 0, r }; break;
            default:             target = { l, 0, 0, r }; break;
        }
        remaining = rampFrames;
        if (! remaining)
            settle();
    }
    void settle() noexcept { current = target; remaining = 0; }
    bool active() const noexcept { return remaining || current != Matrix {}; }
    void process (float& left, float& right) noexcept
    {
        if (remaining == 1)
            settle();
        else if (remaining)
        {
            const auto step = 1.0f / static_cast<float> (remaining--);
            current.ll += (target.ll - current.ll) * step;
            current.lr += (target.lr - current.lr) * step;
            current.rl += (target.rl - current.rl) * step;
            current.rr += (target.rr - current.rr) * step;
        }
        const auto input = left;
        left = current.ll * input + current.lr * right;
        right = current.rl * input + current.rr * right;
    }
};
}
