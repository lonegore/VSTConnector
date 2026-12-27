#include "apo/HostBridge.h"
#include "apo/CaptureSession.h"
#include "apo/CaptureHost.h"
#include "audio/OutputFeed.h" // raisePeak

#include <aclapi.h>
#include <avrt.h>

namespace
{

constexpr DWORD searchIntervalMs = 200;
constexpr DWORD handoverMs = 100;

/** Anyone could use the names. Only Windows Audio may hand us a microphone or receive our sound. */
bool belongsToWindowsAudio (HANDLE object) noexcept
{
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (GetSecurityInfo (object, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr, &descriptor) != ERROR_SUCCESS)
        return false;
    const auto result = IsWellKnownSid (owner, WinLocalServiceSid) != FALSE;
    LocalFree (descriptor);
    return result;
}

} // namespace

/** Held by the audio thread for as long as it serves one stream. */
struct CaptureHost::Connection
{
    apo::View exchange;
    apo::Handle requested;
    apo::Handle onlyHost; // a mutex, so that a second program does not answer the same packets
    apo::BlockFormat format;
    std::uint64_t session = 0;
    std::uint32_t lastLost = 0;
    ULONGLONG lastActivity = GetTickCount64();
    bool attached = false;
    bool waitingForChain = true;
    int dryFrames = 0;

    ~Connection()
    {
        if (attached)
            apo::leave (*exchange);
        if (onlyHost)
            ReleaseMutex (onlyHost.get());
    }
};

CaptureHost::CaptureHost (juce::String sessionPrefix)
    : prefix (std::move (sessionPrefix)), block (2, static_cast<int> (apo::Exchange::maxFrames)),
      stopRequested (CreateEventW (nullptr, TRUE, FALSE, nullptr)), nudged (CreateEventW (nullptr, FALSE, FALSE, nullptr))
{
}

void CaptureHost::EventCloser::operator() (void* event) const noexcept { CloseHandle (event); }

CaptureHost::~CaptureHost()
{
    const auto stopped = stop();
    jassertquiet (stopped);
}

void CaptureHost::start (const juce::String& endpointId)
{
    if (worker.joinable() || endpointId.isEmpty())
        return;

    endpoint = endpointId;
    if (endpoint.startsWith ("{0.0.1.00000000}."))
        guitar.open();
    ResetEvent (stopRequested.get());
    worker = std::thread ([this] { run(); });
}

bool CaptureHost::stop()
{
    if (! worker.joinable())
        return true;

    pluginHangs = ! editChain ([this] (EffectChain&)
    {
        SetEvent (stopRequested.get());
        worker.join();
    });
    if (pluginHangs)
        return false;

    cancelPendingUpdate();
    guitar.close();
    voiceSpeed().prepare (0);
    outputPeak = 0;
    prepared = 0;
    return true;
}

CaptureHost::Link CaptureHost::link() const noexcept
{
    if (pluginHangs)
        return Link::stuck;
    return ! worker.joinable() ? Link::off : connected ? Link::connected : Link::waiting;
}

bool CaptureHost::awaitsAcknowledgement() noexcept
{
    if (worker.joinable())
        SetEvent (nudged.get());
    return worker.joinable();
}

void CaptureHost::handleAsyncUpdate()
{
    Offer wanted;
    {
        const std::scoped_lock guard (offerLock);
        wanted = offer;
    }

    if (wanted.session != 0 && wanted.session != prepared.load())
    {
        pluginHangs = ! editChain ([this, &wanted] (EffectChain&)
        {
            prepared = 0;
            signalPath.prepare (wanted.sampleRateHz, wanted.maxFrames);
            if (endpoint.startsWith ("{0.0.1."))
                voiceSpeed().prepare (wanted.sampleRateHz);
            if (onPrepare)
                onPrepare (wanted.sampleRateHz, wanted.maxFrames);
        });
        if (! pluginHangs)
            prepared = wanted.session;
    }

    if (wanted.session)
        guitar.prepare (wanted.sampleRateHz, wanted.maxFrames);
    if (onChange)
        onChange();
}

void CaptureHost::setMuted (bool shouldBeMuted) noexcept
{
    voiceSpeed().setMuted (shouldBeMuted);
    muted = shouldBeMuted;
    SetEvent (nudged.get());
}

