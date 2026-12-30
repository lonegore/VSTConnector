# Third-party components

VST Connector is distributed under AGPL-3.0-only. It uses:

| Component | Version | Licence | Use |
|---|---|---|---|
| [JUCE](https://github.com/juce-framework/JUCE) | 8.0.18-security, commit `e929d107f59a7d14d826236bbe66fcc4ee46fdc8` | AGPL-3.0 (alternatively commercial) | Framework; downloaded and verified by CMake |
| [VST 3 SDK](https://github.com/steinbergmedia/vst3sdk) | 3.8.0, included in JUCE | MIT | VST3 hosting |
| Steinberg ASIO SDK | Bundled with JUCE | GPL-3.0, see `licenses/ASIO.txt` | ASIO driver support |
| [FST](https://git.iem.at/zmoelnig/FST) | 0.177.0, commit `30f49e6fe97cb822eaadcc6e1ae9941d004bff54`, modified | GPL-3.0-or-later | VST2 interface; changes documented in the source tree at `third_party/fst/VSTCONNECTOR-CHANGES.md` |

For the Windows file chooser, `cmake/Dependencies.cmake` builds a private copy with JUCE's
simulated Home and End keystrokes disabled. This keeps global keyboard shortcuts from firing.

Code inside the JUCE modules that is compiled into the program:

| Component | Licence |
|---|---|
| HarfBuzz | Old MIT |
| SheenBidi | Apache-2.0 |
| libpng, zlib | zlib/libpng |
| jpeglib | Independent JPEG Group |
| LV2 headers | ISC |

"This software is based in part on the work of the Independent JPEG Group."

GPL-3.0-or-later code may be combined with AGPL-3.0 code under section 13 of both licences. The
portable archive contains the full licence texts in `licenses`. FST documents that it was written
without the Steinberg SDK; no Steinberg VST2 file is used, included or needed.

Everything else, including icons, was made for this project. The interface uses fonts installed with
Windows and includes none. Plugins and virtual audio drivers are not distributed.

The optional virtual device feature communicates with a separately installed
[Synchronous Audio Router 0.14.0.433](https://github.com/eiz/SynchronousAudioRouter/releases/tag/v0.14.0)
using its [documented interface](https://github.com/eiz/SynchronousAudioRouter/blob/v0.14.0/driver/docs/behavior.md).
The upstream kernel driver is [MIT-licensed](https://github.com/eiz/SynchronousAudioRouter/blob/v0.14.0/driver/LICENSE);
the upstream user-mode tools have separate licensing terms. The application does not load SAR's ASIO client.
When the driver is unavailable, **Install SAR** downloads the official x64 MSI from
the upstream release on request. The app checks its size, SHA-256 and Windows
signature before opening the installer. The user completes setup in the MSI wizard.
