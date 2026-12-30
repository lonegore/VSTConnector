#include "app/Updates.h"
#include "app/Sha256.h"

#include <windows.h>
#include <winhttp.h>
#include <array>

namespace
{
constexpr int maxPackage = 32 * 1024 * 1024;
constexpr int maxProgram = 64 * 1024 * 1024;
constexpr auto repository = "/lonegore/VSTConnector/releases";

using Version = std::array<int, 3>;

std::optional<Version> parseVersion (const juce::String& value)
{
    const auto parts = juce::StringArray::fromTokens (value, ".", "");
    if (parts.size() != 3)
        return {};

    Version result {};
    for (int i = 0; i < 3; ++i)
    {
        const auto& part = parts[i];
        if (part.isEmpty() || part.length() > 5 || ! part.containsOnly ("0123456789")
            || (part.length() > 1 && part.startsWithChar ('0')) || part.getIntValue() > 65535)
            return {};
        result[static_cast<size_t> (i)] = part.getIntValue();
    }
    return result;
}

using InternetHandle = std::unique_ptr<void, decltype (&WinHttpCloseHandle)>;

juce::MemoryBlock fetch (const wchar_t* host, const juce::String& path, size_t limit, bool allowRedirects)
{
    const InternetHandle session (WinHttpOpen (L"VSTConnector", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0), WinHttpCloseHandle);
    if (! session || ! WinHttpSetTimeouts (session.get(), 5000, 8000, 8000, 10000))
        return {};

    const InternetHandle connection (WinHttpConnect (session.get(), host, INTERNET_DEFAULT_HTTPS_PORT, 0), WinHttpCloseHandle);
    if (! connection)
        return {};

    const InternetHandle request (WinHttpOpenRequest (connection.get(), L"GET", path.toWideCharPointer(), nullptr, nullptr, nullptr,
                                                       WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH), WinHttpCloseHandle);
    DWORD policy = allowRedirects ? WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP : WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (! request || ! WinHttpSetOption (request.get(), WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof (policy))
        || ! WinHttpSendRequest (request.get(), nullptr, 0, nullptr, 0, 0, 0) || ! WinHttpReceiveResponse (request.get(), nullptr))
        return {};

    DWORD status = 0, length = sizeof (status);
    if (! WinHttpQueryHeaders (request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &length, nullptr)
        || status != 200)
        return {};

    const auto deadline = GetTickCount64() + 60000;
    juce::MemoryOutputStream body;
    std::array<char, 32768> buffer;
    while (GetTickCount64() < deadline)
    {
        DWORD received = 0;
        if (! WinHttpReadData (request.get(), buffer.data(), static_cast<DWORD> (buffer.size()), &received)
            || body.getDataSize() + received > limit)
            return {};
        if (received == 0)
            return body.getMemoryBlock();
        body.write (buffer.data(), received);
    }
    return {};
}

std::optional<Version> programVersion (const juce::File& file, HANDLE input)
{
    IMAGE_DOS_HEADER dos {};
    IMAGE_NT_HEADERS64 nt {};
    DWORD read {};
    if (! ReadFile (input, &dos, sizeof (dos), &read, nullptr) || read != sizeof (dos) || dos.e_magic != IMAGE_DOS_SIGNATURE
        || dos.e_lfanew < static_cast<LONG> (sizeof (dos)) || SetFilePointer (input, dos.e_lfanew, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER
        || ! ReadFile (input, &nt, sizeof (nt), &read, nullptr) || read != sizeof (nt) || nt.Signature != IMAGE_NT_SIGNATURE
        || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC
        || (nt.FileHeader.Characteristics & (IMAGE_FILE_DLL | IMAGE_FILE_EXECUTABLE_IMAGE)) != IMAGE_FILE_EXECUTABLE_IMAGE)
        return {};

    const auto path = file.getFullPathName().toWideCharPointer();
    const auto size = GetFileVersionInfoSizeW (path, nullptr);
    if (size == 0 || size > 1024 * 1024)
        return {};
    juce::MemoryBlock info (size);
    void* data = nullptr;
    UINT length = 0;
    if (! GetFileVersionInfoW (path, 0, size, info.getData()) || ! VerQueryValueW (info.getData(), L"\\", &data, &length)
        || length < sizeof (VS_FIXEDFILEINFO))
        return {};
    const auto& fixed = *static_cast<VS_FIXEDFILEINFO*> (data);
    // JUCE's resource omits FILETYPE. The PE header identifies the executable.
    if (fixed.dwSignature != VS_FFI_SIGNATURE || (fixed.dwFileType != VFT_UNKNOWN && fixed.dwFileType != VFT_APP)
        || LOWORD (fixed.dwFileVersionLS) != 0
        || ! VerQueryValueW (info.getData(), L"\\StringFileInfo\\040904E4\\ProductName", &data, &length)
        || length != 14 || std::wmemcmp (static_cast<const wchar_t*> (data), L"VST Connector", 14) != 0)
        return {};
    return Version { HIWORD (fixed.dwFileVersionMS), LOWORD (fixed.dwFileVersionMS), HIWORD (fixed.dwFileVersionLS) };
}

using FileHandle = std::unique_ptr<void, decltype (&CloseHandle)>;
FileHandle openImage (const juce::File& file, DWORD access)
{
    const auto handle = CreateFileW (file.getFullPathName().toWideCharPointer(), access, FILE_SHARE_READ, nullptr,
                                     OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    return FileHandle (handle == INVALID_HANDLE_VALUE ? nullptr : handle, CloseHandle);
}
} // namespace

namespace updates
{
juce::String Release::packageName() const { return "VST-Connector-" + version + "-x64"; }

juce::String Release::downloadUrl() const
{
    return juce::String ("https://github.com") + repository + "/download/v" + version + "/" + packageName() + ".zip";
}

Result parseRelease (const juce::String& json, const juce::String& installed)
{
    const auto root = juce::JSON::parse (json);
    const auto tag = root["tag_name"].toString();
    Release release { tag.substring (1), {} };
    const auto latest = parseVersion (release.version);
    const auto beta = installed.fromFirstOccurrenceOf ("-beta.", false, false);
    const bool isBeta = beta.isNotEmpty() && beta.containsOnly ("0123456789");
    const auto local = parseVersion (isBeta ? installed.upToFirstOccurrenceOf ("-beta.", false, false) : installed);
    if (! latest || ! local || ! tag.startsWithChar ('v') || ! root["draft"].isBool() || ! root["prerelease"].isBool()
        || static_cast<bool> (root["draft"]) || static_cast<bool> (root["prerelease"]))
        return { Status::checkFailed };
    if (*latest < *local || (*latest == *local && ! isBeta))
        return { Status::current };

    if (const auto* assets = root["assets"].getArray())
        for (const auto& asset : *assets)
            if (asset["name"].toString() == release.packageName() + ".zip" && asset["browser_download_url"].toString() == release.downloadUrl())
            {
                const auto digest = asset["digest"].toString();
                const auto size = static_cast<juce::int64> (asset["size"]);
                if (size > 0 && size <= maxPackage && digest.startsWith ("sha256:") && digest.length() == 71
                    && digest.substring (7).containsOnly ("0123456789abcdef"))
                {
                    release.digest = digest.substring (7);
                    release.bytes = static_cast<int> (size);
                }
                return { Status::available, release };
            }
    return { Status::checkFailed };
}

Result check (const juce::String& installed)
{
    const auto json = fetch (L"api.github.com", juce::String ("/repos") + repository + "/latest", 1024 * 1024, false);
    if (json.isEmpty() || ! juce::CharPointer_UTF8::isValidString (static_cast<const char*> (json.getData()), static_cast<int> (json.getSize())))
        return { Status::checkFailed };
    return parseRelease (json.toString(), installed);
}

juce::MemoryBlock verifyPackage (const Release& release, const juce::MemoryBlock& bytes)
{
    if (release.bytes <= 0 || release.bytes > maxPackage || bytes.getSize() != static_cast<size_t> (release.bytes))
        return {};

    if (const auto hash = sha256 (bytes); hash.isEmpty() || hash != release.digest)
        return {};

    juce::MemoryInputStream stream (bytes, false);
    juce::ZipFile zip (stream);
    const auto name = release.packageName() + "/VST Connector.exe";
    const auto index = zip.getIndexOfFileName (name);
    const auto* entry = zip.getEntry (index);
    if (! entry || entry->filename != name || entry->isSymbolicLink || entry->uncompressedSize <= 0 || entry->uncompressedSize > maxProgram)
        return {};

    std::unique_ptr<juce::InputStream> input (zip.createStreamForEntry (index));
    juce::MemoryBlock program;
    if (! input || input->readIntoMemoryBlock (program, entry->uncompressedSize + 1) != static_cast<size_t> (entry->uncompressedSize))
        return {};
    return program;
}

Result download (const Release& release)
{
    if (release.bytes <= 0 || release.bytes > maxPackage || ! parseVersion (release.version))
        return { Status::downloadFailed, release };
    const auto path = release.downloadUrl().fromFirstOccurrenceOf ("github.com", false, false);
    auto program = verifyPackage (release, fetch (L"github.com", path, static_cast<size_t> (release.bytes), true));
    return { program.isEmpty() ? Status::downloadFailed : Status::ready, release, std::move (program) };
}

bool Worker::start (const Release& release)
{
    if (job.valid() && ! finished())
        return false;
    job = std::async (std::launch::async, [release] { return release.version.isEmpty() ? check (VSTC_RELEASE) : download (release); });
    return true;
}

bool Worker::finished() const
{
    return job.valid() && job.wait_for (std::chrono::seconds (0)) == std::future_status::ready;
}

Result Worker::take() { return job.get(); }

bool install (const Result& result, const juce::File& program, const juce::File& testFolder)
{
    const auto version = parseVersion (result.release.version);
    if (result.status != Status::ready || ! version || result.executable.isEmpty() || ! program.existsAsFile())
        return false;

    const juce::TemporaryFile staging (program);
    const auto& file = staging.getFile();
    if (! file.replaceWithData (result.executable.getData(), result.executable.getSize())
        || programVersion (file, openImage (file, GENERIC_READ).get()) != version)
        return false;

    // On Windows a running image can be renamed, but cannot be overwritten.
    const auto backup = program.getSiblingFile (program.getFileName() + ".previous").getNonexistentSibling (false);
    const auto move = [] (const juce::File& from, const juce::File& to)
    {
        return MoveFileW (from.getFullPathName().toWideCharPointer(), to.getFullPathName().toWideCharPointer()) != FALSE;
    };
    if (! move (program, backup))
        return false;
    if (move (file, program))
    {
        auto command = program.getFullPathName().quoted() + " --wait-for-update=" + juce::String (GetCurrentProcessId());
        if (testFolder != juce::File())
            command += " --test-folder=" + testFolder.getFullPathName().quoted();
        STARTUPINFOW startup {};
        startup.cb = sizeof (startup);
        PROCESS_INFORMATION process {};
        if (CreateProcessW (program.getFullPathName().toWideCharPointer(), const_cast<wchar_t*> (command.toWideCharPointer()),
                            nullptr, nullptr, FALSE, 0, nullptr, program.getParentDirectory().getFullPathName().toWideCharPointer(), &startup, &process))
        {
            CloseHandle (process.hThread);
            CloseHandle (process.hProcess);
            return true;
        }
        move (program, file);
    }
    move (backup, program);
    return false;
}

void cleanPrevious (const juce::File& program)
{
    const auto current = parseVersion (VSTC_VERSION);
    if (! current) return;
    const auto prefix = program.getFileNameWithoutExtension() + ".";
    for (const auto& file : program.getParentDirectory().findChildFiles (juce::File::findFiles, false, "*.previous"))
    {
        const auto stem = file.getFileNameWithoutExtension();
        if (! stem.startsWithIgnoreCase (prefix)) continue;
        const auto suffix = stem.substring (prefix.length());
        const auto number = suffix.substring (3);
        const bool numbered = suffix.startsWithIgnoreCase ("exe") && (number.isEmpty()
            || (number.containsOnly ("0123456789") && ! number.startsWithChar ('0') && number.getLargeIntValue() >= 2));
        const bool hashed = suffix.length() == 8 && suffix.containsOnly ("0123456789abcdefABCDEF");
        if (! numbered && ! hashed) continue;

        // Keep the same file locked from inspection through deletion. Busy copies wait until next launch.
        const auto handle = openImage (file, GENERIC_READ | DELETE);
        BY_HANDLE_FILE_INFORMATION info {};
        if (! handle || ! GetFileInformationByHandle (handle.get(), &info) || info.nNumberOfLinks != 1
            || (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
            || info.nFileSizeHigh || info.nFileSizeLow > maxProgram) continue;
        const auto version = programVersion (file, handle.get());
        if (! version || *version > *current) continue;
        if (hashed)
        {
            juce::MemoryBlock bytes (info.nFileSizeLow);
            DWORD read {};
            if (SetFilePointer (handle.get(), 0, nullptr, FILE_BEGIN) != 0
                || ! ReadFile (handle.get(), bytes.getData(), info.nFileSizeLow, &read, nullptr)
                || read != info.nFileSizeLow || ! sha256 (bytes).startsWithIgnoreCase (suffix)) continue;
        }
        FILE_DISPOSITION_INFO remove { TRUE };
        SetFileInformationByHandle (handle.get(), FileDispositionInfo, &remove, sizeof (remove));
    }
}

void waitForPreviousInstance (const juce::StringArray& arguments)
{
    if (! arguments[0].startsWith ("--wait-for-update="))
        return;
    const auto pid = static_cast<DWORD> (arguments[0].fromFirstOccurrenceOf ("=", false, false).getLargeIntValue());
    if (const auto process = OpenProcess (SYNCHRONIZE, FALSE, pid))
    {
        WaitForSingleObject (process, 60000);
        CloseHandle (process);
    }
}
} // namespace updates
