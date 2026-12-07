#!/bin/bash
set -euo pipefail

sourceDir=$(cd "$(dirname "$0")" && pwd)
outDir="${1:-$sourceDir/dist}"

mkdir -p "$outDir"

exec "$sourceDir/distro/debian/build.sh" "$outDir"
