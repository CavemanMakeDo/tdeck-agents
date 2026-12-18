#!/usr/bin/env bash
# Merge bootloader, partition table, boot_app0 and the app into one image flashed at 0x0
# (what the web flasher installs). Usage: merge-bin.sh <out.bin>   (after `pio run -d firmware`)
set -euo pipefail
out=${1:?usage: merge-bin.sh <out.bin>}
here=$(cd "$(dirname "$0")/.." && pwd)
build="$here/.pio/build/tdeck"
boot_app0=$(ls ~/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin)
esptool=$(command -v esptool || echo "python -m esptool")   # esptool >= 5
mkdir -p "$(dirname "$out")"
$esptool --chip esp32s3 merge-bin -o "$out" --flash-mode keep --flash-size 16MB \
  0x0 "$build/bootloader.bin" 0x8000 "$build/partitions.bin" 0xe000 "$boot_app0" 0x10000 "$build/firmware.bin"
echo "wrote $out"
