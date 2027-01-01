#!/usr/bin/env bash
set -euo pipefail

ARTEFACTS_DIR="${1:?Usage: build_pkg.sh <artefacts_dir> <out_pkg> <version>}"
OUT_PKG="${2:?Usage: build_pkg.sh <artefacts_dir> <out_pkg> <version>}"
VERSION="${3:?Usage: build_pkg.sh <artefacts_dir> <out_pkg> <version>}"

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

build_component() {
    local name="$1" src="$2" install_loc="$3" id="$4"
    local root="$WORK/root_${name}"
    mkdir -p "$root"
    cp -R "$src" "$root/"
    pkgbuild \
        --root "$root" \
        --identifier "$id" \
        --version "$VERSION" \
        --install-location "$install_loc" \
        "$WORK/${name}.pkg"
}

build_component "vst3"       "$ARTEFACTS_DIR/VST3/OpenAM-TX81Z.vst3"       "/Library/Audio/Plug-Ins/VST3"       "com.alanmarcero.openamtx81z.vst3"
build_component "au"         "$ARTEFACTS_DIR/AU/OpenAM-TX81Z.component"    "/Library/Audio/Plug-Ins/Components" "com.alanmarcero.openamtx81z.au"
build_component "clap"       "$ARTEFACTS_DIR/CLAP/OpenAM-TX81Z.clap"       "/Library/Audio/Plug-Ins/CLAP"       "com.alanmarcero.openamtx81z.clap"
build_component "standalone" "$ARTEFACTS_DIR/Standalone/OpenAM-TX81Z.app"  "/Applications"                      "com.alanmarcero.openamtx81z.standalone"

cat > "$WORK/distribution.xml" <<EOF
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
    <title>OpenAM-TX81Z v${VERSION}</title>
    <organization>com.alanmarcero</organization>
    <options customize="allow" require-scripts="false" hostArchitectures="arm64,x86_64"/>
    <volume-check>
        <allowed-os-versions>
            <os-version min="11.0"/>
        </allowed-os-versions>
    </volume-check>
    <choices-outline>
        <line choice="vst3"/>
        <line choice="au"/>
        <line choice="clap"/>
        <line choice="standalone"/>
    </choices-outline>
    <choice id="vst3" title="VST3 Plugin">
        <pkg-ref id="com.alanmarcero.openamtx81z.vst3"/>
    </choice>
    <choice id="au" title="Audio Unit (AU) Plugin">
        <pkg-ref id="com.alanmarcero.openamtx81z.au"/>
    </choice>
    <choice id="clap" title="CLAP Plugin">
        <pkg-ref id="com.alanmarcero.openamtx81z.clap"/>
    </choice>
    <choice id="standalone" title="Standalone App">
        <pkg-ref id="com.alanmarcero.openamtx81z.standalone"/>
    </choice>
    <pkg-ref id="com.alanmarcero.openamtx81z.vst3" version="${VERSION}">vst3.pkg</pkg-ref>
    <pkg-ref id="com.alanmarcero.openamtx81z.au" version="${VERSION}">au.pkg</pkg-ref>
    <pkg-ref id="com.alanmarcero.openamtx81z.clap" version="${VERSION}">clap.pkg</pkg-ref>
    <pkg-ref id="com.alanmarcero.openamtx81z.standalone" version="${VERSION}">standalone.pkg</pkg-ref>
</installer-gui-script>
EOF

productbuild \
    --distribution "$WORK/distribution.xml" \
    --package-path "$WORK" \
    "$OUT_PKG"

echo "Built macOS installer package: $OUT_PKG"
