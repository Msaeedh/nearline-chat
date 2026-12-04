#!/usr/bin/env python3
"""Check or normalize the file layout of loadable ARM64 APK libraries.

Some upstream Android libraries were rewritten after linking and now have
noncongruent PT_LOAD offsets. Android maps them by page; it cannot reconstruct
the intended bytes from such an offset. This narrowly scoped fix inserts file
padding, leaving virtual addresses, code, ELF flags and sizes unchanged.
"""
import argparse
from pathlib import Path
import re
import struct
import zipfile

HEADER = struct.Struct("<16sHHIQQQIHHHHHH")
PROGRAM = struct.Struct("<IIQQQQQQ")
SECTION = struct.Struct("<IIQQQQIIQQ")
KNOWN_REWRITTEN = {"libavformat.so", "libcrypto_3.so", "libssl_3.so"}
APK_LIBRARY = re.compile(r"lib/arm64-v8a/(lib[^/]+\.so)\Z")
V1_SIGNATURE = re.compile(r"META-INF/(MANIFEST\.MF|[^/]+\.(SF|RSA|DSA|EC))\Z", re.I)


def align(raw, *, repair):
    if len(raw) < HEADER.size:
        raise ValueError("short ELF file")
    h = list(HEADER.unpack_from(raw))
    if h[0][:7] != b"\x7fELF\x02\x01\x01" or h[1:3] != [3, 183]:
        raise ValueError("expected an AArch64 shared object")
    phoff, shoff = h[5:7]
    phsize, phnum, shsize, shnum = h[9:13]
    if (phsize, shsize) != (PROGRAM.size, SECTION.size) or not phnum or not shnum:
        raise ValueError("unsupported ELF table layout")
    if min(phoff, shoff) < HEADER.size or max(phoff + phsize * phnum, shoff + shsize * shnum) > len(raw):
        raise ValueError("ELF tables extend outside file")
    programs = [list(PROGRAM.unpack_from(raw, phoff + i * phsize)) for i in range(phnum)]
    sections = [list(SECTION.unpack_from(raw, shoff + i * shsize)) for i in range(shnum)]
    # Android's loader independently validates the section table and the .dynamic mapping.
    if phoff % 8 or (shoff % 8 and not repair):
        raise ValueError("misaligned ELF header table")
    dyn_programs = [(p[2], p[5]) for p in programs if p[0] == 2]
    dyn_sections = [(x[4], x[5]) for x in sections if x[1] == 6]
    if len(dyn_programs) != 1 or dyn_programs != dyn_sections:
        raise ValueError("the dynamic section and program header disagree")
    dyn_off, dyn_size = dyn_programs[0]
    if dyn_off % 8 or dyn_off + dyn_size > len(raw):
        raise ValueError("unaligned or truncated dynamic section")
    loads = sorted((p for p in programs if p[0] == 1 and p[5]), key=lambda p: p[2])
    if not loads:
        raise ValueError("missing loadable ELF segments")
    cuts = {}
    shift = 0
    for p in loads:
        _, _, off, address, _, size, memsize, alignment = p
        modulus = max(4096, alignment)
        if modulus & (modulus - 1) or modulus > 65536 or size > memsize or off + size > len(raw):
            raise ValueError("invalid or unsupported loadable segment")
        add = (address - off - shift) % modulus
        if not add:
            continue
        if not repair:
            raise ValueError(f"PT_LOAD file offset {off:#x} is not congruent to virtual address {address:#x}")
        if (off in cuts or off < phoff + phsize * phnum or shoff < off < shoff + shsize * shnum
                or any(x[5] and x[2] < off < x[2] + x[5] for x in programs)
                or any(x[1] not in (0, 8) and x[5] and x[4] < off < x[4] + x[5] for x in sections)):
            raise ValueError("repair would split an existing ELF region")
        cuts[off] = add
        shift += add
    if not cuts and not shoff % 8:
        return raw
    def moved(offset):
        return offset + sum(add for cut, add in cuts.items() if cut <= offset)
    new = bytearray()
    last = 0
    for cut, add in cuts.items():
        new.extend(raw[last:cut])
        new.extend(bytes(add))
        last = cut
    new.extend(raw[last:])
    h[6] = moved(shoff)
    if h[6] % 8:
        # Keep the trailing metadata outside every loadable segment. Bionic requires
        # e_shoff to be aligned to alignof(Elf64_Shdr), even if offsets and sizes fit.
        new.extend(bytes((-len(new)) % 8))
        h[6] = len(new)
        new.extend(bytes(shsize * shnum))
    HEADER.pack_into(new, 0, *h)
    for i, p in enumerate(programs):
        if p[5]:
            p[2] = moved(p[2])
        PROGRAM.pack_into(new, phoff + i * phsize, *p)
    for i, s in enumerate(sections):
        if s[1] not in (0, 8) and s[5]:
            s[4] = moved(s[4])
        SECTION.pack_into(new, h[6] + i * shsize, *s)
    result = bytes(new)
    align(result, repair=False)
    return result


def process(source, output=None):
    if output and source.resolve() == output.resolve():
        raise ValueError("input and output APKs must differ")
    with zipfile.ZipFile(source) as apk:
        entries = apk.infolist()
        if len(entries) != len({i.filename for i in entries}):
            raise ValueError("duplicate APK entries")
        changed = {}
        for item in entries:
            match = APK_LIBRARY.fullmatch(item.filename)
            if not match:
                continue
            raw = apk.read(item)
            try:
                fixed = align(raw, repair=bool(output and match[1] in KNOWN_REWRITTEN))
            except ValueError as exc:
                raise ValueError(f"{item.filename}: {exc}") from exc
            if fixed is not raw:
                changed[item.filename] = fixed
        if not any(APK_LIBRARY.fullmatch(i.filename) for i in entries):
            raise ValueError("APK contains no ARM64 libraries")
        if output:
            with zipfile.ZipFile(output, "w") as new:
                for item in entries:
                    if V1_SIGNATURE.fullmatch(item.filename):
                        continue
                    data = changed.get(item.filename)
                    if data is None:
                        data = apk.read(item)
                    item.extra = b""
                    new.writestr(item, data)
            for name in sorted(changed):
                print("Corrected ELF file alignment:", name)
            print("Repacked APK is intentionally unsigned; align the ZIP and sign separately as needed.")
        else:
            print("ARM64 ELF loadable segments are correctly aligned.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path)
    parser.add_argument("--normalize", type=Path, metavar="OUTPUT")
    args = parser.parse_args()
    try:
        process(args.input, args.normalize)
    except (OSError, ValueError, zipfile.BadZipFile) as exc:
        parser.exit(1, f"APK alignment check failed: {exc}\n")
