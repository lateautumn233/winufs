#!/bin/bash
# One WinPE test round with a new winufs build, step by step (each step can be rerun on its own):
#   scripts/warsaw/round.sh N pack PKGDIR   upload PKGDIR (inf + sys) and build F:\Warsaw45\ufsN.img on the host
#   scripts/warsaw/round.sh N kexec         Android -> AuxiliaryOS (kexec-auxos.sh)
#   scripts/warsaw/round.sh N boot          wait for AuxiliaryOS, stage ufsN.img, efi run, release the KD break
#   scripts/warsaw/round.sh N ip            wait for the WinPE address announce
#   scripts/warsaw/round.sh N pe IP "cmd"   run a command in WinPE
#   scripts/warsaw/round.sh N back IP       wpeutil reboot to Android, then last_kmsg
set -eo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
n=${1:?round number}
step=${2:?step}
serial=${SERIAL:-PHONE-SERIAL}
host() { python3 "$here/host.py" run "$here/$1" "${@:2}"; }
case $step in
pack)
    pkg=${3:?package dir}
    name=pkg$n
    tmp=$(mktemp -d)
    cp -r "$pkg" "$tmp/$name"
    python3 "$here/host.py" put "$tmp/$name"
    rm -rf "$tmp"
    host pack-pe.ps1 "$name" "ufs$n"
    ;;
kexec)
    "$here/kexec-auxos.sh" "$n" "${3:-}"
    ;;
boot)
    for i in {1..60}; do
        [ "$(timeout 5 adb -s $serial shell uname -s 2>/dev/null | tr -d '\r')" = AuxiliaryOS ] && break
        sleep 3
    done
    host stage-pe.ps1 "F:\\Warsaw45\\ufs$n.img" | tee "$here/../../out/p0/stage$n.log"
    host efi-run.ps1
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
    "$here/last-kmsg.sh" "$n"
    ;;
*)
    sed -n '2,9p' "$0"; exit 2
    ;;
esac
