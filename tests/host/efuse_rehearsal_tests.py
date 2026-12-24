"""Host tests for tools/efuse_rehearsal.py (A11 step 4): the virtual-eFuse check and the update sender."""

from __future__ import annotations

import base64
import contextlib
import hashlib
import io
import json
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import efuse_rehearsal as tool  # noqa: E402

GOOD_SYMBOLS = (*tool.VIRTUAL_SYMBOLS, *tool.ROM_BURN_FUNCTIONS, "app_main")
ROM_AT = {name: 0x40001E9C + 24 * number for number, name in enumerate(tool.ROM_BURN_FUNCTIONS)}
TEXT_AT, DESC_AT = 0x42000000, 0x3C000020
SETTINGS = "\n".join(f"{name}=y" for name in tool.REQUIRED_SETTINGS) + "\n"


def make_elf(symbols, sections) -> bytes:
    """A minimal 32-bit ELF: loaded sections, a symbol table and its strings."""
    names, strings = b"\0", b"\0"
    entries = [struct.pack("<IIIBBH", 0, 0, 0, 0, 0, 0)]
    for symbol in symbols:
        section = 0xFFF1 if symbol in ROM_AT else 1  # SHN_ABS for the ROM's functions
        entries.append(struct.pack("<IIIBBH", len(strings), ROM_AT.get(symbol, TEXT_AT), 4, 0x12, 0, section))
        strings += symbol.encode() + b"\0"
    bodies = [(name, 1, 2, address, data, 0) for name, address, data in sections]
    bodies += [(".symtab", 2, 0, 0, b"".join(entries), len(sections) + 2), (".strtab", 3, 0, 0, strings, 0)]
    heads, blob = [struct.pack("<10I", *([0] * 10))], b""
    for name, kind, flags, address, data, link in bodies:
        heads.append(struct.pack("<10I", len(names), kind, flags, address, 52 + len(blob), len(data), link, 0, 4, 0))
        names += name.encode() + b"\0"
        blob += data
    heads.append(struct.pack("<10I", len(names), 3, 0, 0, 52 + len(blob), len(names) + 10, 0, 0, 1, 0))
    names += b".shstrtab\0"
    blob += names
    header = b"\x7fELF\x01\x01\x01" + bytes(9) + struct.pack(
        "<HHIIIIIHHHHHH", 2, 94, 1, TEXT_AT, 0, 52 + len(blob), 0, 52, 0, 0, 40, len(heads), len(heads) - 1)
    return header + blob + b"".join(heads)


def make_image(elf: bytes, sections) -> bytes:
    out = b"\xe9" + bytes([len(sections)]) + bytes(22)
    for name, address, data in sections:
        if name == ".flash.appdesc":
            data = data[:144] + hashlib.sha256(elf).digest() + data[176:]
        out += struct.pack("<II", address, len(data)) + data
    return out


def descriptor(generation: int = 1) -> bytes:
    return bytes(256) + struct.pack("<4sBBHII", b"LUGN", 1, 2, 0, generation, 0)


def make_pair(symbols=GOOD_SYMBOLS, text: bytes = tool.VIRTUAL_TEXT) -> tuple[bytes, bytes]:
    sections = [(".flash.appdesc", DESC_AT, descriptor()), (".flash.text", TEXT_AT, text + bytes(40))]
    elf = make_elf(symbols, sections)
    return elf, make_image(elf, sections)


def make_table(offset: int = 0x13000) -> bytes:
    rows = [(1, 0, 0x9000, 0x2000), (1, 5, offset, 0x2000), (1, 2, 0xD000, 0x3000)]
    return b"".join(struct.pack("<HBBII", 0x50AA, *row) + bytes(20) for row in rows).ljust(0xC00, b"\xff")


class Board:
    """The board side of LUUP1, with log lines in between."""

    def __init__(self, bad_checksums: int = 0, refuse: str = "") -> None:
        self.lines, self.answers = [], []
        self.image, self.bad_checksums, self.refuse = b"", bad_checksums, refuse

    def write(self, data: bytes) -> None:
        line = data.decode().rstrip("\n")
        self.lines.append(line)
        verb, *rest = line.split()[1:]
        answer = f"LUUP1 OK {verb} 0"
        if verb == self.refuse:
            answer = f"LUUP1 ERR {verb} not-newer"
        elif verb == "DATA":
            if self.bad_checksums:
                self.bad_checksums -= 1
                answer = "LUUP1 ERR DATA checksum"
            else:
                part = base64.b64decode(rest[1])
                assert int(rest[0]) == len(self.image) and int(rest[2], 16) == zlib.crc32(part)
                self.image += part
        self.answers += [b"I (1) heartbeat\n", answer.encode() + b"\n"]

    def readline(self) -> bytes:
        return self.answers.pop(0) if self.answers else b""


