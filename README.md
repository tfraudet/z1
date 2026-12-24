# ZA0 Music Workstation

ZA0 is a low-level emulator of the iconic [Korg M1](https://en.wikipedia.org/wiki/Korg_M1) synthesizer, faithfully reproducing the sound and behavior of this late-1980s PCM workstation. It is available as **VST3**, **AU**, and **Standalone** formats for macOS (universal binary: arm64 + x86_64), and as **VST3** and **Standalone** formats for Windows (x64).

The standard M1 came in several versions: the ExM1 and the M1 PLUS+1, plus the keyboardless rack-mount versions, the M1R and the ExM1R. For now, ZA0 emulates only the standard M1.

The real firmware runs on an emulated NEC V50 CPU. The sound chips are modelled from the register writes the firmware makes. The emulator has been successfully tested with firmware revision 19.

![ZA0 panel: program I00 selected after boot](assets/screenshot.png)

Korg and M1 are trademarks of Korg Inc. ZA0 is an independent personal project. It is not affiliated with, endorsed by, or sponsored by Korg Inc.

The bilingual static website is maintained in [`website/`](website/README.md).

> **Formerly Z1.** This instrument was called Z1 up to version 1.0.1. ZA0 is a separate plug-in for hosts: projects made with Z1 still need Z1, and both can be installed side by side. On first launch, ZA0 copies the data of the `Zazart/Z1` support folder (ROMs, factory data, settings) to `Zazart/ZA0`; the old folder is left untouched.

## Build the VST, AU and Standalone app

Dependencies :
- Xcode command line tools
- CMake ≥ 3.22
- Ninja
- JUCE 9.0.5
- Catch2 are fetched automatically.

For a local build on macOS with Command Line Tools:

```sh
./build.sh            # Release build (default, same as ./build.sh Release) + tests + architecture check
./build.sh Debug      # Debug build + tests
./build.sh xcode      # Generates build-xcode/ZA0.xcodeproj
```

Artefacts: `build/ZA0_artefacts/Release/{VST3,AU,Standalone}` (`Debug` instead of `Release` for a debug build).

`tools/make-pkg.sh` builds an installer, `build/ZA0-<version>.pkg`. It installs the VST3 and AU plug-ins in `/Library/Audio/Plug-Ins` and the app in `/Applications`, and each part can be deselected. The package is not signed: on first opening, macOS asks for confirmation (right-click > Open).

On Windows, build with
```sh
cmake -S . -B build -A x64
cmake --build build --config Release
```

## ROMs

**No ROM is included in this repository or in the binaries.** You must supply your own dumps:

| File | SHA-1 |
|---|---|
| `rev19-ic23-880219.bin` | `8df016ae172904eb94bc782a054bd783878c6f75` |
| `rev19-ic32-880319.bin` | `2b96e054a08bf1091310d9367e35fbcf52003a80` |

The sound needs the PCM and DSP mask ROMs (the instrument boots without them, but stays silent):

| File | SHA-1 |
|---|---|
| `ic20.bin` (DSP mask ROM, filter tables; `ic26.bin` or `ic30.bin` also accepted, same content) | `4759e8918961f080f2607d8213a789c7a81228d0` |
| `ic36.bin` | `964fd245e46b4adf63b9b03b0490117b6df5e272` |
| `ic37.bin` | `aa339c0972662d38773cdb533ceb0feb30b62eda` |
| `ic38.bin` | `d2ecd6e7a8fdf6b52fc083628b92233a13db8198` |
| `ic39.bin` | `6cbbd8421f777f3d39644474daac2b15f9636810` |
| `ic40.bin` | `aa5a99ac697d673cf758eae323cbaeca0bb6f243` |
| `ic41.bin` | `6952b5b8c2a72c3a515444f1d1841dc27fadd62a` |
| `ic42.bin` | `9bda08cf5bddb733f203ed2f6622f18d9635d575` |
| `ic43.bin` | `bf87f16fa6af1a3076c19c12901b02cbefac3fce` |

Copy them to `~/Library/Application Support/Zazart/ZA0/roms`, either directly or in a `korgm1` subfolder. The PCM files can also sit in a `korgm1p1` subfolder of either.

**Factory data.** Place the ALL DATA SysEx file `M1preld.syx` at the root of `~/Library/Application Support/Zazart/ZA0` (not in `roms`). ZA0 loads it automatically when memory is blank and reloads it with **SYSTEM → Factory reset…**. Existing memory is never overwritten. **SYSTEM → Select ROM folder…** changes the folder for all instances; this setting is stored outside projects. `ZA0_ROM_DIR` takes precedence. The standalone app keeps its settings in `Zazart/ZA0/ZA0.settings`.

Example of a complete support folder:

```text
~/Library/Application Support/Zazart/ZA0/
├── M1preld.syx                 factory data (ALL DATA SysEx)
├── ZA0.settings                created by the plugin
└── roms/
    ├── IC20.bin                DSP mask ROM
    ├── IC36.bin … IC43.bin     PCM ROMs (8 files)
    ├── rev19-ic23-880219.bin   firmware, odd bytes
    └── rev19-ic32-880319.bin   firmware, even bytes
```

## Using the plugin

The **SYSTEM** key (top left) opens a menu: ROM folder, factory reset, card, window size. The on-screen keyboard covers 3 octaves; shift it with the OCTAVE keys. Velocity depends on where the key is hit (front = loud). Dragging down on a held key, or pressing harder on a Force Touch trackpad, gives aftertouch. **Factory reset…** asks for the factory ALL DATA SysEx file (for example `M1preld.syx`). The firmware loads it itself through the emulated MIDI input.

**Cards.** The CARD slot (or the SYSTEM menu) takes a 32 KB card image (`.bin`, `.crd`). A **RAM card** can be read and written: choosing a missing file creates a blank card, to be formatted in GLOBAL mode as on the instrument. The file is rewritten only if its content changed, when the card is ejected or the project saved. A **ROM card** (for example a program card) is read-only, and so is any file without write permission. Clicking the slot again ejects the card.

**Outputs and automation.** The main output carries outputs 1/2 (L/R). The four analog outputs pass through a 16-bit DAC and a 24 dB/oct low-pass filter. Outputs 3 and 4 are available on a second stereo bus, **Out 3/4**, which is off by default; enable it in the host. They also reach 1/2 through the program's output 3/4 pans. The host can automate four parameters: **Master Volume**, **Joystick X (Pitch)**, **Joystick Y (Mod)** and **Value Slider**. The panel controls write to them, and they follow the automation. The DAC full scale is +6 dBFS in the host, before MASTER VOLUME (full by default). The loudest programs, played with many voices at high velocity, can go over 0 dBFS; that is fine in a host (floating point), but in the standalone app, turn MASTER VOLUME down. The latency reported to the host is 1 ms (the resampler, 32 samples at 31.25 kHz).

**State.** A project saves the whole battery-backed memory (programs, combinations, sequences, global data), the master volume, the VALUE position and the path of the inserted card. On reload, the instrument restarts with this memory. It then selects the program or combination it was on again, by pressing the panel keys once the boot is done (about 3 s). The firmware alone would boot on 00.

## Tools

The command-line tools (`za0-cli`, `za0-snapshot`, `za0-bench`) and scripts are described in [`tools/README.md`](tools/README.md).

## References

- [Korg M1 owner's manual](https://cdn.korg.com/us/support/download/files/e223761dc7dee38a7c3c76983ddf2ea1.pdf) (PDF, Korg): using the instrument, programs, combinations, effects, sequencer.
- [Korg M1/Super Guide](https://cdn.korg.com/us/support/download/files/e9e67c8c8e643bbfdd7300867f2f1a58.pdf?response-content-disposition=inline%3Bfilename%2A%3DUTF-8%27%27M1_Super_Guide.pdf&response-content-type=application%2Fpdf%3B) (PDF, Korg): Korg's companion guide to the M1.
- [Korg M1 service manual](https://manuals.fdiskc.com/tree/Korg/Korg%20M1%20Service%20Manual.pdf) (PDF): specifications, block diagram, schematics and parts list.
- [Korg M1/PCM card list](https://cdn.korg.com/us/support/download/files/d2bc9ad55e2fec9e5084f522d230cd41.pdf) (PDF, Korg): the PCM cards and their matching program/combination cards (M1, M1R, M1-EX, M1R-EX, T series), with the name of each multisound.
- [Korg M1 factory preload](https://www.korg.com/us/support/download/software/1/139/3374/) (Korg): the factory programs, combinations and demo songs (`M1preld.syx`), to place in the support folder.

## Licence

- ZA0 source code: **MIT** (see `LICENSE`).
- JUCE is dual-licensed under AGPLv3 or a commercial licence. A binary linked against JUCE is therefore subject to AGPLv3 unless you hold a JUCE licence.
- The VST3 SDK is MIT-licensed (Steinberg).
- All trademarks belong to their respective owners. This project is not affiliated with any manufacturer.
