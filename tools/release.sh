#!/usr/bin/env bash
# Bump FW_VERSION, build, and publish firmware.bin + version.json as a GitHub release.
# Usage: tools/release.sh [x.y.z]     (default: next patch version)
# Needs: a clean git tree, pio, and gh (logged in with `gh auth login`).
set -euo pipefail
cd "$(dirname "$0")/.."

pio=$(command -v pio || echo "$HOME/.platformio/penv/bin/pio")
cur=$(sed -n 's/.*-DFW_VERSION=\\"\([0-9.]*\)\\".*/\1/p' platformio.ini)
[ -n "$cur" ] || { echo "FW_VERSION not found in platformio.ini" >&2; exit 1; }
if [ $# -ge 1 ]; then
  new=$1
else
  IFS=. read -r major minor patch <<<"$cur"
  new="$major.$minor.$((patch + 1))"
fi
[[ $new =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "Not x.y.z: $new" >&2; exit 1; }
git diff --quiet HEAD || { echo "Commit or stash your changes first" >&2; exit 1; }

sed -i.bak "s/-DFW_VERSION=\\\\\"$cur\\\\\"/-DFW_VERSION=\\\\\"$new\\\\\"/" platformio.ini && rm platformio.ini.bak
grep -q "FW_VERSION=\\\\\"$new\\\\\"" platformio.ini || { echo "Version bump failed" >&2; exit 1; }

"$pio" run -e esp32dev
out="dist/v$new"
mkdir -p "$out"
cp .pio/build/esp32dev/firmware.bin "$out/"
printf '{"version":"%s"}\n' "$new" >"$out/version.json"

git commit -qm "Release $new" platformio.ini
git tag -a "v$new" -m "BanasisFM $new"
git push origin HEAD "v$new"
# The radio fetches releases/latest/download/{version.json,firmware.bin}: keep these names.
gh release create "v$new" "$out/firmware.bin" "$out/version.json" --title "BanasisFM $new" --generate-notes
echo "Released $new"
