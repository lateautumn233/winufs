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
    start = next((i for i, line in enumerate(lines) if line.endswith(marker)), None)
    if start is None:
        return "No matching EFI commit marker (stale or incomplete log)", 1
    events = [marker.decode()]
    for line in lines[start + 1:]:
        if b"P0 run " in line and b"P0 run %d: " % run not in line:
            break
        if b"kexec-arm64: entering EL1 at " in line:
            events.append("EL1 entry announced (before transfer)")
            break
        event = re.search(
            rb"P0 probe: Gunyah watchdog left armed \([0-9]+ s\)$|"
            rb"P0 run [0-9]+: device stop complete$|"
            rb"EFI Runtime [0-9]+ handoff: (?:stopped [0-9]+ DMA producers and "
            rb"[0-9]+ secondary CPUs|runtime services activated, ExitBootServices took [0-9]+ms)$",
            line)
        if event:
            events.append(event[0].decode())
    return "\n".join(events), 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=int)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    message, status = check(args.log.read_bytes(), args.run)
    print(message)
    sys.exit(status)
