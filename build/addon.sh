#!/usr/bin/env bash
# The browser as an add-on for RobustBoot: build/addon.sh <RobustBoot's folder> [key folder]     (build/build.sh first)
# out/RobustBrowserLite-<version>.zip; how it is packed: RobustBoot's tools/addon/pack.sh
set -euo pipefail
cd "$(dirname "$0")/.."; RB=${1:?the folder of RobustBoot}; V=$(cat VERSION)
grep -qx "version=$V" addon.prop || { echo "addon.prop and VERSION do not name the same version"; exit 1; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; mkdir "$T/LICENSES"
cp out/rbl-view out/rbl-page out/rbl-net out/cert.pem addon.prop "$T/"; cp LICENSE CREDITS.md licenses/*.txt "$T/LICENSES/"
"$RB/tools/addon/pack.sh" "$T" "out/RobustBrowserLite-$V.zip" ${2:+"$2"}