std::unique_ptr<CaptureHost::Connection> CaptureHost::connect (int slot)
{
    const std::wstring id (endpoint.toWideCharPointer());
    const auto name = std::wstring (prefix.toWideCharPointer()) + id;

    const apo::SessionNames names (name.c_str(), slot);
    const apo::Handle mapping (OpenFileMappingW (FILE_MAP_WRITE | READ_CONTROL, FALSE, names.block));
    if (! mapping || (prefix.startsWith ("Global\\") && ! belongsToWindowsAudio (mapping.get())))
        return nullptr;

    auto result = std::make_unique<Connection>();
    result->requested.reset (OpenEventW (SYNCHRONIZE, FALSE, names.request));
    result->exchange.reset (static_cast<apo::Exchange*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (apo::Exchange))));
    apo::Handle mutex (CreateMutexW (nullptr, FALSE, (name + L"-host").c_str()));
    const auto owned = mutex ? WaitForSingleObject (mutex.get(), 0) : WAIT_FAILED;
    if (owned == WAIT_OBJECT_0 || owned == WAIT_ABANDONED)
        result->onlyHost = std::move (mutex);
    if (! result->requested || ! result->exchange || ! result->onlyHost || ! apo::attach (*result->exchange, id.c_str(), result->format))
        return nullptr;

    result->attached = true;
    result->session = result->exchange->session;
    result->lastLost = result->exchange->lost.load();
    return result;
}

bool CaptureHost::receivingPackets() const noexcept
{
    // A Windows graph can stay connected without sending audio. Silence still sends packets.
    const auto last = lastPacket.load (std::memory_order_relaxed);
    return last != 0 && GetTickCount64() - last < 300;
}

void CaptureHost::run()
{
    const juce::ScopedNoDenormals noDenormals;
    DWORD taskIndex = 0;
    const auto task = AvSetMmThreadCharacteristicsW (L"Pro Audio", &taskIndex);
    std::unique_ptr<Connection> streams[apo::sessionSlots];
    Connection* active = nullptr;
    lastPacket.store (0, std::memory_order_relaxed);
    ULONGLONG nextSearch = 0;
    uint64_t guitarFormat = 0;
    const auto selectStream = [&] (Connection* stream)
    {
        active = stream;
        voiceSpeed().reset();
        outputPeak = 0;
        connected = stream != nullptr;
        load = 0;
        lost = lastFrames = 0;
        Offer next;
        if (stream)
        {
            level.reset (stream->format.sampleRate, SignalPath::fadeSeconds);
            level.setCurrentAndTargetValue (muted.load() ? 0.0f : 1.0f);
            next = { stream->session, static_cast<double> (stream->format.sampleRate), static_cast<int> (stream->format.maxFrames) };
        }
        else
            signalPath.idle();
        {
            const std::scoped_lock guard (offerLock);
            offer = next;
        }
        triggerAsyncUpdate();
    };

    for (;;)
    {
        if (const auto next = guitar.sourceFormat(); guitarFormat != next)
        {
            guitarFormat = next;
            triggerAsyncUpdate();
        }
        const auto now = GetTickCount64();
        HANDLE events[2 + apo::sessionSlots] { stopRequested.get(), nudged.get() };
        Connection* clients[apo::sessionSlots] {};
        DWORD count = 0;
        for (int i = 0; i < apo::sessionSlots; ++i)
        {
            auto& stream = streams[i];
            // After an audio service crash our handle may be the last one keeping this slot alive.
            if (stream && now > stream->lastActivity + 2000)
            {
                const std::wstring name ((prefix + endpoint).toWideCharPointer());
                const apo::SessionNames names (name.c_str(), i);
                stream->requested.reset();
                stream->requested.reset (OpenEventW (SYNCHRONIZE, FALSE, names.request));
                stream->lastActivity = now;
            }
            if (stream && (! stream->requested || stream->exchange->closed.load()))
            {
                if (active == stream.get())
                    active = nullptr;
                stream.reset();
            }
            if (! stream && now >= nextSearch)
                stream = connect (i);
            if (stream)
            {
                stream->exchange->muted.store (muted.load());
                clients[count] = stream.get();
                events[2 + count++] = stream->requested.get();
            }
        }
        if (now >= nextSearch)
            nextSearch = now + searchIntervalMs;
        if (! active && (count || connected.load()))
            selectStream (clients[0]);

        const auto event = WaitForMultipleObjects (2 + count, events, FALSE, static_cast<DWORD> (nextSearch - now));
        if (event == WAIT_OBJECT_0 || event == WAIT_FAILED)
            break;
        const auto received = GetTickCount64();
        if (event == WAIT_TIMEOUT || event == WAIT_OBJECT_0 + 1)
        {
            if (active && ! receivingPackets())
                voiceSpeed().reset();
            if (! active || received - lastPacket.load (std::memory_order_relaxed) >= handoverMs)
                signalPath.idle();
            continue;
        }
        auto* connection = clients[event - WAIT_OBJECT_0 - 2];
        connection->lastActivity = received;
        if (connection->exchange->closed.load())
            continue;

        if (active != connection)
        {
            // Never mix two Windows sessions in one stateful plugin chain.
            if (active && received - lastPacket.load (std::memory_order_relaxed) < handoverMs)
            {
                auto& exchange = *connection->exchange;
                if (const auto frames = apo::takeRequest (exchange, block))
                {
                    block.clear (0, frames);
                    apo::reply (exchange, block, frames);
                }
                continue;
            }
            selectStream (connection);
        }
        lastPacket.store (received, std::memory_order_relaxed);
        answer (*connection);
    }

    for (auto& connection : streams)
        if (connection)
            connection->exchange->muted.store (muted.load());
    connected = false;
    if (task != nullptr)
        AvRevertMmThreadCharacteristics (task);
}

