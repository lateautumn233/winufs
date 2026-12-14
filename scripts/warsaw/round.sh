#!/bin/bash
# One WinPE test round with a new winufs build, step by step (each step can be rerun on its own):
#   scripts/warsaw/round.sh N pack PKGDIR [OVERLAY]   upload PKGDIR (inf + sys) and optionally an image overlay
#                                           directory, then build F:\Warsaw45\ufsN.img on the host
#   scripts/warsaw/round.sh N kexec         Android -> AuxiliaryOS (kexec-auxos.sh)
#   scripts/warsaw/round.sh N boot          wait for AuxiliaryOS, stage ufsN.img, efi run, release the KD break
#   scripts/warsaw/round.sh N vboot         same, but boot /data/vhdx/pe.vhdx mapped by vhdmap at boot
#   scripts/warsaw/round.sh N ip            wait for the WinPE address announce
#   scripts/warsaw/round.sh N pe IP "cmd"   run a command in WinPE (IP 169.254.3.5 from round 57 on)
#   scripts/warsaw/round.sh N back IP       wpeutil reboot to Android, then last_kmsg
set -eo pipefail
USBIP_BUSID=${USBIP_BUSID:-3-4}   # the phone on the debug host, shared with the dev box over usbip
here="$(cd "$(dirname "$0")" && pwd)"
n=${1:?round number}
step=${2:?step}
serial=${SERIAL:-$(cat ~/.config/winufs/serial 2>/dev/null)}
host() { python3 "$here/host.py" run "$here/$1" "${@:2}"; }
case $step in
pack)
    pkg=${3:?package dir}
    name=pkg$n
    tmp=$(mktemp -d)
    cp -r "$pkg" "$tmp/$name"
    python3 "$here/host.py" put "$tmp/$name"
    overlay=
    if [ -n "${4:-}" ]; then
        overlay=overlay$n
        cp -r "$4" "$tmp/$overlay"
        python3 "$here/host.py" put "$tmp/$overlay"
    fi
    rm -rf "$tmp"
    host pack-pe.ps1 "$name" "ufs$n" $overlay
    ;;
kexec)
    "$here/kexec-auxos.sh" "$n" "${3:-}"
    ;;
boot|vboot)
    # one adb server at a time: the debug host drives the phone from here until it is back in Android
    # wait for the AuxiliaryOS gadget (1d6b:1040) on the host, then make sure it is not shared with the dev box
    # (the autoattach service would grab it): staging and KDNET run on the host
    adb kill-server 2>/dev/null || true
    python3 "$here/host.py" ps <<< "\$t=(Get-Date).AddMinutes(3); while ((Get-Date) -lt \$t -and !(usbipd list | Select-String '$USBIP_BUSID +1d6b:1040')) { Start-Sleep 3 }; usbipd unbind --busid $USBIP_BUSID 2>&1" || true
    if [ "$step" = vboot ]; then
        host stage-vhdx.ps1 | tee "$here/../../out/p0/stage$n.log"
        host efi-run.ps1
    else
        host stage-pe.ps1 "F:\\Warsaw45\\ufs$n.img" | tee "$here/../../out/p0/stage$n.log"
        host efi-run.ps1
    fi
    for i in {1..20}; do sleep 5; host kd.ps1 go | grep -q GO && break || true; done
    host kd.ps1 status
    ;;
ip)
    host pe.ps1 wait "${3:-180}"
    ;;
pe)
    host pe.ps1 "${3:?ip}" "${4:-ver}"
    ;;
back)
    host pe.ps1 "${3:?ip}" reboot || true
    # share the phone with the Linux dev box again once Android's USB device is up on the host (binding the
    # WinPE KDNET device instead does not carry over); the usbip-autoattach service then picks it up
    python3 "$here/host.py" ps <<< "\$t=(Get-Date).AddMinutes(2); while ((Get-Date) -lt \$t -and !(usbipd list | Select-String '$USBIP_BUSID +18d1:')) { Start-Sleep 3 }; adb kill-server 2>\$null; usbipd unbind --busid $USBIP_BUSID 2>&1; Start-Sleep 3; usbipd bind --busid $USBIP_BUSID --force 2>&1" || true
    for i in {1..24}; do timeout 5 adb -s "$serial" get-state >/dev/null 2>&1 && break; sleep 5; done
    "$here/last-kmsg.sh" "$n"
    ;;
*)
    sed -n '2,9p' "$0"; exit 2
    ;;
esac
