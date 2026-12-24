#!/usr/bin/env python3
"""A11 step 4: check, sign, flash and update the virtual-eFuse rehearsal image.

The guide and the bench table are in docs/firmware/EFUSE_REHEARSAL.md. Every
command that handles an image runs the same check first: an image that could
burn a real eFuse is refused. `keygen` and `pack` call espsecure and `update`
needs pyserial, both from the ESP-IDF environment. Only `update` opens a port:
like any board write, it needs my approval for that device session.
"""

from __future__ import annotations

import argparse
import base64
import hashlib
import json
import shutil
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[1]
APP_NAME = "opentrail_heltec_v4_bench"
BUILD_FILES = {
    "sdkconfig": "sdkconfig",
    "bootloader.elf": "bootloader/bootloader.elf",
    "bootloader.bin": "bootloader/bootloader.bin",
    "partition-table.bin": "partition_table/partition-table.bin",
    "app.elf": f"{APP_NAME}.elf",
    "app.bin": f"{APP_NAME}.bin",
}
BOOTLOADER_OFFSET, TABLE_OFFSET, APP_OFFSET = 0x0, 0x10000, 0x20000
REQUIRED_SETTINGS = (
    "CONFIG_EFUSE_VIRTUAL",
    "CONFIG_EFUSE_VIRTUAL_KEEP_IN_FLASH",
    "CONFIG_SECURE_BOOT_V2_ENABLED",
    "CONFIG_SECURE_FLASH_ENC_ENABLED",
    "CONFIG_SECURE_FLASH_ENCRYPTION_MODE_DEVELOPMENT",
    "CONFIG_NVS_SEC_KEY_PROTECT_USING_HMAC",
)
# In ESP-IDF 6.0.2 every eFuse burn goes through efuse_hal_program(). With
# CONFIG_EFUSE_VIRTUAL the call is compiled out, so the linked image has no such
# function. The chip's ROM has its own burn functions. The linker lists all ROM
# functions in every program, so for those the check looks for their address:
# the ROM is out of reach of a direct call, so a caller must hold the address.
BURN_FUNCTION = "efuse_hal_program"
ROM_BURN_FUNCTIONS = ("ets_efuse_program", "ets_efuse_write_key")
VIRTUAL_SYMBOLS = ("esp_efuse_init_virtual_mode_in_flash", "esp_efuse_utility_write_efuses_to_flash")
VIRTUAL_TEXT = b"[Virtual] try loading efuses from flash"
ELF_HASH_OFFSET = 0xB0  # app_elf_sha256 in the image: 32-byte headers + 144


class Refused(Exception):
    """The image or the request fails a check; nothing was written."""


# --- Image check -----------------------------------------------------------

def read_elf(data: bytes) -> tuple[dict[str, int], list[tuple[str, int, bytes]]]:
    """Defined symbols with their addresses, and (name, address, bytes) of each loaded section."""
    if data[:6] != b"\x7fELF\x01\x01":
        raise Refused("not a 32-bit little-endian ELF file")
    table, = struct.unpack_from("<I", data, 32)
    entry, count, names_index = struct.unpack_from("<HHH", data, 46)
    heads = [struct.unpack_from("<10I", data, table + i * entry) for i in range(count)]

    def text(strings: bytes, at: int) -> str:
        return strings[at:strings.index(b"\0", at)].decode("ascii", "replace")

    def body(head: tuple[int, ...]) -> bytes:
        return data[head[4]:head[4] + head[5]]

    section_names = body(heads[names_index])
    symbols: dict[str, int] = {}
    sections = []
    for head in heads:
        kind, flags = head[1], head[2]
        if kind == 2:  # SHT_SYMTAB
            strings = body(heads[head[6]])
            raw = body(head)
            for at in range(0, len(raw), 16):
                name, value, _size, _info, _other, section = struct.unpack_from("<IIIBBH", raw, at)
                if name and section != 0:
                    symbols[text(strings, name)] = value
        elif kind != 8 and flags & 2 and head[5]:  # loaded, not SHT_NOBITS
            sections.append((text(section_names, head[0]), head[3], body(head)))
    if not symbols or not sections:
        raise Refused("the ELF file has no symbols or no loaded sections")
    return symbols, sections


