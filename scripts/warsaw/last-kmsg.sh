#!/bin/bash
# After the phone is back in Android: pull last_kmsg of round N and show the handoff milestones.
#   scripts/warsaw/last-kmsg.sh N     -> out/p0/bootN-kmsg.log
cd "$(dirname "$0")/../.."
n=${1:?round number}
serial=${SERIAL:-$(cat ~/.config/winufs/serial 2>/dev/null)}
adb -s $serial wait-for-device
for i in {1..35}; do
    adb -s $serial exec-out 'su -c "cat /data/vendor/diag/last_kmsg"' >out/p0/boot$n-kmsg.log
    grep -aq "$(cat out/p0/run$n.id 2>/dev/null || echo none)" out/p0/boot$n-kmsg.log && break
    sleep 3
done
grep -aE 'EFI boot disk:|ExitBootServices took|ResetSystem|FIFO|eps=f|jumping to' out/p0/boot$n-kmsg.log | tail -6 | cut -c1-170
adb -s $serial shell getprop sys.boot_completed
