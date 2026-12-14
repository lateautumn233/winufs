#!/usr/bin/env python3
"""Report only the latest kexec's matching P0 EFI markers, never raw logs."""
import argparse
from pathlib import Path
import re
import sys


def check(data, run):
    _, boundary, boot = data.rpartition(b"kexec_lkm: bye")
    if not 0 < run <= 0xffffffff:
        return "Invalid run ID", 1
    if not boundary:
        return "No kexec boundary", 1
    marker = b"P0 run %d: EFI commit before device stop" % run
    lines = [line for line in boot.splitlines() if b"prev:" not in line]
    usb = b"P0 run %d: USB debug yield requested" % run
    start = next((i for i, line in enumerate(lines) if line.endswith((marker, usb))), None)
    if start is None:
        return "No matching P0 marker (stale or incomplete log)", 1
    events = [(usb if lines[start].endswith(usb) else marker).decode()]
    for line in lines[start + 1:]:
        if b"P0 run " in line and b"P0 run %d: " % run not in line:
            break
        if b"kexec-arm64: entering EL1 at " in line:
            events.append("EL1 entry announced (before transfer)")
            break
        event = re.search(
            rb"P0 probe: Gunyah watchdog left armed \([0-9]+ s\)$|"
            rb"P0 run [0-9]+: (?:EFI commit before device stop|device stop complete|USB probe timed out)$|"
            rb"Warsaw DBG2\[[0-9]+\] [0-9a-f:]+ [^ ]+ base=0x[0-9a-f]+ OEM=[0-9]+$|"
            rb"KDNET DWC3 (?:map failed: [0-9]+|core and QSCRATCH mapped)$|"
            rb"KDNET DWC3 TX FIFOs (?:ready|skipped):.*$|"
            rb"ResetSystem type [0-9]+ status 0x[0-9a-f]+ data-size [0-9]+$|"
            rb"P0 run [0-9]+: EFI calls=[0-9]+ svc=[0-9]+ returned=[01](?: elr=0x[0-9a-f]+ lr=0x[0-9a-f]+ imgbase=0x[0-9a-f]+ rva=0x[0-9a-f]+)?$|"
            rb"P0 run [0-9]+: EL1 exits=[0-9]+ reason=[0-9]+ pc=0x[0-9a-f]+ pstate=0x[0-9a-f]+ esr=0x[0-9a-f]+ far=0x[0-9a-f]+ vector=0x[0-9a-f]+$|"
            rb"P0 run [0-9]+: EL1 native enters=[0-9]+ pc=0x[0-9a-f]+$|"
            rb"P0 run [0-9]+: EL1 native returns=[0-9]+ pc=0x[0-9a-f]+ esr=0x[0-9a-f]+ far=0x[0-9a-f]+ vector=0x[0-9a-f]+$|"
            rb"efi-exec: Runtime [0-9]+ generation [0-9]+ image 0x[0-9a-f]+ PC 0x[0-9a-f]+: ResetSystem$|"
            rb"boot debugger: [^ ]+ (?:yielded to the EFI image|taken back)$|"
            rb"EFI Runtime [0-9]+ handoff: (?:stopped [0-9]+ DMA producers and "
            rb"[0-9]+ secondary CPUs|runtime services activated, ExitBootServices took [0-9]+ms)$",
            line)
        if event:
            value = event[0].decode()
            if not events or events[-1] != value:
                events.append(value)
    return "\n".join(events), 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=int)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    message, status = check(args.log.read_bytes(), args.run)
    print(message)
    sys.exit(status)
