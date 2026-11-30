"""Host tests for tools/f7_bench_record.py with synthetic board images only.

The images use the formats the firmware writes:
  ESP-IDF NVS format v2 pages (header, entry-state bitmap, namespace U8 entries,
  BLOB_DATA chunks with a BLOB_IDX), as written by nvs_set_blob;
  ot_pair keys from firmware/targets/heltec_v4_bench/main/pairing_storage_key.hpp;
  OTEC banks from EnrollmentCommitCoordinator::encode, OTPM slots from
  PeerMembershipStore::encode, OTFJ/F5J2 banks from F5RekeyJournal::encode and
  the OTID record checked by EnrollmentIdentityStore::valid
  (firmware/components/security_evaluation/include/opentrail/).
No real device value is used.
"""
from __future__ import annotations

import contextlib
import hashlib
import importlib.util
import io
import re
import struct
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("f7_bench_record", ROOT / "tools/f7_bench_record.py")
tool = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(tool)

PAGE = 4096


def crc(data: bytes) -> int:
    return zlib.crc32(data, 0xFFFFFFFF) & 0xFFFFFFFF


class NvsImage:
    """Minimal ESP-IDF NVS v2 writer: one blob per nvs_set_blob, newest written last."""

    def __init__(self, size: int):
        self.pages = [bytearray(b"\xff" * PAGE) for _ in range(size // PAGE)]
        self.page, self.entry, self.sequence = -1, 126, 0
        self.namespaces: dict[str, int] = {}
        self.written: dict[tuple[int, str], tuple[int, int, int]] = {}

    def _new_page(self):
        self.page += 1
        page = self.pages[self.page]
        header = struct.pack("<II", 0xFFFFFFFE, self.sequence) + b"\xfe" + b"\xff" * 19
        page[0:28] = header
        page[28:32] = struct.pack("<I", crc(header[4:28]))
        self.sequence += 1
        self.entry = 0

    def _set_state(self, page: int, index: int, state: int):
        byte = 32 + index // 4
        shift = (index % 4) * 2
        self.pages[page][byte] = (self.pages[page][byte] & ~(3 << shift)) | (state << shift)

    def _write(self, ns: int, kind: int, chunk: int, key: str, data8: bytes, payload: bytes = b"") -> tuple[int, int, int]:
        span = 1 + (len(payload) + 31) // 32
        if self.entry + span > 126:
            self._new_page()
        entry = bytearray(32)
        entry[0:4] = bytes([ns, kind, span, chunk])
        entry[8:24] = key.encode("ascii").ljust(16, b"\0")
        entry[24:32] = data8
        entry[4:8] = struct.pack("<I", crc(bytes(entry[0:4] + entry[8:32])))
        page, start = self.pages[self.page], 64 + self.entry * 32
        page[start:start + 32] = entry
        page[start + 32:start + 32 + len(payload)] = payload
        for i in range(span):
            self._set_state(self.page, self.entry + i, 2)
        location = (self.page, self.entry, span)
        self.entry += span
        return location

    def blob(self, namespace: str, key: str, value: bytes):
        if self.page < 0:
            self._new_page()
        if namespace not in self.namespaces:
            self.namespaces[namespace] = len(self.namespaces) + 1
            self._write(0, 0x01, 0xFF, namespace, bytes([self.namespaces[namespace]]) + b"\xff" * 7)
        ns = self.namespaces[namespace]
        previous = self.written.get((ns, key))
        start = 0x80 if previous and previous[0] == 0 else 0   # VER_0 / VER_1 alternate
        data = self._write(ns, 0x42, start, key, struct.pack("<HHI", len(value), 0xFFFF, crc(value)), value)
        index = self._write(ns, 0x48, 0xFF, key, struct.pack("<IBBH", len(value), 1, start, 0xFFFF))
        if previous:   # nvs_set_blob erases the replaced chunk and index after the new write
            for page, first, span in previous[1:]:
                for i in range(span):
                    self._set_state(page, first + i, 0)
        self.written[(ns, key)] = (start, data, index)

    def bytes(self) -> bytes:
        return b"".join(bytes(p) for p in self.pages)


def checksum(h: bytes) -> int:
    return zlib.crc32(h[:56]) & 0xFFFFFFFF


def put(value: int, n: int) -> bytes:
    return value.to_bytes(n, "little")


def commit_bank(generation, stage, initiator, responder, group, epoch, marker) -> list[bytes]:
    """EnrollmentCommitCoordinator::encode."""
    h = bytearray(64)
    h[0:4] = b"OTEC"
    h[4], h[5] = 1, stage
    h[8:16] = put(generation, 8)
    body = bytearray(256)
    body[0:32], body[32:64] = initiator, responder
    body[64:72], body[72:76], body[76:84] = put(group, 8), put(epoch, 4), put(5 + generation, 8)
    body[84:116] = hashlib.sha256(b"synthetic evidence").digest()
    body[116:132] = b"\x11" * 16
    h[16:48] = hashlib.sha256(bytes(h[:16]) + bytes(body)).digest()
    h[56:60] = put(checksum(bytes(h)), 4)
    h[60:64] = put(marker, 4)
    return [bytes(h)] + [bytes(body[i * 64:(i + 1) * 64]) for i in range(4)]


def membership_slot(generation, state, marker) -> bytes:
    """PeerMembershipStore::encode."""
    v = bytearray(64)
    v[0:4], v[4], v[5] = b"OTPM", 1, state
    v[8:16] = put(generation, 8)
    v[16:48] = hashlib.sha256(b"synthetic binding").digest()
    v[56:60] = put(checksum(bytes(v)), 4)
    v[60:64] = put(marker, 4)
    return bytes(v)


def f5_bank(sequence, used, committed, allocation) -> bytes:
    """F5RekeyJournal::encode (big-endian fields)."""
    b = bytearray(640)
    b[0:4], b[4], b[5], b[6], b[7] = b"OTFJ", 2, 4, 2, 0
    b[8:16] = sequence.to_bytes(8, "big")
    b[16:24] = allocation.to_bytes(8, "big")
    b[24:28], b[28:32] = used.to_bytes(4, "big"), committed.to_bytes(4, "big")
    b[32:34] = (16).to_bytes(2, "big")
    b[40:56] = b"\x22" * 16
    b[604:636] = hashlib.sha256(bytes(b[:604])).digest()
    b[636:640] = b"F5J2"
    return bytes(b)


def identity_record(seed: bytes) -> bytes:
    """The OTID record EnrollmentIdentityStore::valid accepts."""
    rec = bytearray(b"\xff" * 64)
    rec[0:8] = b"OTID\x01\0\0\0"
    rec[8:40] = seed
    rec[40:56] = hashlib.sha256(bytes(rec[:40])).digest()[:16]
    rec[60:64] = b"DONE"
    return bytes(rec)


SEED_A = bytes(range(1, 33))
SEED_B = bytes(range(101, 133))
GROUP = 0x5A17C0DE12345678
BASE_EPOCH = 7


def otstate(initiator, responder, *, group=GROUP, revision=1, f5=None, seal=True, journal=True) -> bytes:
    image = NvsImage(tool.OTSTATE_BYTES)
    image.blob("ot_other", "g00000000n8d0s0", b"\x00" * 64)   # same key, other namespace: ignored
    if journal:
        # The real sequence: generation 1 stage 1, generation 2 stage 2, generation 3 stage 3.
        g1 = commit_bank(1, 1, initiator, responder, group, BASE_EPOCH, 0x238BCA17)
        for d in range(5):
            image.blob("ot_pair", f"g00000000n8d{d}s0", g1[d])
        current = commit_bank(3, 3, initiator, responder, group, BASE_EPOCH, 0x238BCA17)
        prior = commit_bank(2, 2, initiator, responder, group, BASE_EPOCH, 0x238BCA16)
        for d in range(5):
            image.blob("ot_pair", f"g00000000n8d{d}s0", current[d])   # replaces generation 1
            image.blob("ot_pair", f"g00000000n8d{d}s1", prior[d])
    if revision <= 1:
        image.blob("ot_pair", "g00000000n5d3s0", membership_slot(revision, 1, 0x2381CA17))
    else:
        image.blob("ot_pair", "g00000000n5d3s0", membership_slot(revision - 1, 1, 0x2381CA16))
        image.blob("ot_pair", "g00000000n5d3s1", membership_slot(revision, 1, 0x2381CA17))
    for slot, bank in (f5 or {}).items():
        for d in range(5):
            image.blob("ot_pair", f"f000000000cd{d}s{slot}", bank[d * 64:(d + 1) * 64])
            image.blob("ot_pair", f"f0000000011d{d}s{slot}", bank[320 + d * 64:320 + (d + 1) * 64])
    if seal:
        image.blob("ot_pair", "f0000000017d0s0", b"OTS1")
    return image.bytes()


def nvs(seed: bytes) -> bytes:
    image = NvsImage(tool.NVS_BYTES)
    image.blob("ot_name_v1", "record_v1", b"\x33" * 64)
    image.blob("ot_identity_v1", "record_v1", identity_record(seed))
    return image.bytes()


PUB_A = tool.ed25519_public(SEED_A)
PUB_B = tool.ed25519_public(SEED_B)
RECORD = re.compile(r"meshtrail-(f6|f7)-bench-v1\nlocal=([0-9a-f]{64})\npeer=([0-9a-f]{64})\n"
                    r"group=([0-9a-f]{16})\nepoch=([0-9a-f]{8})\nrevision=([0-9a-f]{16})\n")


def forbidden() -> list[str]:
    """Values the tool must never print."""
    values = [PUB_A.hex(), PUB_B.hex(), SEED_A.hex(), SEED_B.hex(), f"{GROUP:016x}", f"{GROUP:x}", str(GROUP)]
    return values + [v.upper() for v in values]


class Run:
    def __init__(self, test, a_otstate, a_nvs, b_otstate, b_nvs, extra=(), out=None):
        holder = tempfile.TemporaryDirectory()
        test.addCleanup(holder.cleanup)
        self.directory = Path(holder.name)
        paths = {}
        for name, data in (("a-otstate", a_otstate), ("a-nvs", a_nvs), ("b-otstate", b_otstate), ("b-nvs", b_nvs)):
            paths[name] = self.directory / f"{name}.bin"
            paths[name].write_bytes(data)
        self.out = out or self.directory / "private"
        argv = [arg for name, path in paths.items() for arg in (f"--{name}", str(path))]
        argv += ["--out", str(self.out), *extra]
        stdout, stderr = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(stderr):
            self.code = tool.main(argv)
        self.text = stdout.getvalue() + stderr.getvalue()
        for value in forbidden():
            test.assertNotIn(value, self.text)

    def record(self, name):
        return (self.out / f"f7-record-{name}.txt").read_bytes()


def pair(**b_overrides):
    a = dict(a_otstate=otstate(PUB_A, PUB_B), a_nvs=nvs(SEED_A))
    b = dict(b_otstate=otstate(PUB_A, PUB_B), b_nvs=nvs(SEED_B))
    b.update(b_overrides)
    return {**a, **b}


def expected(local, peer, epoch, revision=1) -> bytes:
    return (f"meshtrail-f7-bench-v1\nlocal={local.hex()}\npeer={peer.hex()}\ngroup={GROUP:016x}\n"
            f"epoch={epoch:08x}\nrevision={revision:016x}\n").encode("ascii")


class Ed25519Tests(unittest.TestCase):
    def test_rfc8032_vector(self):
        seed = bytes.fromhex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")
        self.assertEqual(tool.ed25519_public(seed).hex(),
                         "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a")


class NvsTests(unittest.TestCase):
    def test_newest_value_and_namespaces(self):
        image = NvsImage(tool.NVS_BYTES)
        image.blob("one", "k", b"\x01" * 64)
        image.blob("two", "k", b"\x02" * 64)
        image.blob("one", "k", b"\x03" * 64)
        parsed = tool.parse_nvs(image.bytes())
        self.assertEqual(parsed["one"]["k"], b"\x03" * 64)
        self.assertEqual(parsed["two"]["k"], b"\x02" * 64)

    def test_corrupt_entry_ignored(self):
        image = NvsImage(tool.NVS_BYTES)
        image.blob("one", "k", b"\x01" * 64)
        data = bytearray(image.bytes())
        data[64 + 32 + 32 + 5] ^= 0xFF   # chunk payload byte: data CRC fails
        self.assertNotIn("k", tool.parse_nvs(bytes(data)).get("one", {}))


class RecordTests(unittest.TestCase):
    def test_record_bytes_and_baseline_epoch(self):
        run = Run(self, **pair())
        self.assertEqual(run.code, 0, run.text)
        a, b = run.record("A"), run.record("B")
        self.assertEqual(len(a), 227)
        self.assertEqual(a, expected(PUB_A, PUB_B, BASE_EPOCH + 1))
        self.assertEqual(b, expected(PUB_B, PUB_A, BASE_EPOCH + 1))
        fields = RECORD.fullmatch(a.decode("ascii"))
        self.assertIsNotNone(fields)
        self.assertEqual(fields.group(1), "f7")
        self.assertIn("predicted next lease epoch = max(used_A, used_B) + 1 = 8", run.text)
        self.assertIn("board A: member=1 (initiator", run.text)
        self.assertIn("board B: member=2 (responder", run.text)
        self.assertIn("OTS1 seal=OTS1", run.text)
        self.assertIn("sha256 " + hashlib.sha256(a).hexdigest(), run.text)
        self.assertEqual(sorted(p.name for p in run.out.iterdir()), ["f7-record-A.txt", "f7-record-B.txt"])

    def test_epoch_from_journals(self):
        # A: seq 1 in slot 0 (used 9); B: seq 2 in slot 1 is newest (used 10) over seq 1 (used 9).
        f5_a = {0: f5_bank(1, 9, 9, 1)}
        f5_b = {0: f5_bank(1, 9, 9, 1), 1: f5_bank(2, 10, 10, 2)}
        run = Run(self, a_otstate=otstate(PUB_A, PUB_B, f5=f5_a), a_nvs=nvs(SEED_A),
                  b_otstate=otstate(PUB_A, PUB_B, f5=f5_b), b_nvs=nvs(SEED_B))
        self.assertEqual(run.code, 0, run.text)
        self.assertIn("f5 used=9 committed=9 allocation=1 phase=4 kind=2 seq=1 (journal)", run.text)
        self.assertIn("f5 used=10 committed=10 allocation=2 phase=4 kind=2 seq=2 (journal)", run.text)
        self.assertEqual(run.record("A"), expected(PUB_A, PUB_B, 11))

    def test_epoch_override_and_revision(self):
        run = Run(self, a_otstate=otstate(PUB_A, PUB_B, revision=2), a_nvs=nvs(SEED_A),
                  b_otstate=otstate(PUB_A, PUB_B, revision=2), b_nvs=nvs(SEED_B), extra=["--epoch", "0x20"])
        self.assertEqual(run.code, 0, run.text)
        self.assertIn("lease epoch given with --epoch = 32", run.text)
        self.assertEqual(run.record("B"), expected(PUB_B, PUB_A, 32, revision=2))

    def test_full_flash_offsets(self):
        with tempfile.TemporaryDirectory() as directory:
            flash = Path(directory) / "flash.bin"
            image = bytearray(b"\xff" * 0x1000000)
            image[0xD000:0x10000] = nvs(SEED_B)
            image[0xF00000:] = otstate(PUB_A, PUB_B)
            flash.write_bytes(image)
            data = pair()
            paths = {}
            for name in ("a_otstate", "a_nvs"):
                paths[name] = Path(directory) / name
                paths[name].write_bytes(data[name])
            out = Path(directory) / "private"
            with contextlib.redirect_stdout(io.StringIO()):
                code = tool.main(["--a-otstate", str(paths["a_otstate"]), "--a-nvs", str(paths["a_nvs"]),
                                  "--b-otstate", f"{flash}@0xf00000", "--b-nvs", f"{flash}@0xd000",
                                  "--out", str(out)])
            self.assertEqual(code, 0)
            self.assertEqual((out / "f7-record-B.txt").read_bytes(), expected(PUB_B, PUB_A, BASE_EPOCH + 1))


class RefusalTests(unittest.TestCase):
    def refused(self, message, extra=(), **data):
        run = Run(self, **data, extra=extra)
        self.assertEqual(run.code, 2, run.text)
        self.assertIn(message, run.text)
        self.assertFalse(run.out.exists() and any(run.out.iterdir()), "a record was written")
        return run

    def test_mismatched_group(self):
        self.refused("check same group: FAIL", **pair(b_otstate=otstate(PUB_A, PUB_B, group=GROUP + 1)))

    def test_mismatched_revision(self):
        self.refused("check same membership revision: FAIL", **pair(b_otstate=otstate(PUB_A, PUB_B, revision=2)))

    def test_same_identity(self):
        run = self.refused("check different board identities: FAIL", **pair(b_nvs=nvs(SEED_A)))
        self.assertIn("check complementary members: FAIL", run.text)

    def test_identity_not_a_member(self):
        self.refused("board B: board identity is neither pairing member",
                     **pair(b_nvs=nvs(bytes(range(200, 232)))))

    def test_zero_group(self):
        self.refused("check non-zero values: FAIL", **pair(a_otstate=otstate(PUB_A, PUB_B, group=0),
                                                         b_otstate=otstate(PUB_A, PUB_B, group=0)))

    def test_zero_epoch(self):
        self.refused("check non-zero values: FAIL", extra=["--epoch", "0"], **pair())

    def test_zero_revision(self):
        self.refused("board B: membership record missing or invalid",
                     **pair(b_otstate=otstate(PUB_A, PUB_B, revision=0)))

    def test_epoch_too_large(self):
        self.refused("check epoch fits u32: FAIL", extra=["--epoch", str(2 ** 32)], **pair())

    def test_unpaired_board(self):
        self.refused("board A: enrollment journal empty", **pair(a_otstate=otstate(PUB_A, PUB_B, journal=False)))

    def test_missing_identity(self):
        self.refused("board B: identity record missing", **pair(b_nvs=NvsImage(tool.NVS_BYTES).bytes()))

    def test_used_floors_too_far_apart(self):
        self.refused("F5 used floors differ by 3", **pair(b_otstate=otstate(PUB_A, PUB_B, f5={0: f5_bank(1, 10, 10, 1)})))

    def test_output_inside_repository(self):
        data = pair()
        with tempfile.TemporaryDirectory() as directory:
            files = []
            for name in ("a_otstate", "a_nvs", "b_otstate", "b_nvs"):
                path = Path(directory) / name
                path.write_bytes(data[name])
                files += ["--" + name.replace("_", "-"), str(path)]
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                code = tool.main(files + ["--out", str(ROOT / "build" / "f7-records-test")])
        self.assertEqual(code, 2)
        self.assertIn("--out is inside the repository", stderr.getvalue())
        self.assertFalse((ROOT / "build" / "f7-records-test").exists())

    def test_short_dump(self):
        with tempfile.TemporaryDirectory() as directory:
            short = Path(directory) / "short.bin"
            short.write_bytes(b"\xff" * 100)
            stderr = io.StringIO()
            with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(stderr):
                code = tool.main(["--a-otstate", str(short), "--a-nvs", str(short), "--b-otstate", str(short),
                                  "--b-nvs", str(short), "--out", str(Path(directory) / "private")])
        self.assertEqual(code, 2)
        self.assertIn("short read (100 of 1048576 bytes)", stderr.getvalue())


if __name__ == "__main__":
    unittest.main(verbosity=2)