def read_segments(image: bytes) -> list[tuple[int, bytes]]:
    if len(image) < 24 or image[0] != 0xE9:
        raise Refused("not an ESP image")
    at, segments = 24, []
    for _ in range(image[1]):
        address, size = struct.unpack_from("<II", image, at)
        at += 8
        if at + size > len(image):
            raise Refused("the ESP image is cut short")
        segments.append((address, image[at:at + size]))
        at += size
    return segments


def loaded_bytes(segments: list[tuple[int, bytes]], address: int, size: int) -> bytes:
    """What the image puts at an address; one section may be split over adjacent segments."""
    out = b""
    while len(out) < size:
        at = address + len(out)
        part = next((data[at - start:at - start + size - len(out)] for start, data in segments
                     if start <= at < start + len(data)), b"")
        if not part:
            break
        out += part
    return out


def holds_address(sections: list[tuple[str, int, bytes]], address: int) -> bool:
    """Whether any loaded word-aligned value is this address."""
    wanted = struct.pack("<I", address)
    for _name, start, data in sections:
        at = data.find(wanted)
        while at >= 0:
            if (start + at) % 4 == 0:
                return True
            at = data.find(wanted, at + 1)
    return False


def check_image(label: str, elf: bytes, image: bytes) -> None:
    """Prove from the linked program that `image` uses virtual eFuses only."""
    symbols, sections = read_elf(elf)
    if BURN_FUNCTION in symbols:
        raise Refused(f"{label}: can burn real eFuses ({BURN_FUNCTION} is linked in)")
    unknown = [name for name in ROM_BURN_FUNCTIONS if name not in symbols]
    if unknown:
        raise Refused(f"{label}: cannot check for the ROM's burn functions ({', '.join(unknown)} has no address)")
    burns = [name for name in ROM_BURN_FUNCTIONS if holds_address(sections, symbols[name])]
    if burns:
        raise Refused(f"{label}: can burn real eFuses (uses {', '.join(burns)} in the ROM)")
    missing = [name for name in VIRTUAL_SYMBOLS if name not in symbols]
    if missing:
        raise Refused(f"{label}: virtual eFuses kept in flash are not linked in ({', '.join(missing)})")
    if VIRTUAL_TEXT not in image:
        raise Refused(f"{label}: the virtual eFuse message is not in the image")
    # The binary must be this ELF file, or the symbols above prove nothing.
    segments = read_segments(image)
    elf_hash = hashlib.sha256(elf).digest()
    for name, address, wanted in sections:
        if name == ".flash.appdesc":
            wanted = wanted[:ELF_HASH_OFFSET - 32] + elf_hash + wanted[ELF_HASH_OFFSET:]
        if loaded_bytes(segments, address, len(wanted)) != wanted:
            raise Refused(f"{label}: the image was not made from its ELF file (section {name} differs)")


def check_settings(text: str) -> None:
    lines = set(text.splitlines())
    missing = [name for name in REQUIRED_SETTINGS if f"{name}=y" not in lines]
    if missing:
        raise Refused(f"sdkconfig: missing {', '.join(missing)}")


def check_partitions(table: bytes) -> None:
    rows = []
    for at in range(0, len(table) - 31, 32):
        magic, kind, subtype, offset, size = struct.unpack_from("<HBBII", table, at)
        if magic != 0x50AA:
            break
        rows.append((kind, subtype, offset, size))
    if [row for row in rows if row[:2] == (1, 5)] != [(1, 5, 0x13000, 0x2000)]:
        raise Refused("partition table: needs one efuse_em partition at 0x13000, 0x2000 bytes")


def check_folder(folder: Path, names: dict[str, str]) -> dict[str, bytes]:
    files = {}
    for name, relative in names.items():
        path = folder / relative
        if not path.is_file():
            raise Refused(f"missing file: {path}")
        files[name] = path.read_bytes()
    check_settings(files["sdkconfig"].decode("utf-8"))
    check_partitions(files["partition-table.bin"])
    check_image("bootloader", files["bootloader.elf"], files["bootloader.bin"])
    check_image("app", files["app.elf"], files["app.bin"])
    return files


def generation_of(image: bytes) -> tuple[int, int]:
    """(board, release generation) from the image's descriptor at offset 288."""
    magic, version, board, _zero, generation = struct.unpack_from("<4sBBHI", image, 288)
    if magic != b"LUGN" or version != 1 or generation < 1:
        raise Refused("app: no release generation descriptor")
    return board, generation


