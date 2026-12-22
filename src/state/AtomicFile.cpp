#include "state/AtomicFile.h"

#include "app/Strings.h"

#include <windows.h>

namespace
{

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

juce::Result writeFileAtomically (const juce::File& target, const juce::String& text)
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

    const auto replaced = target.existsAsFile()
                            ? ReplaceFileW (to.toWideCharPointer(), from.toWideCharPointer(), backup.toWideCharPointer(),
                                            REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr)
                            : MoveFileExW (from.toWideCharPointer(), to.toWideCharPointer(), MOVEFILE_WRITE_THROUGH);

    if (! replaced)
    {
        const auto result = failure (target);
        temporary.deleteFile();
        return result;
    }

    return juce::Result::ok();
}
