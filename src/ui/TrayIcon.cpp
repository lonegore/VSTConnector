#include "ui/TrayIcon.h"

#include "ui/HeaderBar.h"

#include <windows.h>

#include <shellapi.h>

namespace
{

constexpr auto windowClassName = L"VSTConnectorTrayIcon";
constexpr UINT iconMessage = WM_APP + 1;

HINSTANCE instanceHandle()
{
    return static_cast<HINSTANCE> (juce::Process::getCurrentModuleInstanceHandle());
}

HICON loadIcon (LPCWSTR name, int widthMetric, int heightMetric)
{
    return static_cast<HICON> (LoadImageW (instanceHandle(), name, IMAGE_ICON,
                                          GetSystemMetrics (widthMetric), GetSystemMetrics (heightMetric), LR_SHARED));
}

LPCWSTR iconName (AppController::Status status)
{
    switch (status)
    {
        case AppController::Status::ready:
        case AppController::Status::running: return L"IDI_ICON1";
        case AppController::Status::stopped: return L"TRAY_STOPPED";
        case AppController::Status::muted:
        case AppController::Status::waiting: return L"TRAY_WARNING";
        case AppController::Status::error:   return L"TRAY_ERROR";
    }

    return L"IDI_ICON1";
}

template <size_t size>
void copyText (const juce::String& text, WCHAR (&target)[size])
{
    text.copyToUTF16 (target, sizeof (target));
}

} // namespace

struct TrayIcon::Native
{
    explicit Native (TrayIcon& icon) : owner (icon)
    {
        WNDCLASSEXW windowClass {};
        windowClass.cbSize = sizeof (windowClass);
        windowClass.lpfnWndProc = windowProc;
        windowClass.hInstance = instanceHandle();
        windowClass.lpszClassName = windowClassName;
        windowClass.hIcon = loadIcon (L"IDI_ICON1", SM_CXICON, SM_CYICON);
        windowClass.hIconSm = loadIcon (L"IDI_ICON1", SM_CXSMICON, SM_CYSMICON);
        RegisterClassExW (&windowClass);

        // Not a message-only window: those do not hear about a new taskbar or the end of the session.
        window = CreateWindowExW (0, windowClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instanceHandle(), nullptr);
        SetWindowLongPtrW (window, GWLP_USERDATA, reinterpret_cast<LONG_PTR> (this));

        // Process viewers can query this window directly while the main window is closed.
        SendMessageW (window, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM> (windowClass.hIcon));
        SendMessageW (window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM> (windowClass.hIconSm));

        data.cbSize = sizeof (data);
        data.hWnd = window;
        data.uID = 1;
        data.uCallbackMessage = iconMessage;
        data.uVersion = NOTIFYICON_VERSION_4;
    }

    ~Native()
    {
        Shell_NotifyIconW (NIM_DELETE, &data);
        DestroyWindow (window);
        UnregisterClassW (windowClassName, instanceHandle());
    }

    /** Creates or updates the icon. A restarted taskbar has forgotten it. */
    bool update()
    {
        if (data.hIcon == nullptr)
            return false;

        data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;

        if (Shell_NotifyIconW (NIM_MODIFY, &data))
            return true;

        return Shell_NotifyIconW (NIM_ADD, &data) && Shell_NotifyIconW (NIM_SETVERSION, &data);
    }

    static LRESULT CALLBACK windowProc (HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        static const auto taskbarCreated = RegisterWindowMessageW (L"TaskbarCreated");
        auto* self = reinterpret_cast<Native*> (GetWindowLongPtrW (window, GWLP_USERDATA));

        if (self == nullptr)
            return DefWindowProcW (window, message, wParam, lParam);

        if (message == taskbarCreated)
        {
            self->update();
            return 0;
        }

        if (message == WM_QUERYENDSESSION)
        {
            self->owner.onSessionEnd();
            return TRUE;
        }

        if (message == iconMessage && self->data.hIcon)
        {
            switch (LOWORD (lParam))
            {
                case NIN_SELECT:
                case NIN_KEYSELECT:  self->owner.onClick(); break;
                case WM_CONTEXTMENU: self->owner.showMenu(); break;
                default:             break;
            }

            return 0;
        }

        return DefWindowProcW (window, message, wParam, lParam);
    }

    TrayIcon& owner;
    HWND window = nullptr;
    NOTIFYICONDATAW data {};
};

TrayIcon::TrayIcon (AppController& appController, bool sessionEventsOnly) : controller (appController), native (std::make_unique<Native> (*this))
{
    if (sessionEventsOnly)
        return;
    controller.addChangeListener (this);
    refresh();
}

TrayIcon::~TrayIcon()
{
    controller.removeChangeListener (this);
}

void TrayIcon::refresh()
{
    const auto [text, status] = currentStatus (controller, "\n");
    const auto tooltip = "VST Connector" + juce::String (text.containsChar ('\n') ? "\n" : ": ") + text;

    if (tooltip == shownTooltip && shownStatus == status)
        return;

    shownTooltip = tooltip;
    copyText (tooltip, native->data.szTip);

    shownStatus = status;
    native->data.hIcon = loadIcon (iconName (status), SM_CXSMICON, SM_CYSMICON);
    native->update();
}

bool TrayIcon::isAvailable()
{
    return native->update();
}

void TrayIcon::showMessage (const juce::String& title, const juce::String& text)
{
    native->data.uFlags = NIF_INFO;
    copyText (title, native->data.szInfoTitle);
    copyText (text, native->data.szInfo);
    Shell_NotifyIconW (NIM_MODIFY, &native->data);
}

void TrayIcon::showMenu()
{
    // Without this the menu would stay open after a click elsewhere.
    SetForegroundWindow (native->window);
    makeMenu().showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}
