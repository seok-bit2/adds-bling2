#!/bin/bash
# Builds "ADDS-Bling-2.pkg": one double-click installs the effect and the panel.
# Usage (on a Mac, after building): installer/mac/build_pkg.sh build/plugin/BlingEffect.plugin
# Unsigned for now. For release, add: --sign "Developer ID Installer: ..." and notarize.
set -euo pipefail
cd "$(dirname "$0")/../.."
PLUGIN="${1:?path to BlingEffect.plugin}"
VERSION="2.0.0"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

# payload: the effect goes to Adobe's shared MediaCore folder (seen by Premiere and After Effects)
ROOT="$WORK/root/Library/Application Support/Adobe/Common/Plug-ins/7.0/MediaCore"
mkdir -p "$ROOT"
ditto "$PLUGIN" "$ROOT/BlingEffect.plugin"

# the panel as a .ccx (a zip of the panel folder), installed by the postinstall script
mkdir -p "$WORK/scripts"
(cd panel && zip -qr -X "$WORK/scripts/ADDS-Bling-panel.ccx" . -x '.*')
cp installer/mac/postinstall "$WORK/scripts/postinstall"
chmod +x "$WORK/scripts/postinstall"

pkgbuild --root "$WORK/root" --scripts "$WORK/scripts" --identifier com.addseditfactory.bling2 \
         --version "$VERSION" --install-location / "$WORK/component.pkg"
productbuild --package "$WORK/component.pkg" "ADDS-Bling-2-$VERSION.pkg"
echo "built ADDS-Bling-2-$VERSION.pkg"
