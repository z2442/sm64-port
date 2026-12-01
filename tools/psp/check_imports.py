#!/usr/bin/env python3
"""Check PSP ELF import ranges before generating a user-mode PRX.

psp-fixup-imports can exit successfully after warning about split library stubs.
Those tables overlap and can fail to load on hardware with 0x8002013C.
"""
import struct
import sys
from pathlib import Path


def check(filename):
    data = Path(filename).read_bytes()
    if data[:6] != b"\x7fELF\x01\x01":
        raise ValueError("expected a 32-bit little-endian ELF")
    header = struct.unpack_from("<16sHHIIIIIHHHHHH", data)
    sections = [
        struct.unpack_from("<10I", data, header[6] + i * header[11])
        for i in range(header[12])
    ]
    names = sections[header[13]]
    strings = data[names[4]:names[4] + names[5]]
    named = {
        strings[s[0]:].split(b"\0", 1)[0].decode(): s for s in sections
    }

    def read_address(address, size):
        for s in sections:
            if s[1] != 8 and s[3] <= address and address + size <= s[3] + s[5]:
                offset = s[4] + address - s[3]
                return data[offset:offset + size]
        raise ValueError(f"unmapped import address 0x{address:08X}")

    stub = named[".lib.stub"]
    ranges = [(named[".sceStub.text"], 8, set()), (named[".rodata.sceNid"], 4, set())]
    offset = stub[4]
    end = offset + stub[5]
    libraries = 0
    while offset < end:
        name, version, flags, words, variables, count, nids, funcs = struct.unpack_from("<IHHBBHII", data, offset)
        if words < 5 or offset + words * 4 > end:
            raise ValueError("invalid library import descriptor size")
        library = read_address(name, 1)
        pos = name + 1
        while library[-1] != 0:
            library += read_address(pos, 1)
            pos += 1
        library = library[:-1].decode()
        if variables:
            raise ValueError(f"{library}: variable imports are not supported by this checker")
        if not flags & 8 and (library.endswith("_driver") or library.endswith("ForKernel")):
            raise ValueError(f"{library}: required kernel library in a user-mode module")
        for address, (section, stride, used) in zip((funcs, nids), ranges):
            if (address - section[3]) % stride or address < section[3] or address + count * stride > section[3] + section[5]:
                raise ValueError(f"{library}: import range outside its section")
            slots = set(range(address, address + count * stride, stride))
            if used & slots:
                raise ValueError(f"{library}: overlapping imports (split library stubs)")
            used.update(slots)
        libraries += 1
        offset += words * 4
    for section, stride, used in ranges:
        if len(used) * stride != section[5]:
            raise ValueError("import tables do not cover all stubs and NIDs")
    print(f"{filename}: {libraries} import libraries checked")


def main():
    if len(sys.argv) < 2:
        sys.exit("usage: check_imports.py USER_MODULE.ELF [...]")
    for filename in sys.argv[1:]:
        try:
            check(filename)
        except (OSError, ValueError, KeyError, IndexError, struct.error) as error:
            sys.exit(f"{filename}: {error}")


if __name__ == "__main__":
    main()
