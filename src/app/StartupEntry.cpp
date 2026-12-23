#include "app/StartupEntry.h"

#include "app/Strings.h"

#include <windows.h>

#include <shlobj.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace
{

constexpr int maxPathLength = 32768;

// IShellLink::GetPath expands 8.3 names, including those in parent directories.
juce::File longPath (const juce::File& file)
{
    juce::HeapBlock<wchar_t> path (maxPathLength);
    const auto length = GetLongPathNameW (file.getFullPathName().toWideCharPointer(), path, maxPathLength);
    return length > 0 && length < maxPathLength ? juce::File (juce::String (path.get())) : file;
}

struct Shortcut
{
    juce::File target;
    juce::String arguments;
};

juce::Result failure (HRESULT code)
{
    const auto text = tr (Text::reasonOther, { "0x" + juce::String::toHexString (static_cast<int> (code)) });
    return juce::Result::fail (tr (Text::startupFailed, { text }));
}

HRESULT readShortcut (const juce::File& file, Shortcut& result)
{
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> storage;
    juce::HeapBlock<wchar_t> text (maxPathLength, true);

    if (const auto code = CoCreateInstance (CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS (&link)); FAILED (code))
        return code;

    if (const auto code = link.As (&storage); FAILED (code))
        return code;

    if (const auto code = storage->Load (file.getFullPathName().toWideCharPointer(), STGM_READ); FAILED (code))
        return code;

    if (const auto code = link->GetPath (text, MAX_PATH, nullptr, 0); FAILED (code))
        return code;

    if (juce::File::isAbsolutePath (juce::String (text.get())))
        result.target = juce::File (juce::String (text.get()));

    if (const auto code = link->GetArguments (text, maxPathLength); FAILED (code))
        return code;

    result.arguments = juce::String (text.get()).trim();
    return S_OK;
}

HRESULT writeShortcut (const juce::File& file, const juce::File& target, const juce::String& arguments)
{
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> storage;

    if (const auto code = CoCreateInstance (CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS (&link)); FAILED (code))
        return code;

    if (const auto code = link->SetPath (target.getFullPathName().toWideCharPointer()); FAILED (code))
        return code;

    if (const auto code = link->SetArguments (arguments.toWideCharPointer()); FAILED (code))
        return code;
    link->SetWorkingDirectory (target.getParentDirectory().getFullPathName().toWideCharPointer());

    if (const auto code = link.As (&storage); FAILED (code))
        return code;

    return storage->Save (file.getFullPathName().toWideCharPointer(), TRUE);
}

} // namespace

StartupEntry::StartupEntry (const juce::File& startupFolder, const juce::File& program, bool engine, const juce::File& testFolder)
    : shortcut (startupFolder.getChildFile (engine ? "VST Connector APO.lnk" : "VST Connector.lnk")), executable (longPath (program)),
      arguments (engine ? engineArgument : argument)
{
    if (testFolder != juce::File())
        arguments += " --test-folder=" + testFolder.getFullPathName().quoted();
}

juce::File StartupEntry::userStartupFolder()
{
    PWSTR path = nullptr;
    const auto found = SUCCEEDED (SHGetKnownFolderPath (FOLDERID_Startup, 0, nullptr, &path));
    const auto folder = found ? juce::File (juce::String (path)) : juce::File();
    CoTaskMemFree (path);
    return folder;
}

bool StartupEntry::ownsShortcut() const
{
    Shortcut found;
    return shortcut.existsAsFile() && SUCCEEDED (readShortcut (shortcut, found)) && found.arguments == arguments
        && found.target.getFileName().equalsIgnoreCase (executable.getFileName());
}

bool StartupEntry::isEnabled() const
{
    Shortcut found;
    if (! ownsShortcut() || FAILED (readShortcut (shortcut, found)))
        return false;
    // Trying a portable beta must not redirect a working APO login shortcut to a temporary folder.
    return found.target == executable || (arguments == engineArgument && juce::String (VSTC_RELEASE).contains ("-beta")
                                           && found.target.existsAsFile());
}

bool StartupEntry::isDisabledByWindows() const
{
    // The Task Manager keeps its own switch: 12 bytes, the lowest bit of the first one means "off".
    BYTE data[12] {};
    DWORD bytes = sizeof (data);
    const auto result = RegGetValueW (HKEY_CURRENT_USER,
                                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\StartupFolder",
                                      shortcut.getFileName().toWideCharPointer(), RRF_RT_REG_BINARY, nullptr, data, &bytes);
    return result == ERROR_SUCCESS && bytes > 0 && (data[0] & 1) != 0 && shortcut.getParentDirectory() == userStartupFolder();
}

juce::Result StartupEntry::setEnabled (bool shouldBeEnabled)
{
    // A file with our name that is not ours stays as it is.
    if (shortcut.exists() && ! ownsShortcut())
        return shouldBeEnabled ? juce::Result::fail (tr (Text::startupFailed, { shortcut.getFullPathName() })) : juce::Result::ok();

    if (shouldBeEnabled)
    {
        if (const auto code = writeShortcut (shortcut, executable, arguments); FAILED (code))
            return failure (code);
    }
    else if (shortcut.exists() && DeleteFileW (shortcut.getFullPathName().toWideCharPointer()) == 0)
    {
        return failure (HRESULT_FROM_WIN32 (GetLastError()));
    }

    return isEnabled() == shouldBeEnabled ? juce::Result::ok()
                                          : juce::Result::fail (tr (Text::startupFailed, { shortcut.getFullPathName() }));
}
