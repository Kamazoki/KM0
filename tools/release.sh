#!/usr/bin/env bash
# Build KM0 for both boards and refresh the GitHub Pages site in docs/:
#   docs/firmware/<board>/km0-<board>-<version>.bin   merged image for esptool at 0x0 (fresh install)
#   docs/firmware/<board>/parts/ + manifest.json      for the in-browser flasher (ESP Web Tools);
#                                                     updates keep the settings partition
#   docs/setup.html, icon and screenshots             copied from setup/ and guide/img
# where <board> is lcd (T-Display-S3, 1.9" LCD) or amoled (T-Display-S3 AMOLED, 1.91").
#
# Usage: tools/release.sh            (uses `pio` from PATH, or set PIO=/path/to/pio)
set -euo pipefail
cd "$(dirname "$0")/.."

PIO="${PIO:-$(command -v pio || echo "$HOME/.venvs/strava_dash/bin/pio")}"
VERSION="$(sed -n 's/^#define FW_VERSION "\(.*\)"/\1/p' src/app.h)"
APP0="$HOME/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"

rm -rf docs/firmware && mkdir -p docs/firmware

for pair in "lcd:tdisplay-s3" "amoled:tdisplay-s3-amoled"; do
  BOARD="${pair%%:*}"; ENV="${pair#*:}"
  BUILD=".pio/build/$ENV"; OUT="docs/firmware/$BOARD"
  echo "Building KM0 v$VERSION for $BOARD ($ENV)"
  "$PIO" run -e "$ENV"
  mkdir -p "$OUT/parts"

  "$PIO" pkg exec --package platformio/tool-esptoolpy -- esptool.py --chip esp32s3 merge_bin \
    -o "$OUT/km0-$BOARD-$VERSION.bin" --flash_mode dio --flash_freq 80m --flash_size 16MB \
    0x0 "$BUILD/bootloader.bin" 0x8000 "$BUILD/partitions.bin" 0xe000 "$APP0" 0x10000 "$BUILD/firmware.bin"

  # separate parts: an update written this way leaves the settings partition (NVS at 0x9000) alone
  cp "$BUILD/bootloader.bin" "$BUILD/partitions.bin" "$APP0" "$OUT/parts/"
  cp "$BUILD/firmware.bin" "$OUT/parts/km0-app-$VERSION.bin"
  cat > "$OUT/manifest.json" <<EOF
{
  "name": "KM0 ($BOARD)",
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
done

cp setup/km0-setup.html docs/setup.html
cp setup/km0-app-icon.png docs/km0-app-icon.png
rm -rf docs/img && cp -R guide/img docs/img
echo "Done: v$VERSION"; ls -la docs/firmware/*/km0-*.bin
