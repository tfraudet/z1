#!/usr/bin/env bash
# Configure and build ZA0 (universal binary arm64 + x86_64).
#   ./build.sh            Release build with Ninja
#   ./build.sh Debug      Debug build
#   ./build.sh xcode      Generate an Xcode project in build-xcode/
set -euo pipefail
cd "$(dirname "$0")"

CONFIG="${1:-Release}"

if [[ "$CONFIG" == "xcode" ]]; then
    cmake -S . -B build-xcode -G Xcode
    echo "Open build-xcode/ZA0.xcodeproj"
    exit 0
fi

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE="$CONFIG"
cmake --build build --parallel
ctest --test-dir build --output-on-failure

ART="build/ZA0_artefacts/$CONFIG"
for f in "$ART/VST3/ZA0.vst3/Contents/MacOS/ZA0" "$ART/AU/ZA0.component/Contents/MacOS/ZA0" "$ART/Standalone/ZA0.app/Contents/MacOS/ZA0"; do
    [[ -f "$f" ]] && lipo -info "$f"
done
