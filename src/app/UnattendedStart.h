#pragma once

/** Decides when processing may start without the user pressing a button.

    After signing in to Windows, a microphone or a virtual cable can take a while to appear. The
    same devices are checked again for a limited time; there is never a replacement device.
*/
class UnattendedStart
{
public:
    enum class Decision
    {
        nothing,         // no start is pending
        wait,
        start,
        giveUpDevices,   // the time is over
        giveUpIncomplete // an effect did not load
    };

    struct Situation
    {
        bool chainIsLoading = false;
        bool chainIsComplete = false;
        bool devicesAreReady = false;
    };

    explicit UnattendedStart (double timeoutSeconds) : timeout (timeoutSeconds) {}

    void begin (double nowSeconds) noexcept
    {
        pending = true;
        deadline = nowSeconds + timeout;
    }

    void cancel() noexcept { pending = false; }
    bool isPending() const noexcept { return pending; }

    /** Every decision except wait ends the pending start. */
    Decision check (double nowSeconds, const Situation& situation) noexcept
    {
        if (! pending)
            return Decision::nothing;

        if (situation.chainIsLoading)
            return Decision::wait;

        if (! situation.chainIsComplete)
            return finish (Decision::giveUpIncomplete);

        if (situation.devicesAreReady)
            return finish (Decision::start);

        return nowSeconds >= deadline ? finish (Decision::giveUpDevices) : Decision::wait;
    }

private:
    Decision finish (Decision decision) noexcept
    {
        pending = false;
        return decision;
    }

    double timeout;
    double deadline = 0.0;
    bool pending = false;
};
