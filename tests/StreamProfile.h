#pragma once

#include "apo/CaptureSession.h"
#include "apo/HostBridge.h"
#include "audio/ApplicationAudio.h"
#include "audio/ProfileEffects.h"
#include "plugins/EffectChain.h"
#include <aclapi.h>
#include <span>

namespace streamTest
{
// The observer binds a single, already identified stream to a normal user's VST process.
// Neither plug-in paths nor states are interpreted by the elevated observer.
struct Names
{
    apo::SessionPlace place;
    wchar_t reply[220] {};

    Names (PCWSTR ticket, DWORD pid, ULONGLONG born)
    {
        GUID parsed {};
        wchar_t key[40] {};
        if (wcslen (ticket) != 38 || ticket[0] != '{' || FAILED (IIDFromString (ticket, &parsed))
            || parsed == GUID_NULL || ! StringFromGUID2 (parsed, key, 40) || ! pid || ! born)
            throw L"Invalid profile ticket";
        StringCchPrintfW (place.name, 200, L"Local\\VstcStreamProfile-%s-%lu-%llu", key, pid, born);
        StringCchPrintfW (reply, 220, L"%s-answer", place.name);
    }
};

struct Host
{
    ProfileEffects plugins;
    EffectChain chain;
    juce::AudioBuffer<float> block { 2, apo::Exchange::maxFrames };
    apo::CaptureSession session;
    apo::Handle answer;
    juce::String profile;

    Host (const AppPaths& paths, PCWSTR path, PCWSTR endpoint, const Names& names)
    {
        const auto rule = ApplicationAudio::streamRule (paths, path, endpoint);
        if (! rule) throw L"No enabled profile for this executable and output";
        profile = rule->profile;
        if (plugins.load (paths, profile, 48000, apo::Exchange::maxFrames, 2))
            throw L"Cannot load a complete, active profile";
        chain.prepare (apo::Exchange::maxFrames);
        chain.setEffects (std::move (plugins.chain));
        block.clear();
        chain.process (block);
        if (chain.invalidBlocks()) throw L"Invalid plug-in warmup";
        answer.reset (CreateEventW (nullptr, FALSE, FALSE, names.reply));
        if (! answer || GetLastError() == ERROR_ALREADY_EXISTS
            || FAILED (session.open (names.place, endpoint, { apo::Exchange::maxFrames, 2, 48000 })))
            throw L"Cannot publish profile session";
    }

    ~Host()
    {
        session.close();
        for (auto& fx : plugins.effects) fx->releaseResources();
    }

    void process()
    {
        auto& exchange = *session.exchange();
        const int frames = apo::takeRequest (exchange, block);
        if (! frames) throw L"Invalid profile request";
        juce::AudioBuffer<float> packet (block.getArrayOfWritePointers(), 2, frames);
        chain.process (packet);
        if (chain.invalidBlocks()) throw L"Invalid profile response";
        apo::reply (exchange, packet, frames);
        SetEvent (answer.get());
    }
};

inline bool sameUser (HANDLE object)
{
    alignas (TOKEN_USER) BYTE user[sizeof (TOKEN_USER) + SECURITY_MAX_SID_SIZE] {};
    DWORD size {};
    PSID sid {};
    PSECURITY_DESCRIPTOR descriptor {};
    const bool match = GetTokenInformation (GetCurrentProcessToken(), TokenUser, user, sizeof (user), &size)
        && GetSecurityInfo (object, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &sid, nullptr, nullptr, nullptr,
                            &descriptor) == ERROR_SUCCESS && sid && EqualSid (sid, reinterpret_cast<TOKEN_USER*> (user)->User.Sid);
    LocalFree (descriptor);
    return match;
}

struct Relay
{
    apo::Handle mapping, request, answer;
    apo::View view;
    juce::AudioBuffer<float> block { 2, apo::Exchange::maxFrames };

    Relay (const Names& names, PCWSTR endpoint)
    {
        const apo::SessionNames parts (names.place.name, 0);
        mapping.reset (OpenFileMappingW (FILE_MAP_WRITE | READ_CONTROL, FALSE, parts.block));
        request.reset (OpenEventW (EVENT_MODIFY_STATE | READ_CONTROL, FALSE, parts.request));
        answer.reset (OpenEventW (SYNCHRONIZE | READ_CONTROL, FALSE, names.reply));
        if (! mapping || ! request || ! answer || ! sameUser (mapping.get()) || ! sameUser (request.get()) || ! sameUser (answer.get()))
            throw L"No profile worker for this user, ticket and process";
        view.reset (static_cast<apo::Exchange*> (MapViewOfFile (mapping.get(), FILE_MAP_WRITE, 0, 0, sizeof (apo::Exchange))));
        apo::BlockFormat format;
        if (! view || view->left || view->state != apo::Exchange::State::idle || ! apo::attach (*view, endpoint, format)
            || format != apo::BlockFormat { apo::Exchange::maxFrames, 2, 48000 })
            throw L"Wrong profile endpoint or format";
    }

    ~Relay()
    {
        apo::leave (*view);
        SetEvent (request.get());
    }

    int process (apo::Exchange& source)
    {
        const auto frames = apo::takeRequest (source, block);
        if (! frames || view->closed || view->state != apo::Exchange::State::idle)
            throw L"Missing profile request or worker";
        for (int c = 0; c < 2; ++c)
            juce::FloatVectorOperations::copy (view->stereo[c], block.getReadPointer (c), frames);
        view->frames = static_cast<unsigned> (frames);
        view->state = apo::Exchange::State::input;
        if (! SetEvent (request.get()) || WaitForSingleObject (answer.get(), 15) != WAIT_OBJECT_0
            || view->closed || view->state != apo::Exchange::State::output || view->frames != static_cast<unsigned> (frames))
            throw L"Late or invalid profile answer";
        // Only a private, bounded, checked copy may go back to Windows Audio.
        for (int c = 0; c < 2; ++c)
        {
            block.copyFrom (c, 0, view->stereo[c], frames);
            for (float sample : std::span (block.getReadPointer (c), static_cast<size_t> (frames)))
                if (! std::isfinite (sample) || std::abs (sample) > 0.005f)
                    throw L"Unsafe diagnostic profile output";
        }
        view->state = apo::Exchange::State::idle;
        apo::reply (source, block, frames);
        return frames;
    }
};
}