void CaptureHost::answer (Connection& connection) noexcept
{
    auto& exchange = *connection.exchange;
    const auto frames = apo::takeRequest (exchange, block);
    if (frames == 0)
        return;

    juce::AudioBuffer<float> packet (block.getArrayOfWritePointers(), 2, frames);
    const auto isMuted = muted.load();
    exchange.muted.store (isMuted, std::memory_order_relaxed);
    level.setTargetValue (isMuted ? 0.0f : 1.0f);
    trackQuiet (packet.getMagnitude (0, frames), frames / static_cast<double> (connection.format.sampleRate));

    const auto stage = loading.load();
    const auto ready = prepared.load() == connection.session && frames <= static_cast<int> (connection.format.maxFrames) && stage != Loading::held;
    const auto fadeFrames = static_cast<int> (connection.format.sampleRate * SignalPath::fadeSeconds);
    const bool stopped = effectsStopped.load();
    if (stopped || (! ready && connection.waitingForChain))
    {
        // Keep answering Windows and acknowledge chain edits even while passing dry audio.
        signalPath.idle();
        lastFrames = ready ? frames : 0;
        connection.dryFrames = connection.waitingForChain ? fadeFrames : 0;
        load = 0;
    }
    else if (ready)
    {
        const auto startTime = juce::Time::getMillisecondCounterHiRes();
        signalPath.process (packet);
        connection.waitingForChain = false;
        if (connection.dryFrames > 0)
        {
            // Until reply() the exchange still holds our dry input. Complement SignalPath's fade-in.
            const auto count = std::min (frames, connection.dryFrames);
            const auto gain = static_cast<float> (connection.dryFrames - 1) / fadeFrames;
            for (int channel = 0; channel < 2; ++channel)
                packet.addFromWithRamp (channel, 0, exchange.stereo[channel], count, gain, gain - static_cast<float> (count) / fadeFrames);
            connection.dryFrames -= count;
        }
        lastFrames = frames;
        const auto percent = (juce::Time::getMillisecondCounterHiRes() - startTime) * connection.format.sampleRate / (10.0 * frames);
        load = 0.95f * load.load() + 0.05f * static_cast<float> (percent);
        processed.fetch_add (1, std::memory_order_relaxed);
    }
    else
    {
        lastFrames = 0;
        packet.clear();
        signalPath.idle();
    }

    guitar.mix (packet, ready && stage == Loading::ready && ! stopped && ! isMuted, connection.format.channels == 1);
    level.applyGain (packet, frames);
    const auto peak = connection.format.channels == 1 ? packet.getMagnitude (0, 0, frames) : packet.getMagnitude (0, frames);
    raisePeak (outputPeak, peak);
    apo::reply (exchange, block, frames);
    // Count only new losses: resetting the host must leave the Windows stream untouched.
    const auto total = exchange.lost.load (std::memory_order_relaxed);
    if (total != connection.lastLost)
    {
        lost.fetch_add (static_cast<int> (total - connection.lastLost), std::memory_order_relaxed);
        connection.lastLost = total;
    }
}
