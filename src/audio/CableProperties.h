#pragma once

#include "audio/Wasapi.h"
#include <functiondiscoverykeys_devpkey.h>
#include <propvarutil.h>

namespace cableProperties
{
// The Listen tab stores these on the recording endpoint.
inline constexpr PROPERTYKEY target { { 0x24dbb0fc, 0x9311, 0x4b3d, { 0x9c, 0xf0, 0x18, 0xff, 0x15, 0x56, 0x39, 0xd4 } }, 0 };
inline constexpr PROPERTYKEY listen { target.fmtid, 1 };

inline std::optional<juce::String> stringValue (IPropertyStore& store, const PROPERTYKEY& key)
{
    PROPVARIANT value {};
    std::optional<juce::String> result;
    if (SUCCEEDED (store.GetValue (key, &value)))
    {
        if (value.vt == VT_EMPTY)
            result.emplace();
        else if (value.vt == VT_LPWSTR && value.pwszVal)
            result.emplace (value.pwszVal);
    }
    PropVariantClear (&value);
    return result;
}

inline int listening (IPropertyStore& store)
{
    PROPVARIANT value {};
    int result = -1;
    if (SUCCEEDED (store.GetValue (listen, &value)))
    {
        if (value.vt == VT_EMPTY)
            result = 0;
        else if (value.vt == VT_BOOL)
            result = value.boolVal != VARIANT_FALSE;
    }
    PropVariantClear (&value);
    return result;
}

inline bool writeListen (IPropertyStore& store, const juce::String& identity, bool enabled)
{
    if (! identity.startsWith ("VstcIn") || wasapi::sarId (store) != identity)
        return false;
    PROPVARIANT value {};
    value.vt = VT_BOOL;
    value.boolVal = enabled ? VARIANT_TRUE : VARIANT_FALSE;
    // The Windows audio property store applies the switch on SetValue.
    return SUCCEEDED (store.SetValue (listen, value)) && listening (store) == static_cast<int> (enabled);
}

inline bool genericLabel (const juce::String& label)
{
    return label.equalsIgnoreCase ("Speakers") || label.equalsIgnoreCase ("Line In")
        || label.equalsIgnoreCase (juce::String::fromUTF8 ("Динамики"))
        || label.equalsIgnoreCase (juce::String::fromUTF8 ("Линейный вход"));
}

inline bool writeText (IPropertyStore& store, const PROPERTYKEY& key, const juce::String& text)
{
    PROPVARIANT value {};
    if (FAILED (InitPropVariantFromString (text.toWideCharPointer(), &value)))
        return false;
    const auto hr = store.SetValue (key, value);
    PropVariantClear (&value);
    return SUCCEEDED (hr) && stringValue (store, key) == text;
}

inline bool repairLabel (IPropertyStore& store, const juce::String& identity, const juce::String& name)
{
    const auto old = stringValue (store, PKEY_Device_DeviceDesc);
    return old && genericLabel (*old) && wasapi::sarId (store) == identity
        && writeText (store, PKEY_Device_DeviceDesc, name);
}

inline bool useLineIcon (IPropertyStore& store, const juce::String& identity)
{
    const auto icon = stringValue (store, PKEY_DeviceClass_IconPath);
    if (! identity.startsWith ("VstcOut") || ! icon || ! icon->equalsIgnoreCase ("%windir%\\system32\\mmres.dll,-3010")
        || wasapi::sarId (store) != identity)
        return false;
    return writeText (store, PKEY_DeviceClass_IconPath, icon->dropLastCharacters (1) + "2");
}
}
