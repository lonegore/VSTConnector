#include "app/Sha256.h"

#include <windows.h>

#include <bcrypt.h>

juce::String sha256 (const juce::MemoryBlock& bytes)
{
    BYTE hash[32] {};
    auto* data = const_cast<PUCHAR> (static_cast<const BYTE*> (bytes.getData()));
    if (BCryptHash (BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, data, static_cast<ULONG> (bytes.getSize()), hash, sizeof (hash)) != 0)
        return {};
    return juce::String::toHexString (hash, sizeof (hash), 0);
}
