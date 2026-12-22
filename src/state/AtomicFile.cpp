#include "state/AtomicFile.h"

#include "app/Strings.h"

#include <windows.h>

namespace
{

constexpr int replaceAttempts = 4, replacePauseMs = 25;

juce::Result failure (const juce::File& file)
{
    const auto code = GetLastError();
    return juce::Result::fail (tr (Text::fileWriteFailed, { file.getFullPathName(), juce::String (static_cast<int> (code)) }));
}

bool writeAndFlush (const juce::File& file, const juce::MemoryBlock& data)
{
    const auto handle = CreateFileW (file.getFullPathName().toWideCharPointer(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                     FILE_ATTRIBUTE_NORMAL, nullptr);

    if (handle == INVALID_HANDLE_VALUE)
        return false;

    DWORD written = 0;
    const auto size = static_cast<DWORD> (data.getSize());
    const auto ok = WriteFile (handle, data.getData(), size, &written, nullptr) && written == size && FlushFileBuffers (handle);
    const auto code = GetLastError();
    CloseHandle (handle);
    SetLastError (code);
    return ok;
}

} // namespace

juce::File backupOf (const juce::File& target)
{
    return target.getSiblingFile (target.getFileName() + ".bak");
}

juce::Result writeFileAtomically (const juce::File& target, const juce::String& text, bool preserveBackup)
{
    if (const auto result = target.getParentDirectory().createDirectory(); result.failed())
        return result;

    const juce::MemoryBlock data (text.toRawUTF8(), text.getNumBytesAsUTF8());
    const auto temporary = target.getSiblingFile (target.getFileName() + ".tmp");

    if (! writeAndFlush (temporary, data))
    {
        const auto result = failure (temporary);
        temporary.deleteFile();
        return result;
    }

    juce::MemoryBlock check;

    if (! temporary.loadFileAsData (check) || check != data)
    {
        temporary.deleteFile();
        return juce::Result::fail (tr (Text::fileVerifyFailed, { target.getFullPathName() }));
    }

    const auto from = temporary.getFullPathName();
    const auto to = target.getFullPathName();
    const auto backup = backupOf (target).getFullPathName();

    const auto replace = [&]
    {
        return target.existsAsFile()
                 ? ReplaceFileW (to.toWideCharPointer(), from.toWideCharPointer(), preserveBackup ? nullptr : backup.toWideCharPointer(),
                                 REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr) != FALSE
                 : MoveFileExW (from.toWideCharPointer(), to.toWideCharPointer(), MOVEFILE_WRITE_THROUGH) != FALSE;
    };

    // Virus scanners and backups hold a file for a moment.
    auto replaced = replace();
    for (int attempt = 1; ! replaced && attempt < replaceAttempts; ++attempt)
    {
        juce::Thread::sleep (replacePauseMs);
        replaced = replace();
    }

    if (! replaced)
    {
        const auto result = failure (target);
        temporary.deleteFile();
        return result;
    }

    return juce::Result::ok();
}
