#include "TestSupport.h"

#include <windows.h>

void test::pumpMessages (int milliseconds)
{
    const auto end = GetTickCount64() + static_cast<ULONGLONG> (milliseconds);

    for (auto now = GetTickCount64(); now < end; now = GetTickCount64())
    {
        MsgWaitForMultipleObjects (0, nullptr, FALSE, static_cast<DWORD> (end - now), QS_ALLINPUT);

        for (MSG message; PeekMessageW (&message, nullptr, 0, 0, PM_REMOVE);)
        {
            TranslateMessage (&message);
            DispatchMessageW (&message);
        }
    }
}

bool test::pumpUntil (const std::function<bool()>& condition, int timeoutMs)
{
    const auto end = GetTickCount64() + static_cast<ULONGLONG> (timeoutMs);

    while (! condition())
    {
        if (GetTickCount64() > end)
            return false;

        pumpMessages (10);
    }

    return true;
}

test::TemporaryFolder::TemporaryFolder()
    : path (juce::File::getSpecialLocation (juce::File::tempDirectory)
                .getNonexistentChildFile (juce::String::fromUTF8 ("vstc тест "), juce::Uuid().toString(), false))
{
    path.createDirectory();
}

test::TemporaryFolder::~TemporaryFolder()
{
    path.deleteRecursively();
}
