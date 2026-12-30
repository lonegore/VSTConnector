#pragma once

#include "apo/CaptureBridge.h"

#include <memory>
#include <new>
#include <sddl.h>
#include <strsafe.h>

/** The Windows objects of one stream: a shared block and the event that announces a packet in it.

    The APO creates them, because only a service can put shared memory where another Windows session finds it.
    The names are free again as soon as the APO closes its handles. */
namespace apo
{

struct HandleCloser
{
    void operator() (HANDLE handle) const noexcept { CloseHandle (handle); }
};

struct ViewCloser
{
    void operator() (const void* view) const noexcept { UnmapViewOfFile (view); }
};

using Handle = std::unique_ptr<void, HandleCloser>;
using View = std::unique_ptr<Exchange, ViewCloser>;

/** Fixed buffers: nothing here may throw inside Windows Audio. */
struct SessionPlace
{
    static constexpr size_t maxLength = 200;
    wchar_t name[maxLength] {};
    wchar_t user[maxLength] {}; // the SID of the only user who may listen. Empty: the default access rights
};

inline constexpr auto systemPrefix = L"Global\\VstConnectorCapture-";

/** While a stream is being replaced, the old one may still hold the first name. */
inline constexpr int sessionSlots = 2;

struct SessionNames
{
    wchar_t block[SessionPlace::maxLength + 20] {}, request[SessionPlace::maxLength + 20] {};

    SessionNames (PCWSTR name, int slot) noexcept
    {
        StringCchPrintfW (block, ARRAYSIZE (block), L"%s-%d", name, slot);
        StringCchPrintfW (request, ARRAYSIZE (request), L"%s-%d-request", name, slot);
    }
};

/** The sound of the microphone is readable for Windows Audio and one user, nobody else. */
class SessionAccess
{
public:
    SessionAccess (PCWSTR user, PCWSTR userRights) noexcept
    {
        wchar_t rules[300] {};
        if (*user == 0)
            valid = true;
        else if (SUCCEEDED (StringCchPrintfW (rules, ARRAYSIZE (rules), L"D:P(A;;GA;;;LS)(A;;%s;;;%s)", userRights, user)))
            valid = ConvertStringSecurityDescriptorToSecurityDescriptorW (rules, SDDL_REVISION_1, &descriptor, nullptr) != FALSE;
        attributes.lpSecurityDescriptor = descriptor;
    }
    ~SessionAccess() { LocalFree (descriptor); }
    SessionAccess (const SessionAccess&) = delete;
    SessionAccess& operator= (const SessionAccess&) = delete;

    bool isValid() const noexcept { return valid; }
    SECURITY_ATTRIBUTES* get() noexcept { return descriptor != nullptr ? &attributes : nullptr; }

private:
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    SECURITY_ATTRIBUTES attributes { sizeof (SECURITY_ATTRIBUTES), nullptr, FALSE };
    bool valid = false;
};

/** The client's end. Create and destroy it outside the audio callback. */
class CaptureSession
{
public:
    CaptureSession() = default;
    ~CaptureSession() { close(); }
    CaptureSession (const CaptureSession&) = delete;
    CaptureSession& operator= (const CaptureSession&) = delete;

    /** An existing object belongs to somebody else and is never touched. */
    HRESULT open (const SessionPlace& place, PCWSTR endpointId, const BlockFormat& format) noexcept
    {
        SessionAccess blockAccess (place.user, L"0x20006");  // read, write and see the owner
        SessionAccess eventAccess (place.user, L"0x120000"); // wait, but not set
        if (! blockAccess.isValid() || ! eventAccess.isValid())
            return HRESULT_FROM_WIN32 (ERROR_INVALID_SID);

        DWORD failure = ERROR_ALREADY_EXISTS;
        for (int slot = 0; slot < sessionSlots; ++slot)
        {
            const SessionNames names (place.name, slot);
            Handle newEvent (CreateEventW (eventAccess.get(), FALSE, FALSE, names.request));
#if defined(VSTC_STREAM_SFX)
            if (! newEvent) failure = GetLastError();
#endif
            if (! newEvent || GetLastError() == ERROR_ALREADY_EXISTS)
                continue;
            Handle newBlock (CreateFileMappingW (INVALID_HANDLE_VALUE, blockAccess.get(), PAGE_READWRITE, 0, sizeof (Exchange), names.block));
#if defined(VSTC_STREAM_SFX)
            if (! newBlock) failure = GetLastError();
#endif
            if (! newBlock || GetLastError() == ERROR_ALREADY_EXISTS)
                continue;

            LARGE_INTEGER now;
            QueryPerformanceCounter (&now);
            View newView (static_cast<Exchange*> (MapViewOfFile (newBlock.get(), FILE_MAP_WRITE, 0, 0, sizeof (Exchange))));
            if (! newView)
                return HRESULT_FROM_WIN32 (GetLastError());
#if defined(VSTC_STREAM_SFX)
            new (newView.get()) Exchange();
            newView->left = 1; // No audio exchange until the observer identifies this exact stream.
            if (! publish (*newView, endpointId, format, static_cast<std::uint64_t> (now.QuadPart)))
#else
            if (! publish (*new (newView.get()) Exchange(), endpointId, format, static_cast<std::uint64_t> (now.QuadPart)))
#endif
                return E_INVALIDARG;

            requested = std::move (newEvent);
            block = std::move (newBlock);
            view = std::move (newView);
            return S_OK;
        }

        return HRESULT_FROM_WIN32 (failure);
    }

    void close() noexcept
    {
        if (! view)
            return;
        view->closed.store (1);
        SetEvent (requested.get());
        view.reset();
        block.reset();
        requested.reset();
    }

    Exchange* exchange() const noexcept { return view.get(); }
    HANDLE requestEvent() const noexcept { return requested.get(); }

private:
    Handle requested, block;
    View view;
};

} // namespace apo
