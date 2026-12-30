from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
import re

import pefile


def verify(path, expected_version):
    with pefile.PE(str(path)) as image:
        machine = image.FILE_HEADER.Machine
        magic = image.OPTIONAL_HEADER.Magic
        if machine != 0x014C or magic != 0x010B or not image.is_dll():
            raise SystemExit(f"Expected a PE32 x86 DLL, got machine=0x{machine:04x}, magic=0x{magic:04x}")

        export_name = b"GetL4NPluginInstance"
        exports = getattr(image, "DIRECTORY_ENTRY_EXPORT", None)
        symbol = next((s for s in exports.symbols if s.name == export_name), None) if exports else None
        section = image.get_section_by_rva(symbol.address) if symbol else None
        if not symbol or len(exports.symbols) != 1 or symbol.forwarder or not section or not (section.Characteristics & 0x20000000):
            raise SystemExit("Expected a direct executable GetL4NPluginInstance export")
        if expected_version and image.__data__.find(expected_version.encode("ascii") + b"\0") < 0:
            raise SystemExit(f"Expected embedded plugin version {expected_version}")

        for asset in (r"kanouaya_flatline\renderer\kanouaya_flatline_pbr.kmat", r"\kanouaya_flatline.ini"):
            if image.__data__.find((asset + "\0").encode("utf-16le")) < 0:
                raise SystemExit(f"Missing plugin resource path: {asset}")

        imports = {i.dll.decode("ascii").lower()
                   for directory in ("DIRECTORY_ENTRY_IMPORT", "DIRECTORY_ENTRY_DELAY_IMPORT")
                   for i in getattr(image, directory, ())}
        unexpected = sorted(name for name in imports
                            if name not in {"kernel32.dll", "user32.dll", "ucrtbase.dll"}
                            and not re.fullmatch(r"api-ms-win-crt-[a-z0-9-]+-l\d+-\d+-\d+\.dll", name))
        if "kernel32.dll" not in imports or unexpected:
            raise SystemExit(f"Unexpected DLL imports: {', '.join(sorted(imports))}")

        print(f"PE PASS: machine=0x{machine:04x} (x86), PE32 magic=0x{magic:04x}, DLL")
        print(f"Export: {export_name.decode()} (RVA 0x{symbol.address:x})")
        if expected_version:
            print(f"Embedded plugin version: {expected_version}")
        print("Imports: " + ", ".join(sorted(imports)))
        print("SHA-256: " + sha256(path.read_bytes()).hexdigest())


if __name__ == "__main__":
    parser = ArgumentParser()
    parser.add_argument("dll", type=Path)
    parser.add_argument("--version", help="Check the embedded plugin version string")
    args = parser.parse_args()
    verify(args.dll, args.version)
