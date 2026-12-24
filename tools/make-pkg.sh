#!/usr/bin/env bash
# Builds an (unsigned) macOS installer package for ZA0: VST3, AU and the standalone app.
#
#   tools/make-pkg.sh            package the existing Release build (builds it if missing)
#   tools/make-pkg.sh --build    rebuild Release first
#
# Output: build/ZA0-<version>.pkg. Install locations:
#   VST3        /Library/Audio/Plug-Ins/VST3/ZA0.vst3
#   AU          /Library/Audio/Plug-Ins/Components/ZA0.component
#   Standalone  /Applications/ZA0.app
# The three parts can be deselected in the installer ("Customize"). The package is not signed
# nor notarized: Gatekeeper asks for confirmation (Finder: right-click > Open).
set -euo pipefail
cd "$(dirname "$0")/.."

VERSION=$(sed -nE 's/^project\(ZA0 VERSION ([0-9.]+).*/\1/p' CMakeLists.txt)
ART=build/ZA0_artefacts/Release
OUT=build/pkg
ID=com.zazart.za0

if [[ "${1:-}" == "--build" || ! -d "$ART/VST3/ZA0.vst3" || ! -d "$ART/AU/ZA0.component" || ! -d "$ART/Standalone/ZA0.app" ]]; then
    ./build.sh Release
fi

rm -rf "$OUT"
mkdir -p "$OUT/root/vst3" "$OUT/root/au" "$OUT/root/app" "$OUT/scripts/au" "$OUT/resources"
ditto "$ART/VST3/ZA0.vst3" "$OUT/root/vst3/ZA0.vst3"
ditto "$ART/AU/ZA0.component" "$OUT/root/au/ZA0.component"
ditto "$ART/Standalone/ZA0.app" "$OUT/root/app/ZA0.app"

# After installing the AU, restart the registrar so that hosts see it without a reboot.
cat > "$OUT/scripts/au/postinstall" <<'EOF'
#!/bin/sh
killall -9 AudioComponentRegistrar >/dev/null 2>&1 || true
exit 0
EOF
chmod +x "$OUT/scripts/au/postinstall"

# Component packages. Bundles are not relocatable: an upgrade always goes to the location
# above, even if an older copy was moved elsewhere.
component() {   # name root install-location [scripts]
    local name=$1 root=$2 location=$3 scripts=${4:-}
    pkgbuild --analyze --root "$root" "$OUT/$name.plist" >/dev/null
    plutil -replace 0.BundleIsRelocatable -bool NO "$OUT/$name.plist"
    local args=(--root "$root" --component-plist "$OUT/$name.plist" --install-location "$location"
                --identifier "$ID.$name" --version "$VERSION")
    [[ -n "$scripts" ]] && args+=(--scripts "$scripts")
    pkgbuild "${args[@]}" "$OUT/ZA0-$name.pkg"
}
component vst3 "$OUT/root/vst3" /Library/Audio/Plug-Ins/VST3
component au "$OUT/root/au" /Library/Audio/Plug-Ins/Components "$OUT/scripts/au"
component app "$OUT/root/app" /Applications

cat > "$OUT/resources/welcome.txt" <<EOF
ZA0 $VERSION - emulator of a 1988 PCM music workstation (VST3, AU and standalone app).

ZA0 does not include any ROM: on first launch, choose the folder holding your own firmware
and PCM ROM images with SYSTEM > Select ROM folder... (default:
~/Library/Application Support/Zazart/ZA0/roms).

Click "Customize" on the next pages to install only some of the formats.
EOF
cp LICENSE "$OUT/resources/LICENSE.txt"

cat > "$OUT/distribution.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>ZA0 $VERSION</title>
    <welcome file="welcome.txt" mime-type="text/plain"/>
    <license file="LICENSE.txt" mime-type="text/plain"/>
    <options customize="allow" require-scripts="false" hostArchitectures="arm64,x86_64"/>
    <domains enable_localSystem="true"/>
    <os-version min="11.0"/>
    <choices-outline>
        <line choice="vst3"/>
        <line choice="au"/>
        <line choice="app"/>
    </choices-outline>
    <choice id="vst3" title="VST3 plug-in" description="/Library/Audio/Plug-Ins/VST3/ZA0.vst3">
        <pkg-ref id="$ID.vst3"/>
    </choice>
    <choice id="au" title="Audio Unit plug-in" description="/Library/Audio/Plug-Ins/Components/ZA0.component">
        <pkg-ref id="$ID.au"/>
    </choice>
    <choice id="app" title="Standalone application" description="/Applications/ZA0.app">
        <pkg-ref id="$ID.app"/>
    </choice>
    <pkg-ref id="$ID.vst3" version="$VERSION">ZA0-vst3.pkg</pkg-ref>
    <pkg-ref id="$ID.au" version="$VERSION">ZA0-au.pkg</pkg-ref>
    <pkg-ref id="$ID.app" version="$VERSION">ZA0-app.pkg</pkg-ref>
</installer-gui-script>
EOF

productbuild --distribution "$OUT/distribution.xml" --resources "$OUT/resources" \
             --package-path "$OUT" "build/ZA0-$VERSION.pkg"
echo "build/ZA0-$VERSION.pkg"