class CheckTests(unittest.TestCase):
    def refused(self, words: str, call, *arguments) -> None:
        with self.assertRaisesRegex(tool.Refused, words):
            call(*arguments)

    def test_virtual_image_passes(self) -> None:
        tool.check_image("app", *make_pair())

    def test_an_image_that_can_burn_is_refused(self) -> None:
        self.refused("can burn real eFuses", tool.check_image, "app",
                     *make_pair((*GOOD_SYMBOLS, tool.BURN_FUNCTION)))
        padded = tool.VIRTUAL_TEXT.ljust(48, b"\0")
        for name, address in ROM_AT.items():
            word = struct.pack("<I", address)
            self.refused(f"uses {name} in the ROM", tool.check_image, "app", *make_pair(text=padded + word))
            tool.check_image("app", *make_pair(text=padded + b"\0" + word))  # not a word the program could load
            self.refused("has no address", tool.check_image, "app",
                         *make_pair([symbol for symbol in GOOD_SYMBOLS if symbol != name]))

    def test_missing_virtual_code_or_text_is_refused(self) -> None:
        self.refused("not linked in", tool.check_image, "app", *make_pair(("app_main", *tool.ROM_BURN_FUNCTIONS)))
        self.refused("message is not in", tool.check_image, "app", *make_pair(text=b"plain"))

    def test_an_image_from_another_elf_is_refused(self) -> None:
        elf, image = make_pair()
        other, _ = make_pair((*GOOD_SYMBOLS, "other"))
        self.refused("not made from its ELF", tool.check_image, "app", other, image)
        changed = bytearray(image)
        changed[-1] ^= 1
        self.refused("not made from its ELF", tool.check_image, "app", elf, bytes(changed))
        self.refused("cut short", tool.check_image, "app", elf, image[:-1])

    def test_a_section_split_over_two_segments(self) -> None:
        elf, image = make_pair()
        (start, first), (text_at, text) = tool.read_segments(image)
        for changed in (text, text[:-1] + b"x"):
            cut = len(text) - 16
            split = ((start, first), (text_at, changed[:cut]), (text_at + cut, changed[cut:]))
            whole = b"\xe9\x03" + bytes(22) + b"".join(
                struct.pack("<II", address, len(data)) + data for address, data in split)
            if changed == text:
                tool.check_image("app", elf, whole)
            else:
                self.refused("not made from its ELF", tool.check_image, "app", elf, whole)

    def test_a_signature_after_the_image_changes_nothing(self) -> None:
        elf, image = make_pair()
        tool.check_image("app", elf, image + b"\xe7" * 4096)

    def test_each_setting_is_required(self) -> None:
        tool.check_settings(SETTINGS)
        for name in tool.REQUIRED_SETTINGS:
            self.refused(name, tool.check_settings, SETTINGS.replace(f"{name}=y\n", f"# {name} is not set\n"))

    def test_partition_table(self) -> None:
        tool.check_partitions(make_table())
        self.refused("efuse_em", tool.check_partitions, make_table(0xB000))
        self.refused("efuse_em", tool.check_partitions, b"\xff" * 0xC00)

    def test_generation(self) -> None:
        elf, image = make_pair()
        self.assertEqual(tool.generation_of(image), (2, 1))
        self.refused("descriptor", tool.generation_of, bytes(400))

    def test_keys_and_packs_stay_outside_the_repository(self) -> None:
        self.refused("inside the repository", tool.outside_repository, ROOT / "build" / "key.pem")
        self.refused("inside the repository", tool.outside_repository, ROOT)