# --- Signing ---------------------------------------------------------------

def outside_repository(path: Path) -> Path:
    path = path.resolve()
    if path == REPOSITORY or REPOSITORY in path.parents:
        raise Refused(f"{path} is inside the repository; keep test keys and signed images outside it")
    return path


def run(*command: str) -> None:
    print("+", " ".join(command), flush=True)
    subprocess.run([sys.executable, "-m", *command], check=True)


def make_key(path: Path) -> None:
    path = outside_repository(path)
    if path.exists():
        raise Refused(f"{path} exists already")
    path.parent.mkdir(parents=True, exist_ok=True)
    run("espsecure", "generate-signing-key", "--version", "2", "--scheme", "rsa3072", str(path))


def make_pack(build: Path, key: Path, pack: Path) -> None:
    key, pack = outside_repository(key), outside_repository(pack)
    files = check_folder(build, BUILD_FILES)
    if pack.exists():
        raise Refused(f"{pack} exists already")
    pack.mkdir(parents=True)
    for name, data in files.items():
        (pack / name).write_bytes(data)
    for name in ("bootloader.bin", "app.bin"):
        unsigned = pack / f"unsigned-{name}"
        (pack / name).replace(unsigned)
        run("espsecure", "sign-data", "--version", "2", "--keyfile", str(key), "--output", str(pack / name), str(unsigned))
        run("espsecure", "verify-signature", "--version", "2", "--keyfile", str(key), str(pack / name))
        unsigned.unlink()
    if (pack / "bootloader.bin").stat().st_size > TABLE_OFFSET - BOOTLOADER_OFFSET:
        shutil.rmtree(pack)
        raise Refused("the signed bootloader does not fit before the partition table")
    board, generation = generation_of(files["app.bin"])
    manifest = {"board": board, "generation": generation,
                "sha256": {name: hashlib.sha256((pack / name).read_bytes()).hexdigest() for name in BUILD_FILES}}
    (pack / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    open_pack(pack)
    print(f"PACK OK generation {generation} board {board}: {pack}")


def open_pack(pack: Path) -> tuple[dict[str, bytes], dict]:
    """The pack's files, after the full check on exactly what would be written."""
    files = check_folder(pack, {name: name for name in BUILD_FILES})
    manifest = json.loads((pack / "manifest.json").read_text(encoding="utf-8"))
    for name, data in files.items():
        if hashlib.sha256(data).hexdigest() != manifest["sha256"][name]:
            raise Refused(f"{name} is not the file that was packed")
    return files, manifest


# --- Bench help (no port is opened here) -------------------------------------

def read_efuses(path: Path) -> dict[str, object]:
    """Field values from a file saved with `espefuse summary --format json`."""
    text = path.read_text(encoding="utf-8")
    if "{" not in text:
        raise Refused(f"{path} is not an eFuse summary in JSON format")
    fields = json.loads(text[text.index("{"):])
    return {name: field["value"] for name, field in fields.items()}


def check_efuses(path: Path, same_as: Path | None) -> None:
    efuses = read_efuses(path)
    if efuses.get("SECURE_BOOT_EN") is not False or \
            str(efuses.get("SPI_BOOT_CRYPT_CNT")).lower() not in ("0", "disable"):
        raise Refused("these real eFuses do not show an open board (secure boot off, flash encryption off)")
    if same_as is None:
        print("OPEN BOARD: secure boot and flash encryption are off in the real eFuses")
        return
    before = read_efuses(same_as)
    changed = sorted(name for name in before.keys() | efuses.keys() if before.get(name) != efuses.get(name))
    if changed:
        raise Refused(f"real eFuses CHANGED: {', '.join(changed)}")
    print("REAL EFUSES UNCHANGED")


def flash_command(pack: Path, port: str) -> str:
    """One line for the bench: the check again, then esptool only if it passes.

    This tool never starts esptool itself, so a board write is always a visible
    esptool command that the device rules apply to.
    """
    _files, manifest = open_pack(pack)
    print(f"CHECK OK virtual eFuses only; generation {manifest['generation']}, board {manifest['board']}")
    pack = pack.resolve()
    esptool = f"python -m esptool --chip esp32s3 --port {port} --before no-reset --after no-reset"
    return " && ".join((
        f'python "{Path(__file__).resolve()}" check --pack "{pack}"',
        f"{esptool} erase-flash",
        f"{esptool} write-flash --flash-mode keep --flash-freq keep --flash-size keep "
        f'{BOOTLOADER_OFFSET:#x} "{pack / "bootloader.bin"}" {TABLE_OFFSET:#x} "{pack / "partition-table.bin"}" '
        f'{APP_OFFSET:#x} "{pack / "app.bin"}"'))


# --- Signed USB update (LUUP1) ----------------------------------------------

def update_lines(image: bytes, generation: int):
    """Every LUUP1 command for one update, in order."""
    yield f"LUUP1 BEGIN {len(image)} {hashlib.sha256(image).hexdigest()} {generation}"
    for at in range(0, len(image), 192):
        part = image[at:at + 192]
        yield f"LUUP1 DATA {at} {base64.b64encode(part).decode()} {zlib.crc32(part):08x}"
    yield "LUUP1 END"


def exchange(link, line: str, seconds: float = 20.0) -> str:
    """Send one command and return the board's LUUP1 answer; its log lines are skipped."""
    link.write(line.encode() + b"\n")
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        answer = link.readline().decode("ascii", "replace").strip()
        if answer.startswith(("LUUP1 OK", "LUUP1 ERR")):
            return answer
    raise Refused(f"no answer to {line.split()[1]}")


def send_update(link, image: bytes, generation: int, progress=print) -> str:
    answer = ""
    for number, line in enumerate(update_lines(image, generation)):
        for _attempt in range(3):
            answer = exchange(link, line)
            if answer != "LUUP1 ERR DATA checksum":
                break
        if not answer.startswith("LUUP1 OK"):
            raise Refused(f"the board refused the update: {answer}")
        if number % 500 == 0:
            progress(answer)
    progress(answer)
    return answer


def update(pack: Path, port: str) -> None:
    files, manifest = open_pack(pack)
    import serial  # pyserial, from the ESP-IDF environment

    link = serial.Serial(port=None, baudrate=115200, timeout=0.5)
    link.dtr = link.rts = False  # opening must not reset the board
    link.port = port
    link.open()
    try:
        send_update(link, files["app.bin"], manifest["generation"])
    finally:
        link.close()


def main(arguments: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    one = commands.add_parser("check", help="prove a build or a pack uses virtual eFuses only")
    group = one.add_mutually_exclusive_group(required=True)
    group.add_argument("--build", type=Path)
    group.add_argument("--pack", type=Path)
    one = commands.add_parser("keygen", help="make a throwaway test signing key outside the repository")
    one.add_argument("--key", type=Path, required=True)
    one = commands.add_parser("pack", help="check a build, sign it with the test key and pack it")
    one.add_argument("--build", type=Path, required=True)
    one.add_argument("--key", type=Path, required=True)
    one.add_argument("--out", type=Path, required=True)
    one = commands.add_parser("efuses", help="check saved real eFuses; with --same-as, prove they did not change")
    one.add_argument("--file", type=Path, required=True)
    one.add_argument("--same-as", type=Path)
    one = commands.add_parser("flash", help="check a pack and show the line that writes it (it ERASES the board)")
    one.add_argument("--pack", type=Path, required=True)
    one.add_argument("--port", required=True)
    one = commands.add_parser("update", help="send a pack's app over the signed USB update path")
    one.add_argument("--pack", type=Path, required=True)
    one.add_argument("--port", required=True)
    options = parser.parse_args(arguments)
    try:
        if options.command == "check":
            if options.build:
                check_folder(options.build, BUILD_FILES)
            else:
                open_pack(options.pack)
            print("CHECK OK virtual eFuses only")
        elif options.command == "keygen":
            make_key(options.key)
        elif options.command == "pack":
            make_pack(options.build, options.key, options.out)
        elif options.command == "efuses":
            check_efuses(options.file, options.same_as)
        elif options.command == "flash":
            print(flash_command(options.pack, options.port))
        else:
            update(options.pack, options.port)
    except Refused as reason:
        print(f"REFUSED: {reason}", file=sys.stderr)
        return 1
    except subprocess.CalledProcessError as failure:
        print(f"FAILED: {failure}\n{failure.stderr or ''}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
