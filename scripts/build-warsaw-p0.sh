#!/usr/bin/env bash
# Build only. Never contact a device or execute kexec.
set -euo pipefail
key=$(realpath "${1:?supply the development host adbkey.pub}")
cd "$(dirname "$0")/.."
base=${KEXEC_ROOT:-$HOME/kexec}
src=$PWD/AuxiliaryOS
top=$(realpath -m "${WARSAW_OUT:-$PWD/out/warsaw-worktree}")
profile=build-p0
python3 "$src/utils/validate-adb-keys.py" "$key"
[[ -s "$key" ]]
mkdir -p "$top"/{configs,scripts,dist/android15-6.6,overlay/etc/adb,src,"$profile"}
# The kexec build helper expects src/AuxiliaryOS relative to its output root.
dst=$top/src/AuxiliaryOS
if [[ ! -e "$dst" ]]; then
    ln -s "$src" "$dst"
elif [[ ! "$dst" -ef "$src" ]]; then
    echo "Unexpected AuxOS source at $dst" >&2
    exit 1
fi
cp "$base"/scripts/{build-auxos,kexec-run}.sh "$top/scripts/"
cp "$base/configs/warsaw-kexec_defconfig" "$top/configs/"
cp "$base/dist/android15-6.6/kexec_lkm.ko" "$top/dist/android15-6.6/"
cp "$base/dist/kexec-lkm" "$top/dist/"
NODISP= "$top/scripts/build-auxos.sh"
AUX_SRC="$src" AUX_BUILD="$top/build-warsaw" scripts/build-p0-copy.sh
install -m 600 "$key" "$top/overlay/etc/adb/adb_keys"
(
    cd "$top/overlay"
    printf 'etc\netc/adb\netc/adb/adb_keys\n' | cpio -o -H newc --owner=0:0 > ../adb.cpio
)
cat out/p0/p0-initramfs.cpio "$top/adb.cpio" > "$top/$profile/initramfs.cpio"
cp "$top/build-warsaw/kernel.kern" "$top/$profile/"
