# Orbit Board Controller

**Orbit Board FX** is a Windows VST3 for reshaping loops, with a TrimUI Brick Pro controller by Auraframe Labs. Play the effects on an armed FL Studio mixer insert using the Brick's buttons and sticks. The controller sends input over your local network. Audio processing and performance recording run in the companion Windows VST3.

## Start Here

[Download Orbit Board FX v0.8.0](https://github.com/AuraframeLabs/orbit-board-controller/releases/tag/v0.8.0) and unzip the release asset. It includes the Windows x64 VST3, the TrimUI Brick Pro controller app, and an install guide. See the [changelog](CHANGELOG.md) for version details.

### Windows / FL Studio

1. Close FL Studio. Copy the entire `Windows/Orbit Board FX.vst3` folder from the ZIP into `C:\Program Files\Common Files\VST3\`.
2. Open FL Studio. If the effect is missing, open **Options → Manage plugins** and scan for plugins.
3. Load **Orbit Board FX** in an effect slot on the Mixer insert receiving your loop. Play the loop and check that the insert meter moves and the Orbit Board FX window opens. Continue to the Brick steps if you want handheld control.

### TrimUI Brick Pro

1. Copy the entire `Apps/OrbitController` folder from the ZIP into the `Apps` folder on the Brick's microSD card. If you're updating a working install, replace only `orbit_controller` and keep `controller.cfg` to retain pairing.
2. Put the Brick and PC on the same local network. In FL Studio, open Orbit Board FX on the insert you want to control and click **Arm this insert**.
3. On the Brick, launch **Orbit Board Controller** under **Apps**. For first-time pairing, press **SELECT**, enter the PC's local IPv4 address and the six-digit pairing code shown in the plugin, then press **A**. Press **A** to reconnect on later sessions.
4. Play a loop in FL Studio and hold **L2** on the Brick to try Half Time. To try hands-free movement, tap **START** to toggle Autopilot. The Brick sends controls to the VST3 over the local network. FL Studio handles audio playback and processing.

## Follow Auraframe Labs

[Instagram · @auraframelabs](https://www.instagram.com/auraframelabs/)

## Videos

[Watch the Orbit Board demos](https://auraframelabs.github.io/orbit-board-controller/) for Loop Flip, FX + LFO, and Impulse Memory. Each is a 45-second offline render of the companion FX engine with the controller display.

## Controls

| Brick control | Action |
| --- | --- |
| L1 / R1 / Y | Chop / Phrase / Echo |
| L2 | Half Time |
| R2 + right stick | Grain Freeze with scan and spread |
| R1 + right stick | Slice Glide with direction and speed |
| D-pad Left / Right | Change Phrase Bank |
| D-pad Up / Down | Toggle Answer Back / Bass Protect |
| Left stick Up | Spectral Smear |
| L3 + left stick X | Toggle Scene Morph and blend scenes |
| X / R3 | Add a Rhythm Imprint step / clear the pattern |
| START + Y | Switch between Performance and Effects |
| START + Left / Right | Browse effect presets |
| START + X | Randomize the effect chain |
| START | Toggle hands-free Autopilot |
| SELECT / A / B | Connection setup / reconnect / exit |

## Contribute

Producers, Brick testers, and developers can all help improve Orbit Board.

- **Test a setup.** Try pairing or reconnecting on your Brick firmware, or check that the VST3 scans and opens in your version of FL Studio. Include your versions and steps if something breaks.
- **Suggest a musical idea.** Tell us what you want a loop to do. A short reference clip, tempo, or description of the change you want to hear is welcome.
- **Send a pull request.** Good first contributions include clarifying setup instructions, documenting a firmware compatibility result, improving a controller theme or button mapping, or contributing a preset or DSP fix. Open an issue to discuss a larger change first. See the [contribution guide](CONTRIBUTING.md) for build and review details.

In [GitHub Issues](https://github.com/AuraframeLabs/orbit-board-controller/issues), select **New issue** and choose **Bug Report** or **Preset & Effect Request**.

## Build

**Windows VST3.** See the [plugin source and build guide](source/README.md) for the effects engine, presets, LFOs, plugin editor, and Windows build commands.

**Brick controller.**

On Linux, install a C11 compiler, Make, and the SDL2 development libraries, then run `make -C controller`. For a desktop smoke test, run the resulting `controller/orbit_controller` executable. It writes pairing settings in its working directory.

For the Brick Pro, use an AArch64 Linux toolchain and provide SDL2 and libc compatible with your handheld firmware. For example, with a configured target toolchain and sysroot, run `make -C controller CC=aarch64-linux-gnu-gcc` from a clean source checkout. Copy the resulting executable to `Apps/OrbitController/`.

The shared C headers in `source/` define the controller packet format and display names. See [Contributing](CONTRIBUTING.md) for plugin changes, controller ports, themes, and mappings.

## License

Orbit Board FX plugin code is available under [GNU AGPL version 3](source/LICENSE-AGPL-3.0.txt). See the [plugin license notes](source/README.md#license) for shared headers and JUCE.

Auraframe Labs controller code and shared headers are available under the [MIT License](LICENSE). The bundled DejaVu glyph data retains its [upstream terms](controller/DejaVu-LICENSE). The Orbit Board artwork and demo videos are excluded from the MIT grant.
