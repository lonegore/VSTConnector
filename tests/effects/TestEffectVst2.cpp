// A minimal VST2 effect written directly against the FST header. It does not share any
// code with the JUCE host under test, so an ABI mistake cannot cancel itself out.

#include "TestEffectDsp.h"

#include <cstring>
#include <windows.h>

#include <pluginterfaces/vst2.x/aeffect.h>
#include <pluginterfaces/vst2.x/aeffectx.h>

namespace
{

constexpr int uniqueId = 0x56435432; // 'VCT2'
constexpr int chunkMagic = 0x31544356;

struct Chunk
{
    int magic;
    float values[TestEffectDsp::numParameters];
};

struct TestEffect
{
    AEffect effect {};
    AEffectDispatcherProc host {};
    TestEffectDsp dsp;
    Chunk chunk {};
    ERect editorBounds { 0, 0, 120, 320 };
    HWND editor {};
};

TestEffect& self (AEffect* effect) { return *static_cast<TestEffect*> (effect->object); }

void copyText (void* destination, const char* text, size_t capacity)
{
    strncpy_s (static_cast<char*> (destination), capacity, text, _TRUNCATE);
}

void setParameter (AEffect* effect, int index, float value)
{
    auto& plugin = self (effect);

    if (index < 0 || index >= TestEffectDsp::numParameters)
        return;

    plugin.dsp.values[static_cast<size_t> (index)] = value;

    if (index == TestEffectDsp::latency)
    {
        effect->initialDelay = plugin.dsp.latencySamples();
        plugin.host (effect, audioMasterIOChanged, 0, 0, nullptr, 0.0f);
    }
}

float getParameter (AEffect* effect, int index)
{
    return index >= 0 && index < TestEffectDsp::numParameters ? self (effect).dsp.values[static_cast<size_t> (index)]
                                                               : 0.0f;
}

void processReplacing (AEffect* effect, float** inputs, float** outputs, int numFrames)
{
    for (int channel = 0; channel < 2; ++channel)
        if (inputs[channel] != outputs[channel])
            std::memcpy (outputs[channel], inputs[channel], static_cast<size_t> (numFrames) * sizeof (float));

    self (effect).dsp.process (outputs, 2, numFrames);
}

t_fstPtrInt dispatcher (AEffect* effect, int opcode, int index, t_fstPtrInt value, void* const pointer, float)
{
    static constexpr const char* names[] = { "Amount", "Op", "Latency" };
    auto& plugin = self (effect);

    switch (opcode)
    {
        case effClose:
            delete &plugin;
            return 0;

        case effGetParamName:
            if (index >= 0 && index < TestEffectDsp::numParameters)
                copyText (pointer, names[index], 8);
            return 0;

        case effMainsChanged:
            if (value != 0)
                plugin.dsp.reset();
            return 0;

        case effEditGetRect:
            *static_cast<ERect**> (pointer) = &plugin.editorBounds;
            return 1;

        case effEditOpen:
            plugin.editor = CreateWindowExW (0, L"STATIC", L"Test VST2 editor", WS_CHILD | WS_VISIBLE, 0, 0, 320, 120,
                                             static_cast<HWND> (pointer), nullptr, nullptr, nullptr);
            return plugin.editor != nullptr ? 1 : 0;

        case effEditClose:
            DestroyWindow (plugin.editor);
            plugin.editor = nullptr;
            return 0;

        case effGetChunk:
            plugin.chunk.magic = chunkMagic;
            std::copy (plugin.dsp.values.begin(), plugin.dsp.values.end(), plugin.chunk.values);
            *static_cast<void**> (pointer) = &plugin.chunk;
            return sizeof (Chunk);

        case effSetChunk:
        {
            Chunk incoming {};

            if (value != sizeof (Chunk))
                return 0;

            std::memcpy (&incoming, pointer, sizeof (Chunk));

            if (incoming.magic != chunkMagic)
                return 0;

            for (int i = 0; i < TestEffectDsp::numParameters; ++i)
                setParameter (effect, i, incoming.values[i]);

            return 1;
        }

        case effGetPlugCategory:  return kPlugCategEffect;
        case effGetVstVersion:    return kVstVersion;
        case effGetVendorVersion: return 1000;

        case effGetInputProperties:
        case effGetOutputProperties:
            // Released plugins write more than the documented fields; the host has to leave room.
            std::memset (pointer, 0, 128);
            return 0;

        case effGetEffectName:
        case effGetProductString:
            copyText (pointer, "Test Gain", 32);
            return 1;

        case effGetVendorString:
            copyText (pointer, "Test Vendor", 32);
            return 1;

        default:
            return 0;
    }
}

} // namespace

extern "C" __declspec (dllexport) AEffect* VSTPluginMain (AEffectDispatcherProc host)
{
    if (host == nullptr || host (nullptr, audioMasterVersion, 0, 0, nullptr, 0.0f) == 0)
        return nullptr;

    auto* plugin = new TestEffect();
    auto& effect = plugin->effect;

    effect.magic = 0x56737450; // 'VstP'
    effect.dispatcher = dispatcher;
    effect.setParameter = setParameter;
    effect.getParameter = getParameter;
    effect.processReplacing = processReplacing;
    effect.numPrograms = 1;
    effect.numParams = TestEffectDsp::numParameters;
    effect.numInputs = 2;
    effect.numOutputs = 2;
    effect.flags = effFlagsHasEditor | effFlagsCanReplacing | effFlagsProgramChunks;
    effect.object = plugin;
    effect.uniqueID = uniqueId;
    effect.version = 1000;
    plugin->host = host;

    return &effect;
}