class FlashTests(unittest.TestCase):
    OPEN = {"SECURE_BOOT_EN": False, "SPI_BOOT_CRYPT_CNT": "Disable"}

    def make_pack(self, folder: Path, settings: str = SETTINGS) -> None:
        elf, image = make_pair()
        files = {"sdkconfig": settings.encode(), "bootloader.elf": elf, "bootloader.bin": image,
                 "partition-table.bin": make_table(), "app.elf": elf, "app.bin": image}
        for name, data in files.items():
            (folder / name).write_bytes(data)
        (folder / "manifest.json").write_text(json.dumps(
            {"board": 2, "generation": 1,
             "sha256": {name: hashlib.sha256(data).hexdigest() for name, data in files.items()}}), encoding="utf-8")

    def flash(self, settings: str = SETTINGS, change: str = "") -> tuple[int, str]:
        out = io.StringIO()
        with tempfile.TemporaryDirectory() as name:
            pack = Path(name)
            self.make_pack(pack, settings)
            if change:
                (pack / change).write_bytes((pack / change).read_bytes() + b"x")
            with mock.patch.object(tool.subprocess, "run") as run, \
                    contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
                code = tool.main(["flash", "--pack", str(pack), "--port", "COM0"])
            run.assert_not_called()
        return code, out.getvalue()

    def test_the_line_checks_again_before_it_writes(self) -> None:
        code, text = self.flash()
        self.assertEqual(code, 0)
        steps = text.splitlines()[-1].split(" && ")
        self.assertEqual(len(steps), 3)
        self.assertIn(" check --pack ", steps[0])
        self.assertTrue(steps[1].endswith(" erase-flash"))
        for part in (" write-flash ", " 0x0 ", " 0x10000 ", " 0x20000 "):
            self.assertIn(part, steps[2])

    def test_refuses_without_either_virtual_option(self) -> None:
        for name in ("CONFIG_EFUSE_VIRTUAL", "CONFIG_EFUSE_VIRTUAL_KEEP_IN_FLASH"):
            code, text = self.flash(settings=SETTINGS.replace(f"{name}=y\n", ""))
            self.assertEqual(code, 1)
            self.assertIn(name, text)
            self.assertNotIn("esptool", text)

    def test_refuses_a_changed_file(self) -> None:
        for change in ("app.bin", "bootloader.bin"):
            code, text = self.flash(change=change)
            self.assertEqual(code, 1)
            self.assertNotIn("esptool", text)

    def test_real_efuse_files(self) -> None:
        with tempfile.TemporaryDirectory() as name, contextlib.redirect_stdout(io.StringIO()):
            def save(label: str, values: dict) -> Path:
                path = Path(name) / label
                fields = {field: {"value": value} for field, value in values.items()}
                path.write_text("espefuse banner\n" + json.dumps(fields), encoding="utf-8")
                return path
            before = save("before", self.OPEN)
            tool.check_efuses(before, None)
            tool.check_efuses(save("same", self.OPEN), before)
            for closed in ({"SECURE_BOOT_EN": True, "SPI_BOOT_CRYPT_CNT": "Disable"},
                           {"SECURE_BOOT_EN": False, "SPI_BOOT_CRYPT_CNT": "Enable"}, {"other": 0}):
                with self.assertRaisesRegex(tool.Refused, "open board"):
                    tool.check_efuses(save("closed", closed), None)
            with self.assertRaisesRegex(tool.Refused, "CHANGED: KEY_PURPOSE_5"):
                tool.check_efuses(save("after", {**self.OPEN, "KEY_PURPOSE_5": "HMAC_UP"}), before)


class UpdateTests(unittest.TestCase):
    IMAGE = bytes(range(256)) * 3 + b"end"

    def test_the_whole_image_arrives(self) -> None:
        board = Board(bad_checksums=2)
        tool.send_update(board, self.IMAGE, 7, progress=lambda _: None)
        self.assertEqual(board.image, self.IMAGE)
        self.assertEqual(board.lines[0],
                         f"LUUP1 BEGIN {len(self.IMAGE)} {hashlib.sha256(self.IMAGE).hexdigest()} 7")
        self.assertEqual(board.lines[-1], "LUUP1 END")
        self.assertLessEqual(max(map(len, board.lines)), 320)

    def test_a_refusal_stops_the_update(self) -> None:
        for verb, sent in (("BEGIN", 1), ("DATA", 2)):
            board = Board(refuse=verb)
            with self.assertRaisesRegex(tool.Refused, "not-newer"):
                tool.send_update(board, self.IMAGE, 1, progress=lambda _: None)
            self.assertEqual(len(board.lines), sent)

    def test_repeated_checksum_errors_stop_the_update(self) -> None:
        with self.assertRaisesRegex(tool.Refused, "checksum"):
            tool.send_update(Board(bad_checksums=3), self.IMAGE, 1, progress=lambda _: None)


if __name__ == "__main__":
    unittest.main()
