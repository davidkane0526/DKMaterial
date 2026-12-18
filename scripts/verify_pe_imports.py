"""PE import dependency gate for DKMaterial binaries (DLL / EXE).

Verifies that x64 binaries link only standard Windows OS components
without Windows App SDK, MFC, Qt, or external C++ runtime DLLs.
"""
import pathlib
import struct
import sys


FORBIDDEN_PREFIXES = (
    "microsoft.windowsappruntime",
    "microsoft.ui.composition",
    "microsoft.windowsappsdk",
    "mfc",
    "mfcm",
    "qt5",
    "qt6",
    "pyside",
    "vcruntime",
    "msvcp",
    "ucrtbase",
)


def list_pe_imports(path: str) -> list[str]:
    data = pathlib.Path(path).read_bytes()

    def u16(pos: int) -> int:
        return struct.unpack_from("<H", data, pos)[0]

    def u32(pos: int) -> int:
        return struct.unpack_from("<I", data, pos)[0]

    def u64(pos: int) -> int:
        return struct.unpack_from("<Q", data, pos)[0]

    if data[:2] != b"MZ":
        raise ValueError("Not a PE file")
    pe = u32(0x3C)
    if data[pe : pe + 4] != b"PE\0\0" or u16(pe + 4) != 0x8664:
        raise ValueError("Expected x64 PE")
    nsec, optsize = u16(pe + 6), u16(pe + 20)
    opt = pe + 24
    if u16(opt) != 0x20B:
        raise ValueError("Not PE32+")
    imagebase = u64(opt + 24)
    dirs = u32(opt + 108)
    if dirs < 14 or optsize < 112 + 14 * 8:
        raise ValueError("Truncated PE directories")
    sec = opt + optsize
    sections = [(u32(sec + i * 40 + 12), u32(sec + i * 40 + 16), u32(sec + i * 40 + 20)) for i in range(nsec)]

    def offset(rva: int, count: int = 1) -> int:
        for start, size, raw in sections:
            if start <= rva and rva - start + count <= size and raw + rva - start + count <= len(data):
                return raw + rva - start
        raise ValueError(f"Unmapped PE RVA {rva:#x}")

    def read_name(rva: int) -> str:
        pos = offset(rva)
        end = data.find(b"\0", pos, min(pos + 260, len(data)))
        if end < 0:
            raise ValueError("Unterminated DLL name")
        return data[pos:end].decode("ascii").lower()

    result: set[str] = set()
    for entry, stride, field in ((1, 20, 12), (13, 32, 4)):
        rva, size = struct.unpack_from("<II", data, opt + 112 + entry * 8)
        if not rva and not size:
            continue
        if not rva or size < stride or size > 1_000_000:
            raise ValueError("Invalid import directory")
        terminated = False
        for i in range(0, size - stride + 1, stride):
            at = offset(rva + i, stride)
            record = data[at : at + stride]
            if not any(record):
                terminated = True
                break
            dll = u32(at + field)
            if entry == 13 and not (u32(at) & 1):
                dll -= imagebase
            result.add(read_name(dll))
        if not terminated:
            raise ValueError("Unterminated import descriptor table")
    if not result:
        raise ValueError("Empty PE import set")
    return sorted(result)


def main() -> int:
    if len(sys.argv) < 2:
        print("Usage: verify_pe_imports.py <pe-path> [--allow-dynamic-crt]", file=sys.stderr)
        return 2
    pe_path = sys.argv[1]
    allow_dynamic_crt = "--allow-dynamic-crt" in sys.argv[2:]
    names = list_pe_imports(pe_path)
    print(f"PE imports ({pe_path}): {', '.join(names)}")
    prefixes = FORBIDDEN_PREFIXES[:-3] if allow_dynamic_crt else FORBIDDEN_PREFIXES
    forbidden = [n for n in names if n.startswith(prefixes)]
    if forbidden:
        print(f"ERROR: Forbidden external/SDK imports found: {', '.join(forbidden)}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
