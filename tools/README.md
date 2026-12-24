# Tools

Developer tools of the ZA0 project: reverse engineering, audio checks and packaging. They are built with the plugin (`./build.sh`, CMake option `ZA0_BUILD_CLI`, on by default). Run the commands below from the repository root. They need your own ROM dumps (see [ROMs](../README.md#roms)).

## za0-cli

Headless machine: runs the firmware without the plugin, prints the LCD, traces the hardware accesses and renders audio.

The executable is `build/tools/za0-cli/za0-cli`. The examples below use a shell variable as a shortcut:

```sh
Z=build/tools/za0-cli/za0-cli     # then $Z stands for the full path
```

### Firmware

```sh
# Identify the firmware: revision, SHA-1 of the image, reset vector
$Z info --roms roms/korgm1

# Write the raw interleaved 128 KiB firmware image
$Z dump --roms roms/korgm1 /tmp/fw.bin

# Linear disassembly: 40 instructions from E000:0000
$Z disasm --roms roms/korgm1 E000:0000 40
```

### Running the machine

```sh
# Boot and print the LCD after 4 s
$Z run --roms roms/korgm1 --seconds 4 --lcd

# Press panel keys, print the LCD each time it changes
$Z run --roms roms/korgm1 --press global@3 --press page+@3.5 --lcd-changes

# Load the factory data through the emulated MIDI input, save the RAM
$Z factory-reset --roms roms/korgm1 M1preld.syx --ram-out factory.bin

# Start from that RAM and play a note
$Z run --roms roms/korgm1 --ram-in factory.bin --note 60:100@3 --lcd
```

### Audio

```sh
# Render to a WAV file (31.25 kHz): program change by MIDI, then a 2 s note
$Z render --roms roms/korgm1 --ram-in factory.bin \
          --midi C001@2.5 --note 60:100@3+2 --seconds 7 --from 3 --out piano.wav

# Sound chip register writes, summarised per register
$Z soundlog --roms roms/korgm1 --ram-in factory.bin \
            --note 60:100@3+1 --seconds 6 --summary

# Envelope and filter curves of a note, as SVG and CSV
$Z curves --roms roms/korgm1 --ram-in factory.bin \
          --note 60:100@3+1 --seconds 9 --from 2.99 --svg curves.svg --out curves.csv
```

### Reverse engineering

```sh
# Run 10 s instrumented and report I/O usage
$Z boot --roms roms/korgm1 --clocks 80000000

# Trace the accesses to ports 0800-0804 with their call stacks
$Z boot --roms roms/korgm1 --trace-io 0800-0804 --note 60@3 --seconds 3.5

# Recursive listing with symbols
$Z analyze --roms roms/korgm1 --out build/re/listing.asm

# Cross references: who uses port 0900, function adc_poll, RAM C4EE
$Z xref --roms roms/korgm1 io:0900 adc_poll ram:C4EE
```

### Options

Panel switch names for `--press` (also used by `za0-snapshot`): `int card combi edit-combi prog edit-prog seq global up down a`…`h page- page+ 0`…`9 bank-hold compare rec start-stop`. Times are in seconds since power-on; the firmware ignores the panel during its first 2 seconds.

`render --outputs` writes the four analog outputs, and `render --buses` writes the dry buses A-D.

`analyze` and `xref` read symbols from `doc/re/symbols.txt` when present (`--symbols FILE` to override).

### Comparison with recordings

```sh
# Compare a recording of program 12 with ZA0 playing it
$Z compare --roms roms/korgm1 --ram-in factory.bin --prog 12 --ref "12 Piano 16'.wav"
```

`compare` analyses a recording of one of the 100 factory programs, which usually plays an unknown phrase. It finds the main notes of the phrase by harmonic salience (polyphony allowed). It measures the program's octave on a test note, since a 16' program sounds an octave below the key. ZA0 then plays those notes on the same program. The tool compares level-independent features: the spectral envelope (1/3-octave bands smoothed over one octave), its tilt and centroid, and the tuning. `tools/compare-refs.sh DIR` runs it on every `NN <name>.mp3` in a folder (decoded with `afconvert`) and writes `build/compare/report.csv`.

## za0-snapshot

`za0-snapshot` renders the panel off-screen (PNG at 100 % and 200 %) after a headless run, and `za0-snapshot --self-test` clicks every control (also run by `ctest`):

```sh
# Boot, press SEQ at 3 s, write panel.png and panel@2x.png
build/tools/za0-snapshot/za0-snapshot_artefacts/Release/za0-snapshot \
    --roms roms/korgm1 --ram factory.bin --press seq@3 panel
```

`--about` draws the About box (SYSTEM > About ZA0...) over the panel.

`--icon assets/icon.png` regenerates the application icon (1024 × 1024) from the panel's logo.

## za0-bench

`za0-bench` checks the plugin without a host, using the ROMs and `M1preld.syx` of the support folder. It reports the CPU cost of `processBlock` at 44.1 kHz and runs a state round trip (also run by `ctest`, label `slow`, skipped without ROMs):

```sh
build/tools/za0-bench/za0-bench
```

## Scripts

| Script | Purpose |
|---|---|
| `make-pkg.sh` | Builds the unsigned macOS installer `build/ZA0-<version>.pkg` (VST3, AU, standalone app) |
| `compare-refs.sh DIR` | Runs `za0-cli compare` on every recording `NN <name>.mp3` of a folder |
| `fetch-singlestep.sh` | Downloads the SingleStepTests V20 suite used by the `v30_singlestep` CPU test |
