#!/usr/bin/env bash
# Build KM0 and refresh the GitHub Pages site in docs/:
#   - docs/firmware/km0-<version>.bin  one merged image (bootloader + partitions + app) for esptool at 0x0 (fresh install)
#   - docs/firmware/parts/ + manifest.json  for the in-browser flasher (ESP Web Tools); updates keep settings
#   - docs/setup.html + icon           copied from setup/
#
# Usage: tools/release.sh            (uses `pio` from PATH, or set PIO=/path/to/pio)
set -euo pipefail
cd "$(dirname "$0")/.."

PIO="${PIO:-$(command -v pio || echo "$HOME/.venvs/strava_dash/bin/pio")}"
VERSION="$(sed -n 's/^#define FW_VERSION "\(.*\)"/\1/p' src/app.h)"
BUILD=.pio/build/tdisplay-s3
APP0="$HOME/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"

echo "Building KM0 v$VERSION"
"$PIO" run

mkdir -p docs/firmware
rm -f docs/firmware/km0-*.bin
"$PIO" pkg exec --package platformio/tool-esptoolpy -- esptool.py --chip esp32s3 merge_bin \
  -o "docs/firmware/km0-$VERSION.bin" --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x0 "$BUILD/bootloader.bin" 0x8000 "$BUILD/partitions.bin" 0xe000 "$APP0" 0x10000 "$BUILD/firmware.bin"

# The web flasher writes the parts separately so an update leaves the settings partition (NVS at 0x9000)
# alone; the merged image above fills that gap and is meant for a fresh install with esptool.
rm -rf docs/firmware/parts && mkdir -p docs/firmware/parts
cp "$BUILD/bootloader.bin" "$BUILD/partitions.bin" "$APP0" docs/firmware/parts/
cp "$BUILD/firmware.bin" "docs/firmware/parts/km0-app-$VERSION.bin"

cat > docs/firmware/manifest.json <<EOF
{
  "name": "KM0",
  "version": "$VERSION",
  "new_install_prompt_erase": true,
  "builds": [
    {
      "chipFamily": "ESP32-S3",
      "parts": [
        { "path": "parts/bootloader.bin", "offset": 0 },
        { "path": "parts/partitions.bin", "offset": 32768 },
        { "path": "parts/boot_app0.bin", "offset": 57344 },
        { "path": "parts/km0-app-$VERSION.bin", "offset": 65536 }
      ]
    }
  ]
}
EOF

cp setup/km0-setup.html docs/setup.html
cp setup/km0-app-icon.png docs/km0-app-icon.png
rm -rf docs/img && cp -R guide/img docs/img
echo "Done: docs/firmware/km0-$VERSION.bin ($(du -h "docs/firmware/km0-$VERSION.bin" | cut -f1))"
