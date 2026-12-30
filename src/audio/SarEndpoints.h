#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace sar
{
// SAR 0.14.0, driver/docs/behavior.md, appendix A: Create endpoint.
struct Endpoint
{
    std::uint32_t type, index, channelCount;
    wchar_t id[64], name[64];
};
static_assert (sizeof (Endpoint) == 268 && offsetof (Endpoint, id) == 12 && offsetof (Endpoint, name) == 140);

struct Endpoints
{
    Endpoint playback { 2, 0, 2, {}, {} };
    Endpoint recording { 1, 1, 2, {}, {} };

    static std::optional<Endpoints> make (std::wstring_view playbackId, std::wstring_view recordingId,
                                          std::wstring_view playbackName, std::wstring_view recordingName)
    {
        const auto copy = [] (wchar_t (&dest)[64], std::wstring_view text)
        {
            if (text.empty() || text.size() >= 64 || text.find (L'\0') != text.npos)
                return false;
            std::copy (text.begin(), text.end(), dest);
            return true;
        };
        Endpoints pair;
        if (playbackId == recordingId || ! copy (pair.playback.id, playbackId) || ! copy (pair.recording.id, recordingId)
            || ! copy (pair.playback.name, playbackName) || ! copy (pair.recording.name, recordingName))
            return std::nullopt;
        return pair;
    }
};
}
