#!/usr/bin/env bash
# Build a GPT disk for read-only loop attachment in AuxOS RAM.
set -euo pipefail
media=$(realpath "${1:?usage: make-p0-disk.sh MEDIA OUTPUT.img}")
output=${2:?missing output image}
test ! -e "$output" || { echo "Output exists: $output" >&2; exit 1; }
for f in efi/boot/bootaa64.efi efi/microsoft/boot/bcd boot/boot.sdi sources/boot.wim; do
    test -s "$media/$f" || { echo "Missing $f" >&2; exit 1; }
done
work=$(mktemp -d "$(dirname "$output")/.p0.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
disk=$work/rescue.img
# Leave room for FATs, GPT and sector alignment.
mib=$(( $(du -sm --apparent-size "$media" | cut -f1) + 48 ))
esp=$work/esp.fat
truncate -s "$((mib-2))M" "$esp"
mkfs.fat -F 32 -n WINUFS -h 2048 "$esp"
fat=$esp
mcopy -i "$fat" -s "$media"/* ::/
fsck.fat -n "$esp"
truncate -s "${mib}M" "$disk"
sgdisk -n "1:2048:$(( (mib-1)*2048-1 ))" -t 1:ef00 -c 1:WINUFS "$disk"
sgdisk -v "$disk"
dd if="$esp" of="$disk" bs=1M seek=1 conv=notrunc,sparse status=none
fat=$disk@@1048576
for f in efi/boot/bootaa64.efi efi/microsoft/boot/bcd boot/boot.sdi sources/boot.wim; do
    mtype -i "$fat" "::/$f" | cmp - "$media/$f"
done
ln "$disk" "$output"
sha256sum "$output"
