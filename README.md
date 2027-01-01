<h1 align="center"><img src="docs/assets/icon.png" width="32" height="32" alt=""> VST Connector</h1>

<h2 align="center">Apply VST2 and VST3 effects directly to individual apps and microphones</h2>

<p align="center">Free, open-source VST host for <strong>Windows 10 and 11 x64</strong>.<br>
Give Discord a compressor, EQ your browser and leave music untouched, even through the same headphones.
Clean up your microphone with plugins and select it as usual in Discord or OBS.</p>

<p align="center">No DAW required. On compatible devices, you can work without a virtual cable.<br>
You can also create virtual cables and change your voice speed and pitch right in the app.</p>

<p align="center">
  <a href="https://github.com/lonegore/VSTConnector/releases/download/v0.7.2/VST-Connector-0.7.2-x64.zip"><img src="docs/assets/download-en.png" width="298" alt="Download VST Connector for Windows 10 / 11 x64 (ZIP)"></a>
</p>

<p align="center"><a href="docs/README.ru.md">Русский</a> · <a href="https://lonegore.github.io/VSTConnector/">Website &amp; voice demo</a> · <a href="https://github.com/lonegore/VSTConnector/releases">Releases</a> · <a href="docs/GUIDE.md">User guide</a></p>

![Separate profiles for Discord.exe, chrome.exe, Spotify.exe and a USB microphone with a three-plugin voice chain](docs/screenshots/0.7.2/overview-en.png)

**Compressor, Equalizer and Limiter are built in.** Add them to Discord or your microphone without installing or scanning plugins. The screenshots use simulated devices and levels.

## What can I do with it?

