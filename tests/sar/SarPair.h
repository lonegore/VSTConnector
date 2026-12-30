#pragma once

#include "audio/SarPair.h"

#include <string>

namespace sar
{
constexpr size_t maxPairs = 7;
constexpr Word stressSeconds = 30 * 60;
constexpr auto engineId = L"597fd0f802104b36b8e4a2473e41c171";
constexpr auto replacementId = L"aad83f6c29414d31b41d1c26fd2bee48";

struct TestPair
{
    explicit TestPair(size_t index)
    {
        const auto number = std::to_wstring(index + 1);
        const auto suffix = index ? number : L"";
        playbackId = L"VstcSarTestPlayback" + suffix;
        recordingId = L"VstcSarTestRecording" + suffix;
        gate = L"Local\\VstcSarTestPair" + number;
        name = L"VST Connector Test";
        if (index)
            name += L" " + number;
    }

    std::wstring playbackId, recordingId, gate, name;

    static TestPair engine(const std::wstring& prefix, bool replaced = false)
    {
        TestPair pair(0);
        const auto id = replaced ? replacementId : engineId;
        pair.playbackId = std::wstring(L"VstcOut") + id;
        pair.recordingId = std::wstring(L"VstcIn") + id;
        pair.gate = prefix + L"EngineGate";
        pair.name = replaced ? L"VST Connector Test Engine Renamed" : L"VST Connector Test Engine";
        return pair;
    }
};
} // namespace sar
