# Z1 Music Workstation

[![Build](https://github.com/tfraudet/z1/actions/workflows/build.yml/badge.svg)](https://github.com/tfraudet/z1/actions/workflows/build.yml)

Low-level emulator of a late-1980s PCM workstation (firmware rev 19), as a **VST3**, **AU** and **Standalone** app for macOS (universal binary arm64 + x86_64), and as **VST3** and **Standalone** for Windows (x64).

The real firmware runs on an emulated NEC V50 CPU. The sound chips are modelled from the register writes the firmware makes. See [`doc/PLAN_DE_TRAVAIL.md`](doc/PLAN_DE_TRAVAIL.md) for the work plan and current progress.

## Build

Requirements: Xcode command line tools, CMake ≥ 3.22, Ninja. JUCE 9.0.5 and Catch2 are fetched automatically.

```sh
./build.sh            # Release + tests + architecture check
./build.sh Debug
./build.sh xcode      # Generates build-xcode/Z1.xcodeproj
```

Artefacts: `build/Z1_artefacts/<Config>/{VST3,AU,Standalone}`.

**Continuous integration** (`.github/workflows/build.yml`): each push to `main` and each pull request builds macOS (universal) and Windows (x64), runs the tests and keeps the binaries as workflow artifacts. Tests that need the ROMs are skipped there. Pushing a `v*` tag also attaches the binaries and the `.pkg` to a GitHub release. On Windows, build with `cmake -S . -B build -A x64` then `cmake --build build --config Release`.

`tools/make-pkg.sh` builds an installer, `build/Z1-<version>.pkg`. It installs the VST3 and AU plug-ins in `/Library/Audio/Plug-Ins` and the app in `/Applications`, and each part can be deselected. The package is not signed: on first opening, macOS asks for confirmation (right-click > Open).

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

Copy them to `~/Library/Application Support/Zazart/Z1/roms`, either directly or in a `korgm1` subfolder. The PCM files can also sit in a `korgm1p1` subfolder of either.

**Factory data.** If the factory ALL DATA SysEx file `M1preld.syx` sits at the root of `~/Library/Application Support/Zazart/Z1` (next to the settings, not in `roms`), it is loaded automatically whenever the memory is blank: on the first launch, in a new plugin instance, or when a restored state only holds "Init Prog" / "Init Combi". The firmware parses it itself through the emulated MIDI input (about 2 s); the LCD shows "Loading the factory data..." meanwhile. A memory with real data is never overwritten. **SYSTEM → Factory reset…** reloads any ALL DATA file on demand. The plugin and the standalone app create this folder on first launch. Another folder can be chosen with **SYSTEM → Select ROM folder…**. That choice applies to every instance and is stored in `Zazart/Z1/Preferences.settings`, not in projects. The `Z1_ROM_DIR` environment variable takes precedence over both. The standalone app keeps its own settings in `Zazart/Z1/Z1.settings`.

## Command-line tool

```sh
Z=build/tools/z1-cli/z1-cli
$Z info    --roms roms/korgm1
$Z dump    --roms roms/korgm1 /tmp/fw.bin                    # raw interleaved 128 KiB image
$Z disasm  --roms roms/korgm1 E000:0000 40                   # linear disassembly
$Z run     --roms roms/korgm1 --seconds 4 --lcd              # boot and print the LCD
$Z run     --roms roms/korgm1 --press global@3 --press page+@3.5 --lcd-changes
$Z factory-reset --roms roms/korgm1 M1preld.syx --ram-out factory.bin   # load the factory data
$Z run     --roms roms/korgm1 --ram-in factory.bin --note 60:100@3 --lcd
$Z boot    --roms roms/korgm1 --clocks 80000000              # run 10 s instrumented, report I/O usage
$Z soundlog --roms roms/korgm1 --ram-in factory.bin --note 60:100@3+1 --seconds 6 --summary   # sound chip writes
$Z curves  --roms roms/korgm1 --ram-in factory.bin --note 60:100@3+1 --seconds 9 --from 2.99 --svg curves.svg --out curves.csv
$Z render  --roms roms/korgm1 --ram-in factory.bin --midi C001@2.5 --note 60:100@3+2 --seconds 7 --from 3 --out piano.wav   # audio (31.25 kHz WAV)
$Z boot    --roms roms/korgm1 --trace-io 0800-0804 --note 60@3 --seconds 3.5
$Z analyze --roms roms/korgm1 --out build/re/listing.asm     # recursive listing with symbols
$Z xref    --roms roms/korgm1 io:0900 adc_poll ram:C4EE      # cross references
$Z compare --roms roms/korgm1 --ram-in factory.bin --prog 12 --ref "12 Piano 16'.wav"   # vs a recording
```

`compare` analyses a recording of one of the 100 factory programs, which usually plays an unknown phrase. It finds the main notes of the phrase by harmonic salience (polyphony allowed). It measures the program's octave on a test note, since a 16' program sounds an octave below the key. Z1 then plays those notes on the same program. The tool compares level-independent features: the spectral envelope (1/3-octave bands smoothed over one octave), its tilt and centroid, and the tuning. `tools/compare-refs.sh DIR` runs it on every `NN <name>.mp3` in a folder (decoded with `afconvert`) and writes `build/compare/report.csv`.

`z1-snapshot` renders the panel off-screen (PNG at 100 % and 200 %) after a headless run, and `z1-snapshot --self-test` clicks every control (also run by `ctest`):

```sh
build/tools/z1-snapshot/z1-snapshot_artefacts/Release/z1-snapshot --roms roms/korgm1 --ram factory.bin --press seq@3 panel
```

Panel switch names for `--press`: `int card combi edit-combi prog edit-prog seq global up down a`…`h page- page+ 0`…`9 bank-hold compare rec start-stop`. Times are in seconds since power-on; the firmware ignores the panel during its first 2 seconds.

In the plugin, the **SYSTEM** key (top left) opens a menu: ROM folder, factory reset, card, window size. The on-screen keyboard covers 3 octaves; shift it with the OCTAVE keys. Velocity depends on where the key is hit (front = loud). Dragging down on a held key, or pressing harder on a Force Touch trackpad, gives aftertouch. **Factory reset…** asks for the factory ALL DATA SysEx file (for example `M1preld.syx`). The firmware loads it itself through the emulated MIDI input.

**Cards.** The CARD slot (or the SYSTEM menu) takes a 32 KB card image (`.bin`, `.crd`). A **RAM card** can be read and written: choosing a missing file creates a blank card, to be formatted in GLOBAL mode as on the instrument. The file is rewritten only if its content changed, when the card is ejected or the project saved. A **ROM card** (for example a program card) is read-only, and so is any file without write permission. Clicking the slot again ejects the card.

**Outputs and automation.** The main output carries outputs 1/2 (L/R). The four analog outputs pass through a 16-bit DAC and a 24 dB/oct low-pass filter. Outputs 3 and 4 are available on a second stereo bus, **Out 3/4**, which is off by default; enable it in the host. They also reach 1/2 through the program's output 3/4 pans. The host can automate four parameters: **Master Volume**, **Joystick X (Pitch)**, **Joystick Y (Mod)** and **Value Slider**. The panel controls write to them, and they follow the automation. The DAC full scale is +6 dBFS in the host, before MASTER VOLUME (full by default). The loudest programs, played with many voices at high velocity, can go over 0 dBFS; that is fine in a host (floating point), but in the standalone app, turn MASTER VOLUME down. The latency reported to the host is 1 ms (the resampler, 32 samples at 31.25 kHz).

**State.** A project saves the whole battery-backed memory (programs, combinations, sequences, global data), the master volume, the VALUE position and the path of the inserted card. On reload, the instrument restarts with this memory. It then selects the program or combination it was on again, by pressing the panel keys once the boot is done (about 3 s). The firmware alone would boot on 00.

`z1-bench` checks the plugin without a host, using the ROMs and `M1preld.syx` of the support folder. It reports the CPU cost of `processBlock` at 44.1 kHz and runs a state round trip (also run by `ctest`, label `slow`, skipped without ROMs):

```sh
build/tools/z1-bench/z1-bench
```

`render --outputs` writes the four analog outputs, and `render --buses` writes the dry buses A-D.

`analyze` and `xref` read symbols from `doc/re/symbols.txt` when present (`--symbols FILE` to override).

## Licence

- Z1 source code: **MIT** (see `LICENSE`).
- JUCE is dual-licensed under AGPLv3 or a commercial licence. A binary linked against JUCE is therefore subject to AGPLv3 unless you hold a JUCE licence.
- The VST3 SDK is MIT-licensed (Steinberg).
- All trademarks belong to their respective owners. This project is not affiliated with any manufacturer.
