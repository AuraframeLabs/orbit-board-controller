# Orbit Board FX source

This directory contains the v0.8.0 Windows VST3 source, including the audio engine, factory effects, preset chains, LFOs, plugin editor, and Brick pairing code. The [v0.8.0 release](https://github.com/AuraframeLabs/orbit-board-controller/releases/tag/v0.8.0) has prebuilt downloads and installation instructions.

## Build the VST3 on Windows

Install CMake 3.22 or newer, an x64 Visual Studio C++ toolchain, and [JUCE 8.0.12](https://github.com/juce-framework/JUCE/tree/29396c22c93392d6738e021b83196283d6e4d850). In an x64 developer terminal, run these commands from the repository root. Replace `C:/SDK/JUCE` with your JUCE checkout path.

```powershell
cmake -S source -B build-win -DORBIT_JUCE_DIR="C:/SDK/JUCE"
cmake --build build-win --config Release --target OrbitBoardFX_VST3
```

The bundle is in `build-win/OrbitBoardFX_artefacts/Release/VST3`. Close FL Studio before replacing an installed bundle. Keep a copy of the release build if you want to switch back from a development build.

## Rebuild the Windows release on Linux

The published Windows binary was cross-compiled with the x86_64 Linux UCRT LLVM-MinGW toolchain from release `20261202`. Use Python 3 and a clean JUCE 8.0.12 checkout at commit `29396c22c93392d6738e021b83196283d6e4d850`. Apply the included Windows SDK compatibility patch in that checkout before running the build.

```sh
git -C /path/to/JUCE apply "$PWD/source/juce-8.0.12-mingw.patch"
python3 source/build-windows-mingw.py /path/to/JUCE /path/to/llvm-mingw/bin build-mingw
```

The bundle is in `build-mingw/Windows`. Use a fresh build directory after changing the toolchain or JUCE checkout.

## Where to make changes

| File | Responsibility |
| --- | --- |
| `LoopFlip.h`, `ImpulseMemory.h` | Phrase variations and transient capture |
| `ChainRack.h`, `MotionRack.h`, `SpectralSmear.h` | Effect chains, tempo-synced modulation, and spectral processing |
| `ChainNames.h`, `MotionNames.h` | Shared preset and effect names |
| `Plugin.cpp`, `PerformanceEditor.inc` | Plugin processing, saved state, and editor |
| `Link.h`, `PerformanceProtocol.h` | Brick pairing and shared packets |

For DSP changes, tell us what changed in the sound, at which tempo, and whether preset swaps and randomization preserve the intended pitch. Use the [contribution guide](../CONTRIBUTING.md) to propose a change.

## License

Copyright © 2026 Auraframe Labs. Orbit Board FX plugin code and its build files in this directory are licensed under [GNU AGPL version 3](LICENSE-AGPL-3.0.txt). The shared headers `Banks.h`, `ChainNames.h`, `MotionNames.h`, `PerformanceProtocol.h`, and `protocol.h` also remain available under the repository's [MIT license](../LICENSE) for the controller and other uses. JUCE is a separate dependency. For the AGPL build, use JUCE under its AGPLv3 terms. The compatibility patch is provided under AGPLv3 and preserves the notices in the JUCE files it modifies.
