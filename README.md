# Z1 Music Workstation

Low-level emulator of a late-1980s PCM workstation (firmware rev 19), as a **VST3**, **AU** and **Standalone** app for macOS (universal binary arm64 + x86_64).

The real firmware runs on an emulated NEC V50 CPU. The sound chips are modelled from the register writes the firmware makes. See [`doc/PLAN_DE_TRAVAIL.md`](doc/PLAN_DE_TRAVAIL.md) for the work plan and current progress.

## Build

Requirements: Xcode command line tools, CMake ≥ 3.22, Ninja. JUCE 9.0.5 and Catch2 are fetched automatically.

```sh
./build.sh            # Release + tests + architecture check
./build.sh Debug
./build.sh xcode      # Generates build-xcode/Z1.xcodeproj
```

Artefacts: `build/Z1_artefacts/<Config>/{VST3,AU,Standalone}`.

## ROMs

**No ROM is included in this repository or in the binaries.** You must supply your own dumps:

| File | SHA-1 |
|---|---|
| `rev19-ic23-880219.bin` | `8df016ae172904eb94bc782a054bd783878c6f75` |
| `rev19-ic32-880319.bin` | `2b96e054a08bf1091310d9367e35fbcf52003a80` |

Copy them to `~/Library/Application Support/Z1/roms`, or pick the folder from the plugin interface. The `Z1_ROM_DIR` environment variable takes precedence over the default folder.

## Command-line tool

```sh
build/tools/z1-cli/z1-cli --roms roms/korgm1 --info
build/tools/z1-cli/z1-cli --roms roms/korgm1 --dump-image /tmp/fw.bin   # for disassembly
```

## Licence

- Z1 source code: **MIT** (see `LICENSE`).
- JUCE is dual-licensed under AGPLv3 or a commercial licence. A binary linked against JUCE is therefore subject to AGPLv3 unless you hold a JUCE licence.
- The VST3 SDK is MIT-licensed (Steinberg).
- All trademarks belong to their respective owners. This project is not affiliated with any manufacturer.
