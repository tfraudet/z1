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
Z=build/tools/z1-cli/z1-cli
$Z info    --roms roms/korgm1
$Z dump    --roms roms/korgm1 /tmp/fw.bin                    # raw interleaved 128 KiB image
$Z disasm  --roms roms/korgm1 E000:0000 40                   # linear disassembly
$Z boot    --roms roms/korgm1 --clocks 80000000              # run 10 s, report I/O usage
$Z boot    --roms roms/korgm1 --trace-io 0800-0804 --syx doc/M1_Preload/M1preld.syx@40000000
$Z analyze --roms roms/korgm1 --out build/re/listing.asm     # recursive listing with symbols
$Z xref    --roms roms/korgm1 io:0900 adc_poll ram:C4EE      # cross references
```

`analyze` and `xref` read symbols from `doc/re/symbols.txt` when present (`--symbols FILE` to override).

## Licence

- Z1 source code: **MIT** (see `LICENSE`).
- JUCE is dual-licensed under AGPLv3 or a commercial licence. A binary linked against JUCE is therefore subject to AGPLv3 unless you hold a JUCE licence.
- The VST3 SDK is MIT-licensed (Steinberg).
- All trademarks belong to their respective owners. This project is not affiliated with any manufacturer.
