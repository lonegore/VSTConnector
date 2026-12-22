# FST 0.177.0

Source: https://git.iem.at/zmoelnig/FST, tag `v0.177.0`, commit `30f49e6fe97cb822eaadcc6e1ae9941d004bff54`.
Licence: GPL-3.0-or-later (see `LICENSE`). Provenance: the authors document an independent
reverse-engineering effort made without the Steinberg SDK.

Only the three headers are included, laid out the way JUCE looks for them.

Local changes, 2026-12-22. All of them make a struct as large as the JUCE host or a plugin expects.
Without them memory is corrupted; `tests/PluginFormatTests.cpp` covers this.

- `MidiKeyName::keyName` holds `kVstMaxNameLen` characters. JUCE creates the struct on the stack.
- `VstSpeakerArrangement::speakers` holds 8 entries. JUCE (`juce_VSTCommon.h`, `allocate`) reserves
  extra memory only for channels beyond the eighth.
- `VstPinProperties` has 176 reserved bytes at its end. JUCE creates the struct on the stack and
  several released plugins write more than the 80 bytes FST describes (observed as a stack cookie
  failure in the host). 256 bytes in total leave a margin; the exact size is not known.
