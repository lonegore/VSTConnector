// Misbehaving "plugins" that prove the scanner survives third-party failures.

#include <windows.h>

extern "C" __declspec (dllexport) void* VSTPluginMain (void*)
{
#if defined(BROKEN_PLUGIN_CRASHES)
    RaiseException (EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 0, nullptr);
#else
    Sleep (INFINITE);
#endif
    return nullptr;
}
