#!/usr/bin/env bash
# Build only. Never contact a device or execute kexec.
set -euo pipefail
key=$(realpath "${1:?supply the development host adbkey.pub}")
cd "$(dirname "$0")/.."
base=${KEXEC_ROOT:-$HOME/kexec}
src=$base/src/AuxiliaryOS
rev=6e7366f807d78df0d78c57e67bd0d21896d907d4
top=$PWD/out/warsaw
dst=$top/src/AuxiliaryOS
[[ $(git -C "$src" rev-parse HEAD) == "$rev" ]] || { echo "Expected AuxOS $rev" >&2; exit 1; }
python3 "$src/utils/validate-adb-keys.py" "$key"
[[ -s "$key" ]]
mkdir -p out
mkdir "$top" # refuse to overwrite a previous experiment
mkdir -p "$top"/{configs,scripts,dist/android15-6.6,overlay/etc/adb}
git clone -q --local --no-checkout "$src" "$dst"
git -C "$dst" checkout -q --detach "$rev"
git -C "$src" submodule foreach --quiet 'echo "$sm_path"' |
while read -r sub; do
    rsync -a --exclude=.git "$src/$sub/" "$dst/$sub/"
done
git -C "$dst" apply "$PWD/auxos/warsaw-winpe.patch"
profile=build-p0
if [[ ${P0_PROBE:-0} == 1 ]]; then
    git -C "$dst" apply "$PWD/auxos/warsaw-p0-probe.patch"
    profile=build-probe
fi
mkdir "$top/$profile"
cp "$base"/scripts/{build-auxos,kexec-run}.sh "$top/scripts/"
cp "$base/configs/warsaw-kexec_defconfig" "$top/configs/"
cp "$base/dist/android15-6.6/kexec_lkm.ko" "$top/dist/android15-6.6/"
cp "$base/dist/kexec-lkm" "$top/dist/"
"$top/scripts/build-auxos.sh"
AUX_SRC="$dst" AUX_BUILD="$top/build-warsaw" scripts/build-p0-copy.sh
install -m 600 "$key" "$top/overlay/etc/adb/adb_keys"
(
    cd "$top/overlay"
    printf 'etc\netc/adb\netc/adb/adb_keys\n' | cpio -o -H newc --owner=0:0 > ../adb.cpio
)
cat out/p0/p0-initramfs.cpio "$top/adb.cpio" > "$top/$profile/initramfs.cpio"
cp "$top/build-warsaw/kernel.kern" "$top/$profile/"
