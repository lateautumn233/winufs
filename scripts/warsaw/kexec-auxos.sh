#!/bin/bash
# Android -> AuxiliaryOS on the Warsaw phone through kexec-lkm (Android must be booted, rooted, no crosvm running).
#   scripts/warsaw/kexec-auxos.sh N [KERNEL]     N = round number (logs under out/p0/), KERNEL default
#                                                 out/warsaw-worktree/build-p0/test58.kern (KEYS=0: no FBE probe)
# Read-only UFS, physical-DMA UFS handoff and KDNET USB are on the command line. The phone reboots into
# AuxiliaryOS a few seconds after this returns; wait for `adb shell uname -s` = AuxiliaryOS.
set -eo pipefail
cd "$(dirname "$0")/../.."
n=${1:?round number}
kern=${2:-out/warsaw-worktree/build-p0/test58.kern}
serial=${SERIAL:-$(cat ~/.config/winufs/serial 2>/dev/null)}
append="panic=10 qcom_scm.download_mode=mini bootserial=ramoops display_no_firmware_fb qcom_ufs.readonly=1 arm_smmu.handoff=1 warsaw_kdnet=1 ${EXTRA_APPEND:-}"
# By default (KEYS=1) AuxOS converts the userdata metadata + DE keys through KeyMint (3 conversions, read-only),
# mounts the decrypted userdata read-only on /data, and hands the wrapped keys to Windows in the reserved page of
# the UFS _CRS (qcom_ufs.key_handoff). GPT unique GUIDs of this phone's userdata (sda34) and metadata (sda17).
if [ "${KEYS:-1}" = 1 ]; then
    append="$append qcom_ufs.key_handoff=1 qcom_qtee.query=keymint-ro-fbe qcom_qtee.volatile_keymint=1 qcom_qtee.binding=none qcom_qtee.fbe_conversions=3 qcom_ice.use_wrapped_keys=1 qcom_ufs.userdata_partuuid=${USERDATA_PARTUUID:-cec23c3c-1f38-6a23-25f8-449c5cded904} qcom_ufs.metadata_partuuid=${METADATA_PARTUUID:-088bb81d-1a80-0cb2-d806-c276c543b0ea}"
fi
mkdir -p out/p0
date +%s >out/p0/run$n.id
adb -s $serial push "$kern" /data/local/tmp/kexec/test$n.kern
adb -s $serial push out/warsaw-worktree/build-p0/initramfs.cpio /data/local/tmp/kexec/
# full-mem: at exec kexec-lkm rewrites /memory with the runs of >= min_pages safe pages only. A sandbox chunk counts
# as safe, but a small chunk between pages Android still uses stays a short run and drops out of /memory, and
# whatever segment sits in it is lost: round 73 put the initrd in a 4 MiB chunk and AuxiliaryOS rejected it
# ("initrd is outside available memory": no /etc/adb/adb_keys, no apps). So every segment must lie in a chunk of
# at least min_pages pages; otherwise free the sandbox and load again.
min_pages=8192
placement_ok() {
    local log=$1 seg s e i ok
    local -a cs=() ce=()
    while read -r s e; do cs+=($((s))); ce+=($((e))); done < <(sed -nE 's/^chunk +[0-9]+: (0x[0-9a-f]+)-(0x[0-9a-f]+).*/\1 \2/p' "$log")
    for seg in kernel initrd dtb; do
        read -r s e < <(sed -nE "s/^$seg +(0x[0-9a-f]+)-(0x[0-9a-f]+).*/\1 \2/p" "$log") || true
        if [ -z "$s" ]; then echo "placement: no $seg line in $log" >&2; return 1; fi
        ok=0
        for i in "${!cs[@]}"; do
            if (( s >= cs[i] && e <= ce[i] )); then
                if (( ce[i] - cs[i] >= min_pages * 4096 )); then ok=1; else
                    echo "placement: $seg $s-$e is in a $(( (ce[i] - cs[i]) >> 20 )) MiB chunk, under $(( min_pages >> 8 )) MiB: it would not reach /memory" >&2
                fi
            fi
        done
        [ $ok = 1 ] || return 1
    done
}
for try in 1 2 3; do
    adb -s $serial shell "su -c 'cd /data/local/tmp/kexec && ! pidof crosvm && { grep -q ^kexec_lkm /proc/modules || insmod kexec_lkm.ko wdt_bite_ms=40000 full_mem_min_pages=$min_pages keep_drivers=msm_drm; } && ./kexec-lkm free && sync && echo 3 >/proc/sys/vm/drop_caches && echo 1 >/proc/sys/vm/compact_memory && ./kexec-lkm load --kernel test$n.kern --initrd initramfs.cpio --max-chunk 64 --append \"$append\" --dump-dtb next.dtb'" | tee out/p0/phone-load$n.log | tail -1
    if placement_ok out/p0/phone-load$n.log; then break; fi
    if [ $try = 3 ]; then
        adb -s $serial shell "su -c '/data/local/tmp/kexec/kexec-lkm free'"
        echo "no usable placement after $try loads, not executing" >&2
        exit 1
    fi
    echo "placement: load again ($try)" >&2
done
adb -s $serial shell "su -c '/data/local/tmp/kexec/kexec-lkm memscan'" | tee out/p0/memscan$n.log | head -2
adb -s $serial shell "su -c 'if grep -q ^mtdoops /proc/modules; then rmmod mtdoops || exit 1; fi; ! grep -q ^mtdoops /proc/modules && ! pidof crosvm && sync'"
adb -s $serial shell "su -c 'cd /data/local/tmp/kexec; setsid nohup ./kexec-lkm exec >exec.log 2>&1 </dev/null &'"
echo "kexec started (round $n)"
