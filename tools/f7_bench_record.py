#!/usr/bin/env python3
"""Build the Android Debug F7 bench records from two Heltec V4 boards' saved flash dumps.

The F7 phone Link Test image reports protocol profile 6. The Debug app accepts it
only when its private file no_backup/meshtrail-f7-bench-v1.txt holds the 227-byte
record parsed by android/app/src/main/kotlin/io/github/nbjelanovic/otclient/F7BenchPins.kt:

    meshtrail-f7-bench-v1
    local=<64 hex>      the attached board's own Ed25519 identity (pair.local)
    peer=<64 hex>       that board's paired peer (pair.remote)
    group=<16 hex>      the D-112 pairing group
    epoch=<8 hex>       the F5 lease epoch both boards will agree on next
    revision=<16 hex>   the retained membership generation

This tool reads saved dumps only; it never opens a serial port, board or phone.
For each board it needs:
  --x-otstate  the 1 MiB ot_state partition (flash 0xF00000, ESP-IDF NVS pages,
               namespace "ot_pair")
  --x-nvs      the 12 KiB default NVS partition (flash 0xD000, namespace
               "ot_identity_v1", key "record_v1")
PATH@0xOFFSET selects the region inside a larger image, for example a full-flash
dump: flash.bin@0xf00000 and flash.bin@0xd000.

It decodes, using the firmware's own formats:
  g00000000n8d{d}s{s}   enrollment commit journal ("OTEC", EnrollmentCommitCoordinator)
  g00000000n5d3s{s}     retained membership ("OTPM", PeerMembershipStore)
  f000000000cd{d}s{s} + f0000000011d{d}s{s}  F5 rekey journal ("OTFJ"/"F5J2", F5RekeyJournal)
  ot_identity_v1/record_v1  board identity seed ("OTID"); public key = Ed25519(seed)

It then checks that the two boards agree (same group and membership revision,
A.local == B.peer and B.local == A.peer, initiator/responder pair, non-zero
values), predicts the next lease epoch as max(used_A, used_B) + 1 (or takes
--epoch N), and writes f7-record-A.txt and f7-record-B.txt into --out. The
phone attached to board A gets f7-record-A.txt, and so on.

It never prints identity, group or seed values: only counters, check results,
file sizes and SHA-256 of the written records. --out must be outside this
repository, because the records hold real board values.

Usage:
  python tools/f7_bench_record.py --a-otstate A.bin --a-nvs A-flash.bin@0xd000 \
      --b-otstate B-flash.bin@0xf00000 --b-nvs B-flash.bin@0xd000 --out D:\\private\\dir [--epoch N]
Exit status: 0 records written, 2 refused (nothing written).
"""
from __future__ import annotations

import argparse
import hashlib
import os
import struct
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PAGE = 4096
NVS_BYTES = 0x3000          # default NVS at 0xD000, 12 KiB
OTSTATE_BYTES = 0x100000    # ot_state at 0xF00000, 1 MiB
RECORD_BYTES = 227
TRIAL = "meshtrail-f7-bench-v1"


class RecordError(Exception):
    """A refusal. Messages never contain identity, group or seed values."""


def load(spec: str, size: int) -> bytes:
    path, _, offset = spec.partition("@")
    start = int(offset, 16) if offset else 0
    try:
        with open(path, "rb") as handle:
            handle.seek(start)
            data = handle.read(size)
    except OSError as error:
        raise RecordError(f"{path}: cannot read ({error.strerror})") from None
    if len(data) != size:
        raise RecordError(f"{path}@{start:#x}: short read ({len(data)} of {size} bytes)")
    return data


# ---------------- ESP-IDF NVS (format v2) ----------------
ACTIVE, FULL, FREEING = 0xFFFFFFFE, 0xFFFFFFFC, 0xFFFFFFF8
T_U8, T_BLOB_V1, T_BLOB_DATA, T_BLOB_IDX = 0x01, 0x41, 0x42, 0x48
ENTRIES = 126


def crc(data: bytes) -> int:
    return zlib.crc32(data, 0xFFFFFFFF) & 0xFFFFFFFF


