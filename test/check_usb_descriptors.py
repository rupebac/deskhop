#!/usr/bin/env python3
"""Checks the USB configuration descriptors compiled into a firmware ELF.

Usage: check_usb_descriptors.py <deskhop.elf> [--debug]
Needs arm-none-eabi-nm/objdump on PATH (they are in the build container).
"""
import subprocess
import sys


def symbol_bytes(elf, name):
    out = subprocess.check_output(["arm-none-eabi-nm", "-S", elf], text=True)
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 4 and parts[3] == name:
            addr, size = int(parts[0], 16), int(parts[1], 16)
            break
    else:
        sys.exit(f"symbol {name} not found")
    dump = subprocess.check_output(["arm-none-eabi-objdump", "-s", f"--start-address={addr:#x}",
                                    f"--stop-address={addr + size:#x}", elf], text=True)
    data = bytearray()
    for line in dump.splitlines():
        cols = line.split()
        if len(cols) > 1 and len(cols[0]) == 8 and all(c in "0123456789abcdef" for c in cols[0]):
            for word in cols[1:5]:
                if all(c in "0123456789abcdef" for c in word):
                    data += bytes.fromhex(word)
    return bytes(data[:size])


def check(name, desc, expected_itfs, expected_classes):
    assert desc[1] == 2, f"{name}: not a configuration descriptor"
    total = desc[2] | desc[3] << 8
    assert total == len(desc), f"{name}: wTotalLength {total} != {len(desc)}"
    itf_nums, classes, eps = [], [], []
    i = 0
    while i < len(desc):
        length, dtype = desc[i], desc[i + 1]
        if dtype == 4:  # interface
            itf_nums.append(desc[i + 2])
            classes.append(desc[i + 5])
        elif dtype == 5:  # endpoint
            eps.append(desc[i + 2])
        i += length
    assert i == len(desc), f"{name}: descriptor walk overran"
    assert desc[4] == len(itf_nums), f"{name}: bNumInterfaces {desc[4]} != {len(itf_nums)}"
    assert itf_nums == list(range(len(itf_nums))), f"{name}: interfaces not contiguous: {itf_nums}"
    assert len(itf_nums) == expected_itfs, f"{name}: {len(itf_nums)} interfaces, expected {expected_itfs}"
    assert classes[:3] == [3, 3, 3], f"{name}: first three interfaces must be HID, got {classes}"
    assert classes == expected_classes, f"{name}: classes {classes} != {expected_classes}"
    assert len(eps) == len(set(eps)), f"{name}: duplicate endpoints {[hex(e) for e in eps]}"
    print(f"OK {name}: {len(itf_nums)} interfaces {itf_nums}, classes {classes}, "
          f"endpoints {[hex(e) for e in eps]}, {len(desc)} bytes")


def main():
    elf, debug = sys.argv[1], "--debug" in sys.argv
    HID, CDC, CDC_DATA, MSC = 3, 2, 10, 8
    normal = [HID, HID, HID] + ([CDC, CDC_DATA] if debug else [])
    config = normal + [MSC]
    check("normal", symbol_bytes(elf, "desc_configuration"), len(normal), normal)
    check("config", symbol_bytes(elf, "desc_configuration_config"), len(config), config)


if __name__ == "__main__":
    main()
