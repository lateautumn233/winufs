#!/usr/bin/env python3
"""Validate serialized Warsaw DBG2 USB OEM records from an ACPI table dump."""
import argparse
from pathlib import Path
import re
import struct
import sys


def u16(data, offset):
    return struct.unpack_from("<H", data, offset)[0]


def validate_oem(index, oem, phy_clear):
    if len(oem) != 148:
        raise ValueError(f"USB entry {index} OEM length is {len(oem)}, expected 148")
    controller, reserved, signature, writes = struct.unpack_from("<HHII", oem)
    core, reserved1, reserved2, core_signature = struct.unpack_from("<BBHI", oem, 140)
    fixups = [struct.unpack_from("<BBHIII", oem, 12 + i * 16) for i in range(8)]
    ordinal = index
    if (controller, reserved, signature, core, reserved1, reserved2, core_signature) != (
        5, 0, 0x46495832, ordinal % 2, 0, 0, 0x55534243
    ):
        raise ValueError(f"USB entry {index} OEM header/core is invalid")
    hs = ordinal < 2
    expected = [
        (0, 2, 0, 0xC700 if hs else 0xC704,
         0xFFFFFFF8 if hs else 0xFFFFE1FF, 0),
        (0, 2 if hs else 1, 0, 0xF8810, 0, 0x10100000),
        (0, 2, 0, 0xF88B4, 0, 0xDEB),
    ]
    if phy_clear and ordinal < 2:
        expected.append((0, 1, 0, 0xC200, 0xFFFFFEBF, 0))
    if writes != len(expected) or fixups[:len(expected)] != expected:
        raise ValueError(f"USB entry {index} OEM fixups differ from the requested profile")
    return writes


def check_oem_log(path, phy_clear):
    data = path.read_bytes().decode("utf-8", errors="replace")
    offsets = {}
    chunks = {}
    for line in data.splitlines():
        m = re.search(r"DBG2 actual\[(\d+)\] entry=(\d+) name=(\d+) oem_offset=(\d+) oem_size=(\d+)", line)
        if m:
            index, entry, name, oem_offset, oem_size = map(int, m.groups())
            if (entry, name, oem_offset, oem_size) != (212, 10, 64, 148):
                raise ValueError(f"serialized entry {index} has unexpected layout")
            offsets[index] = bytearray(148)
            chunks[index] = set()
            continue
        m = re.search(r"DBG2 actual\[(\d+)\]\+(\d+)\s+((?:[0-9a-fA-F]{2}\s*)+)", line)
        if m:
            index, start = int(m.group(1)), int(m.group(2), 16)
            raw = bytes.fromhex(m.group(3))
            if index not in offsets or start + len(raw) > 148:
                raise ValueError("serialized OEM chunk is out of bounds")
            offsets[index][start:start + len(raw)] = raw
            chunks[index].update(range(start, start + len(raw)))
    if len(offsets) not in (2, 4):
        raise ValueError(f"expected two or four HS/SS USB OEM records, found {sorted(offsets)}")
    for ordinal, index in enumerate(sorted(offsets)):
        if chunks[index] != set(range(148)):
            raise ValueError(f"USB entry {index} OEM bytes are incomplete")
        slot = ordinal * (4 // len(offsets))
        writes = validate_oem(slot, offsets[index], phy_clear)
        print(f"entry={index} bytes=148 writes={writes} phy_clear={int(writes == 4)}")
    return 0


def check(path, phy_clear):
    data = path.read_bytes()
    if len(data) < 44 or data[:4] != b"DBG2":
        raise ValueError("not a complete DBG2 table")
    length = struct.unpack_from("<I", data, 4)[0]
    count = struct.unpack_from("<I", data, 40)[0]
    if length != len(data) or sum(data) & 0xFF:
        raise ValueError("table length or ACPI checksum is invalid")
    offset = 44
    usb = []
    for index in range(count):
        if offset + 22 > length:
            raise ValueError(f"entry {index} header is truncated")
        size = u16(data, offset + 1)
        windows = data[offset + 3]
        name_size = u16(data, offset + 4)
        name_offset = u16(data, offset + 6)
        oem_size = u16(data, offset + 8)
        oem_offset = u16(data, offset + 10)
        end = offset + size
        if size < 22 or end > length or not windows:
            raise ValueError(f"entry {index} bounds are invalid")
        if name_offset + name_size > size:
            raise ValueError(f"entry {index} namespace bounds are invalid")
        name = data[offset + name_offset:offset + name_offset + name_size]
        if name != b"\\_SB.URS0\0":
            offset = end
            continue
        if oem_size != 148 or oem_offset + oem_size > size:
            raise ValueError(f"entry {index} OEM bounds are invalid")
        oem = data[offset + oem_offset:offset + oem_offset + oem_size]
        controller, reserved, signature, writes = struct.unpack_from("<HHII", oem)
        core, reserved1, reserved2, core_signature = struct.unpack_from("<BBHI", oem, 140)
        fixups = [struct.unpack_from("<BBHIII", oem, 12 + i * 16) for i in range(8)]
        if (controller, reserved, signature, reserved1, reserved2, core_signature) != (
            5, 0, 0x46495832, 0, 0, 0x55534243
        ):
            raise ValueError(f"entry {index} OEM header is invalid")
        base = struct.unpack_from("<Q", data, offset + 22 + 4)[0]
        usb.append({
            "index": index, "name": name.rstrip(b"\0").decode("ascii"),
            "entry_size": size, "name_size": name_size, "oem_offset": oem_offset,
            "base": base, "writes": writes, "fixups": fixups, "core": core, "oem": oem,
        })
        offset = end
    if len(usb) not in (2, 4):
        raise ValueError(f"expected 2 or 4 HS/SS Warsaw USB debug entries, found {len(usb)}")
    for ordinal, entry in enumerate(usb):
        slot = ordinal * (4 // len(usb))
        expected_base = 0x0A600000 if slot % 2 == 0 else 0x0A800000
        expected_core = slot % 2
        if entry["base"] != expected_base or entry["core"] != expected_core:
            raise ValueError(f"USB entry {entry['index']} controller order or core is invalid")
        if entry["oem_offset"] != 64 or entry["entry_size"] != 212:
            raise ValueError(f"USB entry {entry['index']} name/OEM offsets differ from the expected layout")
        writes = validate_oem(slot, entry["oem"], phy_clear)
        print(
            f"entry={entry['index']} name={entry['name']} base=0x{entry['base']:x} "
            f"oem_offset={entry['oem_offset']} oem_size=148 writes={writes} "
            f"phy_clear={int(writes == 4)}"
        )
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("table", type=Path)
    parser.add_argument("--log", action="store_true", help="parse the kernel's serialized OEM byte dump")
    parser.add_argument("--phy-clear", action="store_true", help="expect the phase-1 USB2 PHY clear fixup")
    args = parser.parse_args()
    try:
        sys.exit(check_oem_log(args.table, args.phy_clear) if args.log else check(args.table, args.phy_clear))
    except (OSError, ValueError, struct.error) as error:
        parser.error(str(error))