| I want to… | Use |
|---|---|
| Balance loud and quiet voices in Discord without touching the game | [Cable-free SFX](#cable-free-sfx) for `Discord.exe` |
| Reduce background noise and even out my voice in calls and recordings | [Cable-free APO](#cable-free-apo) on the microphone |
| Send one app to OBS as a separate audio input | [Via cable → Virtual cable](#via-cable) |
| Slow down or speed up my voice without plugins | [Voice speed](#voice-speed) with automatic pause detection |
| Correct the sound of everything in my headphones | [An output APO](#headphones-and-speakers) |
| Play through an amp plugin and share guitar and voice together | [Guitar through ASIO](#guitar-through-asio) |
| Mix VST2 and VST3 and reuse the same settings across apps | [Plugins and profiles](#plugins-and-profiles) |

## Quick start

1. Extract the ZIP to a writable folder and run `VST Connector.exe`. For SFX, run it as administrator.
2. Start with **Plugins → Built-in**. For additional 64-bit VST2 or VST3 effects, add trusted **Folders** and click **Scan**.
3. Open **Cable-free**. Select **+ Add application** for an EXE or **+ Add input** for a microphone.
4. Choose a profile or create one with **+**. Add effects from **Plugins** and check the level meter.

> **Before connecting SFX or installing APO:** both require administrator approval and can briefly interrupt audio.
> VST Connector disables **Protected Audio DG system-wide** so Windows can load its component.
> This can affect DRM-protected audio. Removing the last VST Connector APO or SFX restores the previous value
> unless another program changed it. Finish calls and recordings before setup.

## Process one application without a cable

### Cable-free SFX

1. Play audio in the app. Open **Cable-free → + Add application** and select its EXE. Use **Browse for EXE…** if needed.
2. If the output needs setup, select it, click **Connect SFX** and confirm the Windows changes.
   Setup finds a compatible connection automatically. Click the **sliders icon** between + and × to reopen settings.
3. Choose a profile with active effects and click **Apply**. Keep VST Connector open or in the tray.

If the meters stay idle during playback, click **Check output** for a silent test.
Make sure the app itself uses the same output.

If SFX is unavailable, choose **Use SAR**. Click **Install SAR** if prompted, finish setup, select your headphones and click **Apply**.
For Discord voice, join a call. If voices still bypass the effects, choose **Discord → Voice & Video → Output Device → VST Connector - Discord**.

The app must play through the selected output. A browser EQ affects audio from the selected EXE,
including its notifications. Other EXEs on the same headphones keep their own sound.
Use the row's power button to compare. **Disconnect SFX** affects every app on that output.

![Discord with built-in compression, EQ and limiting, and a separate USB microphone chain with Noise Gate, De-Esser and Voice Comp](docs/screenshots/0.7.2/application-profile-en.png)

Click an app name to group several EXEs. They share the profile, output and mode, with separate plugin instances.
You can select up to 16 EXEs across all rows. [Grouping and output settings](docs/GUIDE.md#process-one-application-without-a-cable)

## Cable-free APO

1. On **Cable-free**, select your microphone. Add a noise suppressor, EQ or compressor from **Plugins**.
2. Click **Install APO**, approve the prompt and restart the device if requested.
3. In Discord, OBS or your recording app, select **the same microphone**. Use **Listen** with headphones to check it.

Every app receiving that input through APO hears the processed voice. **RAW streams and unsupported formats
bypass both effects and mute.** Use hardware mute for privacy. Audio can pass through unchanged while plugins load.

![Microphone effects and monitoring](docs/screenshots/0.7.2/direct-en.png)

## Via cable

Use an existing virtual audio cable, or create one in VST Connector for a separate recording input.

1. Open **Via cable → Virtual cable → + Add cable**. Choose a name and a monitoring output.
   Creating cables requires the optional SAR driver and service. Use **← Back to effects** or `Esc` to return.
2. For a microphone, set **Input** to the mic and **Output** to the cable's **playback** end.
   Match their sample rates, add effects and click **Start**.
3. In OBS or Discord, choose the cable's **recording** end. To send an app instead, select it in the cable row.

![Virtual cable controls inside Via cable](docs/screenshots/0.7.2/virtual-aligned-en.png)

[Cable setup, monitoring and routing](docs/CABLES.md#english) · [Automatic routing for an app](docs/GUIDE.md#automatic-sar)

## Voice speed

Choose an APO microphone and click **Enable effect**, or choose **Virtual cable**, select a mic and a cable,
then click **Start**. No plugin is required. Speed and pitch change together.

At **0.80×**, four seconds of speech last about five seconds. The app detects pauses and uses them to catch up.
At **1.25×**, it can buffer speech before playback. Adjust sensitivity and the delay limit while listening.

![Voice speed and delay controls](docs/screenshots/0.7.2/voice-en.png)

[Try the voice demo](https://lonegore.github.io/VSTConnector/) · [How buffering works](docs/GUIDE.md#voice-speed)

## Headphones and speakers

For an EQ across the whole output, use **Cable-free → + Add output**, choose the device and install APO.
For an EQ only in your browser, select the browser EXE with **Cable-free SFX**.

## Guitar through ASIO

Connect your guitar and headphones to the same interface. Under **ASIO**, select the 64-bit driver,
instrument input and headphone pair. Add amp and cabinet plugins and click **Start**.
To share guitar and voice together, use **Send to microphone** with an APO mic.
The guitar is mixed in after the voice effects. [ASIO setup and latency](docs/ASIO.md#guitar-through-asio)

![ASIO guitar input with an amp, cabinet, delay and reverb](docs/screenshots/0.7.2/asio-en.png)

## Plugins and profiles

Combine built-in effects with VST2 and VST3. Drag effects to reorder them and use **Bypass all** to compare.
Open a built-in effect and use the disk icon to save a preset. Reuse it in any chain with the same effect.
The compressor and limiter show gain reduction. The EQ shows the output spectrum and filter curve.

App rows with the same profile share edits. Close the plugin editor to pass changes to the other instances.
Use **Profiles… → Save as…** for an independent copy. [Import from Light Host](docs/GUIDE.md#moving-from-light-host)

## Compatibility and latency

- **Cable-free SFX:** compatible Windows output, shared non-RAW audio, 48 kHz stereo.
  Windows system effects must be enabled. The setup prompt can enable driver effects too.
- **Cable-free APO:** requires a compatible device and driver. [Device setup and troubleshooting](docs/GUIDE.md#cable-free-apo)
- **Via cable:** using an existing cable needs no administrator rights. SAR is optional for direct processing.

In one Windows 10 test at 48 kHz, median time to the headphone output's WASAPI loopback packet was
**30 ms** for direct playback, **40 ms** with SFX and **91 ms** with automatic SAR routing.
These results exclude headphone hardware delay. Devices, buffers and plugins affect your results.
[Test method and cable measurements](docs/GUIDE.md#choosing-a-mode-and-understanding-latency)

## FAQ

**Can I close the window?** Keep the app in the tray for per-app processing. Device APO effects can continue
after **Exit**. [Background modes and exit options](docs/GUIDE.md#running-in-the-background)

**What if SFX is unavailable?** Try [Automatic (SAR)](docs/GUIDE.md#automatic-sar) with the optional driver
or use an existing virtual cable.

**How do I uninstall?** Disconnect SFX and choose **Settings → Uninstall APO from all devices** before deleting
the program. [Managing virtual cables](docs/CABLES.md#english)

## Updates

Open **Settings → Check for updates → Update and restart**. Leave Settings open until the restart.
Processing pauses briefly. [Manual update and backup](docs/GUIDE.md#updates)

## Documentation

[Full guide](docs/GUIDE.md) · [Building](docs/GUIDE.md#building) · [Tests and known limitations](docs/TESTING.md) · [Release notes](https://github.com/lonegore/VSTConnector/releases)

## Licence

[AGPL-3.0-only](LICENSE) · [Third-party licences](docs/THIRD_PARTY.md)

VST is a trademark of Steinberg Media Technologies GmbH. This project is independent and is not affiliated with or endorsed by Steinberg, Discord or any plugin maker.
