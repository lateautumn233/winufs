#!/bin/bash
# Android -> AuxiliaryOS on the Warsaw phone through kexec-lkm (Android must be booted, rooted, no crosvm running).
#   scripts/warsaw/kexec-auxos.sh N [KERNEL]     N = round number (logs under out/p0/), KERNEL default
#                                                 out/warsaw-worktree/build-p0/test58.kern (KEYS=1: key handoff)
# Read-only UFS, physical-DMA UFS handoff and KDNET USB are on the command line. The phone reboots into
# AuxiliaryOS a few seconds after this returns; wait for `adb shell uname -s` = AuxiliaryOS.
set -eo pipefail
cd "$(dirname "$0")/../.."
n=${1:?round number}
kern=${2:-out/warsaw-worktree/build-p0/test58.kern}
serial=${SERIAL:-PHONE-SERIAL}
append="panic=10 qcom_scm.download_mode=mini bootserial=ramoops display_no_firmware_fb qcom_ufs.readonly=1 arm_smmu.handoff=1 warsaw_kdnet=1 ${EXTRA_APPEND:-}"
# KEYS=1: AuxOS converts the userdata metadata + DE keys through KeyMint (3 conversions, read-only) and hands the
# wrapped keys to Windows in the reserved page of the UFS _CRS (qcom_ufs.key_handoff). GPT unique GUIDs of this
# phone's userdata (sda34) and metadata (sda17).
if [ "${KEYS:-0}" = 1 ]; then
    append="$append qcom_ufs.key_handoff=1 qcom_qtee.query=keymint-ro-fbe qcom_qtee.volatile_keymint=1 qcom_qtee.binding=none qcom_qtee.fbe_conversions=3 qcom_ice.use_wrapped_keys=1 qcom_ufs.userdata_partuuid=${USERDATA_PARTUUID:-cec23c3c-1f38-6a23-25f8-449c5cded904} qcom_ufs.metadata_partuuid=${METADATA_PARTUUID:-088bb81d-1a80-0cb2-d806-c276c543b0ea}"
fi
mkdir -p out/p0
date +%s >out/p0/run$n.id
adb -s $serial push "$kern" /data/local/tmp/kexec/test$n.kern
adb -s $serial push out/warsaw-worktree/build-p0/initramfs.cpio /data/local/tmp/kexec/
adb -s $serial shell "su -c 'cd /data/local/tmp/kexec && ! pidof crosvm && insmod kexec_lkm.ko wdt_bite_ms=40000 full_mem_min_pages=8192 keep_drivers=msm_drm && sync && echo 3 >/proc/sys/vm/drop_caches && echo 1 >/proc/sys/vm/compact_memory && ./kexec-lkm load --kernel test$n.kern --initrd initramfs.cpio --max-chunk 64 --append \"$append\" --dump-dtb next.dtb'" | tee out/p0/phone-load$n.log | tail -1
adb -s $serial shell "su -c '/data/local/tmp/kexec/kexec-lkm memscan'" | tee out/p0/memscan$n.log | head -2
adb -s $serial shell "su -c 'if grep -q ^mtdoops /proc/modules; then rmmod mtdoops || exit 1; fi; ! grep -q ^mtdoops /proc/modules && ! pidof crosvm && sync'"
adb -s $serial shell "su -c 'cd /data/local/tmp/kexec; setsid nohup ./kexec-lkm exec >exec.log 2>&1 </dev/null &'"
echo "kexec started (round $n)"
