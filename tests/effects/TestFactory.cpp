#include <windows.h>
#include <cwchar>

#undef GetPluginFactory
namespace Steinberg { class IPluginFactory; }
extern "C" Steinberg::IPluginFactory* __stdcall makeTestFactory();

// The tests can pause a cold start until the host's message loop releases it.
extern "C" __declspec(dllexport) Steinberg::IPluginFactory* __stdcall GetPluginFactory()
{
    wchar_t name[96] {};
    swprintf_s (name, L"Local\\VstcFactoryStarted-%lu", GetCurrentProcessId());
    if (auto started = OpenEventW (EVENT_MODIFY_STATE, FALSE, name))
    {
        swprintf_s (name, L"Local\\VstcFactoryContinue-%lu", GetCurrentProcessId());
        auto resume = OpenEventW (SYNCHRONIZE, FALSE, name);
        SetEvent (started);
        CloseHandle (started);
        if (resume != nullptr)
        {
            WaitForSingleObject (resume, 5000);
            CloseHandle (resume);
        }
    }
    return makeTestFactory();
}
