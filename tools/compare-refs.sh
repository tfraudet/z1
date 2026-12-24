#!/usr/bin/env bash
# Compares reference recordings of the internal programs with ZA0 (za0-cli compare).
#
#   tools/compare-refs.sh REF_DIR [ROM_DIR] [SYX]
#
# REF_DIR holds recordings named "NN <name>.mp3" (or .wav, .aif, .m4a), NN = program 00-99
# of the factory set. ROM_DIR (default ~/Library/Application Support/Zazart/ZA0/roms) holds the
# firmware and PCM ROMs; SYX (default M1preld.syx next to it) is the factory data, loaded once
# into a RAM image. Writes build/compare/report.csv and one log per program; the recordings are
# decoded with afconvert (macOS).
set -euo pipefail
cd "$(dirname "$0")/.."

REF=${1:?usage: tools/compare-refs.sh REF_DIR [ROM_DIR] [SYX]}
ROMS=${2:-"$HOME/Library/Application Support/Zazart/ZA0/roms"}
SYX=${3:-"$(dirname "$ROMS")/M1preld.syx"}
CLI=build/tools/za0-cli/za0-cli
OUT=build/compare

[[ -x "$CLI" ]] || cmake --build build --target za0-cli
mkdir -p "$OUT/wav"
rm -f "$OUT/report.csv"

if [[ ! -f "$OUT/factory.ram" ]]; then
    "$CLI" factory-reset --roms "$ROMS" "$SYX" --ram-out "$OUT/factory.ram" >/dev/null
fi

shopt -s nullglob
for f in "$REF"/[0-9][0-9]\ *.{mp3,wav,aif,aiff,m4a}; do
    name=$(basename "$f")
    nn=${name:0:2}
    wav="$OUT/wav/${name%.*}.wav"
    [[ -f "$wav" ]] || afconvert -f WAVE -d LEI16 "$f" "$wav"
    "$CLI" compare --roms "$ROMS" --ram-in "$OUT/factory.ram" --ref "$wav" --prog "$((10#$nn))" \
                   --csv "$OUT/report.csv" --out "$OUT/wav/za0-$nn.wav" > "$OUT/$nn.txt"
    tail -1 "$OUT/$nn.txt" | sed "s/^ */$nn  /"
done
echo "report: $OUT/report.csv"