def parse_nvs(image: bytes) -> dict[str, dict[str, bytes]]:
    """Return {namespace: {key: blob}} holding the newest complete value of each blob."""
    pages = []
    for p in range(len(image) // PAGE):
        page = image[p * PAGE:(p + 1) * PAGE]
        state, sequence = struct.unpack_from("<II", page, 0)
        if state in (ACTIVE, FULL, FREEING):
            pages.append((sequence, page))
    pages.sort(key=lambda item: item[0])
    names, index, chunks, single = {}, {}, {}, {}
    for _, page in pages:
        bitmap = page[32:64]
        i = 0
        while i < ENTRIES:
            if (bitmap[i // 4] >> ((i % 4) * 2)) & 3 != 2:   # 3 empty, 0 erased, 2 written
                i += 1
                continue
            entry = page[64 + i * 32:64 + (i + 1) * 32]
            ns, kind, span, chunk = entry[0], entry[1], entry[2], entry[3]
            if span < 1 or i + span > ENTRIES or \
                    struct.unpack_from("<I", entry, 4)[0] != crc(entry[0:4] + entry[8:32]):
                i += 1
                continue
            key = entry[8:24].split(b"\0", 1)[0].decode("ascii", "replace")
            if ns == 0 and kind == T_U8:
                names[entry[24]] = key
            elif kind in (T_BLOB_DATA, T_BLOB_V1):
                size, = struct.unpack_from("<H", entry, 24)
                data_crc, = struct.unpack_from("<I", entry, 28)
                payload = page[64 + (i + 1) * 32:64 + (i + span) * 32][:size]
                if crc(payload) == data_crc:
                    if kind == T_BLOB_DATA:
                        chunks[(ns, key, chunk)] = payload
                    else:
                        single[(ns, key)] = payload
            elif kind == T_BLOB_IDX:
                size, count, start = struct.unpack_from("<IBB", entry, 24)
                index[(ns, key)] = (size, count, start)
            i += span
    out: dict[str, dict[str, bytes]] = {}
    for (ns, key), (size, count, start) in index.items():
        parts = [chunks.get((ns, key, start + c)) for c in range(count)]
        if None in parts:
            continue
        blob = b"".join(parts)
        if len(blob) == size:
            out.setdefault(names.get(ns, f"#{ns}"), {})[key] = blob
    for (ns, key), blob in single.items():
        out.setdefault(names.get(ns, f"#{ns}"), {}).setdefault(key, blob)
    return out


# ---------------- firmware record decoders ----------------
FF64 = b"\xff" * 64


def tuple_(store: dict[str, bytes], key: str) -> bytes:
    value = store.get(key, FF64)
    if len(value) != 64:
        raise RecordError(f"{key}: stored tuple is {len(value)} bytes, not 64")
    return value


def le(b: bytes, o: int, n: int) -> int: return int.from_bytes(b[o:o + n], "little")
def be(b: bytes, o: int, n: int) -> int: return int.from_bytes(b[o:o + n], "big")
def blank(b: bytes) -> bool: return all(x == 0xFF for x in b)
def checksum(h: bytes) -> int: return zlib.crc32(h[:56]) & 0xFFFFFFFF   # authority_detail::checksum


def decode_commit(pair: dict[str, bytes]) -> dict:
    """EnrollmentCommitCoordinator encode/decode/initialize (enrollment_commit_coordinator.hpp)."""
    committed, transitioning = 0x238BCA17, 0x238BCA16
    banks = [[tuple_(pair, f"g00000000n8d{d}s{s}") for d in range(5)] for s in range(2)]

    def dec(bank, marker):
        h = bank[0]
        if h[0:5] != b"OTEC\x01" or le(h, 60, 4) != marker or le(h, 56, 4) != checksum(h):
            return None
        body = b"".join(bank[1:5])
        if hashlib.sha256(h[:16] + body).digest() != h[16:48] or any(body[132:]):
            return None
        r = dict(stage=h[5], generation=le(h, 8, 8), initiator=body[0:32], responder=body[32:64],
                 group=le(body, 64, 8), epoch=le(body, 72, 4), session_generation=le(body, 76, 8))
        if not r["generation"] or not 1 <= r["stage"] <= 4 or r["initiator"] == r["responder"]:
            return None
        return r

    if all(blank(t) for bank in banks for t in bank):
        raise RecordError("enrollment journal empty (board not paired)")
    current = dec(banks[0], committed)
    if current and current["generation"] == 1 and current["stage"] == 1 and all(blank(t) for t in banks[1]):
        return current
    for s in range(2):
        current, prior = dec(banks[s], committed), dec(banks[1 - s], transitioning)
        if current and prior and current["generation"] > 1 and \
                prior["generation"] == current["generation"] - 1 and s == (current["generation"] - 1) % 2:
            return current
    raise RecordError("enrollment journal not in a committed state")


def decode_membership(pair: dict[str, bytes]) -> dict:
    """PeerMembershipStore (peer_membership_store.hpp), domain outbound_counter_state (3), generation 0."""
    committed, transitioning = 0x2381CA17, 0x2381CA16
    slots = [tuple_(pair, f"g00000000n5d3s{s}") for s in range(2)]

    def dec(b, marker):
        ref = bytearray(64)
        ref[0:5] = b"OTPM\x01"
        ref[5] = b[5]
        ref[8:16] = b[8:16]
        ref[16:48] = b[16:48]
        ref[56:60] = checksum(bytes(ref)).to_bytes(4, "little")
        ref[60:64] = marker.to_bytes(4, "little")
        generation = le(b, 8, 8)
        if bytes(ref) != b or not generation or b[5] not in (1, 2, 3) or not any(b[16:48]):
            return None
        return dict(state=b[5], generation=generation)

    for s in range(2):
        current = dec(slots[s], committed)
        if not current:
            continue
        if current["generation"] == 1 and s == 0 and blank(slots[1]):
            return current
        prior = dec(slots[1 - s], transitioning)
        if prior and current["generation"] == prior["generation"] + 1:
            return current
    raise RecordError("membership record missing or invalid")


def decode_f5(pair: dict[str, bytes], base_epoch: int) -> dict:
    """F5RekeyJournal (f5_rekey_journal.hpp): one 640-byte bank per slot over f5_state + f5_state_tail."""
    banks = []
    for s in range(2):
        parts = [tuple_(pair, f"f000000000cd{d}s{s}") for d in range(5)]
        parts += [tuple_(pair, f"f0000000011d{d}s{s}") for d in range(5)]
        banks.append(b"".join(parts))

    def dec(b, slot):
        if b[0:4] != b"OTFJ" or b[4] != 2 or b[636:640] != b"F5J2":
            return None
        sequence, size = be(b, 8, 8), be(b, 32, 2)
        if not sequence or (sequence - 1) % 2 != slot or size > 536 or \
                hashlib.sha256(b[:604]).digest() != b[604:636]:
            return None
        return dict(phase=b[5], kind=b[6], seq=sequence, allocation=be(b, 16, 8),
                    used=be(b, 24, 4), committed=be(b, 28, 4))

    if blank(banks[0]) and blank(banks[1]):
        return dict(phase=0, kind=0, seq=0, allocation=0, used=base_epoch, committed=0,
                    source="baseline (journal blank)")
    records = [r for r in (dec(banks[s], s) for s in range(2)) if r]
    if not records:
        raise RecordError("F5 journal present but no complete bank (interrupted first write?)")
    latest = max(records, key=lambda r: r["seq"])
    latest["source"] = "journal"
    return latest


def ed25519_public(seed: bytes) -> bytes:
    """crypto_sign_seed_keypair public key (RFC 8032 section 5.1.5), pure Python.
    Cross-checked with the 'cryptography' package when it is installed."""
    q = 2 ** 255 - 19
    d = -121665 * pow(121666, q - 2, q) % q
    gy = 4 * pow(5, q - 2, q) % q
    gx2 = (gy * gy - 1) * pow(d * gy * gy + 1, q - 2, q) % q
    gx = pow(gx2, (q + 3) // 8, q)
    if (gx * gx - gx2) % q:
        gx = gx * pow(2, (q - 1) // 4, q) % q
    if gx & 1:
        gx = q - gx

    def add(p1, p2):
        (x1, y1, z1, t1), (x2, y2, z2, t2) = p1, p2
        a, b = (y1 - x1) * (y2 - x2) % q, (y1 + x1) * (y2 + x2) % q
        c, dd = 2 * t1 * t2 * d % q, 2 * z1 * z2 % q
        e, f, g, h = b - a, dd - c, dd + c, b + a
        return (e * f % q, g * h % q, f * g % q, e * h % q)

    digest = hashlib.sha512(seed).digest()
    scalar = int.from_bytes(digest[:32], "little")
    scalar &= (1 << 254) - 8
    scalar |= 1 << 254
    result, point = (0, 1, 1, 0), (gx, gy, 1, gx * gy % q)
    while scalar:
        if scalar & 1:
            result = add(result, point)
        point = add(point, point)
        scalar >>= 1
    zi = pow(result[2], q - 2, q)
    x, y = result[0] * zi % q, result[1] * zi % q
    public = (y | ((x & 1) << 255)).to_bytes(32, "little")
    try:
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
    except ImportError:
        return public
    reference = Ed25519PrivateKey.from_private_bytes(seed).public_key().public_bytes(
        serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    if reference != public:
        raise RecordError("Ed25519 self-check mismatch")
    return public


def board_identity(nvs: dict[str, dict[str, bytes]]) -> bytes:
    """EnrollmentIdentityStore::valid (enrollment_identity_store.hpp)."""
    rec = nvs.get("ot_identity_v1", {}).get("record_v1")
    if not rec or len(rec) != 64 or rec[0:8] != b"OTID\x01\0\0\0" or rec[60:64] != b"DONE" or \
            not blank(rec[56:60]):
        raise RecordError("identity record missing")
    if hashlib.sha256(rec[:40]).digest()[:16] != rec[40:56]:
        raise RecordError("identity digest mismatch")
    return ed25519_public(rec[8:40])


def board(name: str, otstate: bytes, nvs_image: bytes) -> dict:
    try:
        pair = parse_nvs(otstate).get("ot_pair", {})
        commit = decode_commit(pair)
        if commit["stage"] != 3:
            raise RecordError(f"enrollment journal stage {commit['stage']}, not active_committed (3)")
        local = board_identity(parse_nvs(nvs_image))
        if local == commit["initiator"]:
            member, peer = 1, commit["responder"]
        elif local == commit["responder"]:
            member, peer = 2, commit["initiator"]
        else:
            raise RecordError("board identity is neither pairing member")
        membership = decode_membership(pair)
        if membership["state"] != 1:
            raise RecordError("membership not active")
        f5 = decode_f5(pair, commit["epoch"])
    except RecordError as error:
        raise RecordError(f"board {name}: {error}") from None
    seal = pair.get("f0000000017d0s0")
    return dict(name=name, local=local, peer=peer, member=member, group=commit["group"],
                base_epoch=commit["epoch"], revision=membership["generation"], f5=f5,
                seal="OTS1" if seal == b"OTS1" else ("absent" if seal is None else "other"))


def record(b: dict, epoch: int) -> bytes:
    data = (f"{TRIAL}\nlocal={b['local'].hex()}\npeer={b['peer'].hex()}\n"
            f"group={b['group']:016x}\nepoch={epoch:08x}\nrevision={b['revision']:016x}\n").encode("ascii")
    if len(data) != RECORD_BYTES:
        raise RecordError(f"record is {len(data)} bytes, not {RECORD_BYTES}")
    return data


def build(a_otstate: bytes, a_nvs: bytes, b_otstate: bytes, b_nvs: bytes,
          epoch: int | None = None) -> tuple[list[str], dict[str, bytes]]:
    """Return (report lines, {"A": record, "B": record}); raise RecordError on any refusal."""
    boards = [board("A", a_otstate, a_nvs), board("B", b_otstate, b_nvs)]
    lines = []
    for b in boards:
        f = b["f5"]
        role = "initiator" if b["member"] == 1 else "responder"
        lines.append(f"board {b['name']}: member={b['member']} ({role} of the D-112 pairing), "
                     f"enrollment_epoch={b['base_epoch']} f5 used={f['used']} committed={f['committed']} "
                     f"allocation={f['allocation']} phase={f['phase']} kind={f['kind']} seq={f['seq']} "
                     f"({f['source']}), membership_revision={b['revision']}, OTS1 seal={b['seal']}")
    a, b = boards
    used_a, used_b = a["f5"]["used"], b["f5"]["used"]
    if abs(used_a - used_b) > 1:
        raise RecordError(f"F5 used floors differ by {abs(used_a - used_b)} (>1): the boards cannot agree "
                          "a lease (receive_start rejects e > used+2)")
    if epoch is None:
        epoch = max(used_a, used_b) + 1
        lines.append(f"predicted next lease epoch = max(used_A, used_B) + 1 = {epoch}")
    else:
        lines.append(f"lease epoch given with --epoch = {epoch}")
    checks = {
        "same group": a["group"] == b["group"],
        "same membership revision": a["revision"] == b["revision"],
        "different board identities": a["local"] != b["local"],
        "A.local == B.peer": a["local"] == b["peer"],
        "B.local == A.peer": b["local"] == a["peer"],
        "complementary members": {a["member"], b["member"]} == {1, 2},
        "non-zero values": all(any(x[k]) for x in boards for k in ("local", "peer")) and
                           all(x["group"] and x["revision"] for x in boards) and epoch > 0,
        "epoch fits u32": 0 <= epoch < 2 ** 32,
    }
    lines += [f"check {k}: {'PASS' if v else 'FAIL'}" for k, v in checks.items()]
    failed = [k for k, v in checks.items() if not v]
    if failed:
        raise RecordError("checks failed (" + ", ".join(failed) + "); no records written", lines)
    return lines, {x["name"]: record(x, epoch) for x in boards}


def inside_repository(path: Path) -> bool:
    resolved = path.resolve()
    return resolved == ROOT or ROOT in resolved.parents


def write_records(out: Path, records: dict[str, bytes]) -> list[str]:
    out.mkdir(parents=True, exist_ok=True)
    lines = []
    for name, data in records.items():
        path = out / f"f7-record-{name}.txt"
        handle, temporary = tempfile.mkstemp(dir=out, prefix=f".f7-record-{name}.")
        try:
            with os.fdopen(handle, "wb") as stream:
                stream.write(data)
            os.replace(temporary, path)
        except BaseException:
            os.unlink(temporary)
            raise
        if path.read_bytes() != data:
            raise RecordError(f"{path}: read-back mismatch")
        lines.append(f"wrote {path}: {len(data)} bytes, sha256 {hashlib.sha256(data).hexdigest()}")
    return lines


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Build the F7 bench records from saved board dumps.")
    parser.add_argument("--a-otstate", required=True, help="board A ot_state dump (PATH or PATH@0xOFFSET)")
    parser.add_argument("--a-nvs", required=True, help="board A default NVS dump (PATH or PATH@0xOFFSET)")
    parser.add_argument("--b-otstate", required=True, help="board B ot_state dump (PATH or PATH@0xOFFSET)")
    parser.add_argument("--b-nvs", required=True, help="board B default NVS dump (PATH or PATH@0xOFFSET)")
    parser.add_argument("--out", required=True, type=Path, help="private output folder, outside this repository")
    parser.add_argument("--epoch", type=lambda s: int(s, 0), help="override the predicted epoch (both boards)")
    args = parser.parse_args(argv)
    try:
        if inside_repository(args.out):
            raise RecordError("--out is inside the repository; board values must stay in private storage")
        lines, records = build(load(args.a_otstate, OTSTATE_BYTES), load(args.a_nvs, NVS_BYTES),
                               load(args.b_otstate, OTSTATE_BYTES), load(args.b_nvs, NVS_BYTES), args.epoch)
        print("\n".join(lines))
        print("\n".join(write_records(args.out, records)))
    except RecordError as error:
        if len(error.args) > 1:
            print("\n".join(error.args[1]))
        print(f"refused: {error.args[0]}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
