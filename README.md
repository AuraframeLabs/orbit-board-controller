# Orbit Board Controller

A TrimUI Brick Pro controller for **Orbit Board FX** by Auraframe Labs. Play the effects on an armed FL Studio mixer insert using the Brick's buttons and sticks. The controller sends input over your local network. Audio processing and performance recording run in the companion Windows VST3.

## Download

[Download Orbit Board FX for Windows and Brick Pro](https://github.com/AuraframeLabs/orbit-board-controller/releases/tag/v0.8.0). The release ZIP includes the Windows x64 VST3, the TrimUI Brick Pro app, and installation instructions.

## Follow Auraframe Labs

[Instagram · @auraframelabs](https://www.instagram.com/auraframelabs/)

## Videos

[Watch the Orbit Board demos](https://auraframelabs.github.io/orbit-board-controller/) for Loop Flip, FX + LFO, and Impulse Memory. Each is a 45-second offline render of the companion FX engine with the controller display.

## Run on the Brick Pro

1. Install the matching Orbit Board FX v0.8 companion in FL Studio and load it on the mixer insert you want to control.
2. Build `orbit_controller` for the Brick Pro and place it in `Apps/OrbitController/`, alongside `launch.sh`, `config.json`, and `icon.png`. On Linux, run `chmod +x Apps/OrbitController/launch.sh Apps/OrbitController/orbit_controller` before packaging the app.
3. Copy `Apps/OrbitController/` into the `Apps` folder on your Brick's microSD card. Connect the Brick and PC to the same local network.
4. Click **Arm this insert** in the VST3. Open **Orbit Board Controller** on the Brick, enter your PC's local IPv4 address and the plugin's pairing code, then press **A**.

Keep `controller.cfg` on the Brick when updating to retain pairing. It is created when you save the connection.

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

## Build

On Linux, install a C11 compiler, Make, and the SDL2 development libraries, then run `make -C controller`. For a desktop smoke test, run the resulting `controller/orbit_controller` executable. It writes pairing settings in its working directory.

For the Brick Pro, use an AArch64 Linux toolchain and provide SDL2 and libc compatible with your handheld firmware. For example, with a configured target toolchain and sysroot, run `make -C controller CC=aarch64-linux-gnu-gcc` from a clean source checkout. Copy the resulting executable to `Apps/OrbitController/`.

The C headers in `source/` define the shared controller packet format and display names. The companion VST3 is distributed separately. See [Contributing](CONTRIBUTING.md) for controller ports, themes, and mappings.

## License

Auraframe Labs controller code and shared headers are available under the [MIT License](LICENSE). The bundled DejaVu glyph data retains its [upstream terms](controller/DejaVu-LICENSE). The Orbit Board artwork and demo videos are excluded from the MIT grant.
