"""Vectors for groups nearby (docs/security/GROUPS_NEARBY_V1.md).

Written from the document with hashlib and the Python cryptography package, not
from the firmware. Prints tests/fixtures/group_nearby_v1.tsv; --check compares.
"""
import hashlib
import hmac
from pathlib import Path
import sys

from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat

FIXTURE = Path(__file__).resolve().parents[1] / "fixtures/group_nearby_v1.tsv"
ALPHABET = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"


def sha(*parts):
    return hashlib.sha256(b"".join(parts)).digest()


def fixed(label, size):
    return hashlib.sha256(b"vector " + label.encode()).digest()[:size]


def case(number, name, joiner_name, rule, body_size):
    def value(label, size):
        return fixed(f"{number} {label}", size)
    admin, joiner = value("admin", 32), value("joiner", 32)
    probe, salt, hidden, own_salt = value("probe", 4), value("salt", 8), value("hidden", 8), value("own salt", 8)
    sa, sj = X25519PrivateKey.from_private_bytes(value("sa", 32)), X25519PrivateKey.from_private_bytes(value("sj", 32))
    raw = lambda k: k.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)
    ea, ej = raw(sa), raw(sj)
    token = sha(b"MeshTrail group reply v1", admin, probe, salt, hidden)[:10]
    own = sha(b"MeshTrail reply v1", joiner, probe, own_salt)[:10]
    reply = b"OD\x13" + probe + salt + token + bytes([2 | rule << 2, len(name)]) + name
    commit = sha(b"MeshTrail join commit v1", token, own, own_salt, ej)[:8]
    request = b"OD\x14\x03" + token + own + own_salt + commit + bytes([len(joiner_name)]) + joiner_name
    check = b"OD\x16" + own + sha(request)[:8] + ea
    reveal = b"OD\x17" + own + ea[:8] + ej
    transcript = sha(b"MeshTrail join transcript v1", *(bytes([len(f)]) + f for f in (reply, request, check, reveal)))
    bits = int.from_bytes(sha(b"MeshTrail join code v1", transcript)[:3], "big") >> 4
    code = "".join(ALPHABET[bits >> shift & 31] for shift in (15, 10, 5, 0))
    shared = sj.exchange(X25519PublicKey.from_public_bytes(ea))
    prk = hmac.new(transcript, shared, hashlib.sha256).digest()
    key = hmac.new(prk, b"MeshTrail join answer v1\x01", hashlib.sha256).digest()
    body = (value("body", 32) * 7)[:body_size]
    header = b"OD\x1b" + own
    invite = header + ChaCha20Poly1305(key).encrypt(bytes(11) + b"\x01", body, header)
    denied = header + ChaCha20Poly1305(key).encrypt(bytes(11) + b"\x02", b"", header)
    fields = [("admin", admin), ("joiner", joiner), ("probe", probe), ("salt", salt), ("hidden", hidden),
              ("own_salt", own_salt), ("sa", value("sa", 32)), ("sj", value("sj", 32)), ("reply", reply),
              ("request", request), ("check", check), ("reveal", reveal), ("transcript", transcript),
              ("code", code.encode()), ("key", key), ("body", body), ("invite", invite), ("denied", denied)]
    return "".join(f"{number}\t{label}\t{data.hex()}\n" for label, data in fields)


def render():
    return ("# Groups nearby v1 (docs/security/GROUPS_NEARBY_V1.md). Written by tests/host/group_nearby_vectors.py,\n"
            "# independently of the firmware. case, field, hex\n" +
            case(1, b"Hike group", b"Eve", 2, 40) +
            case(2, "Šetači Đerdapa 12345678".encode()[:24], "Žižoléna123".encode()[:13], 0, 206) +
            case(3, b"A", b"B", 1, 1))


if __name__ == "__main__":
    if "--check" in sys.argv:
        ok = FIXTURE.read_text(encoding="utf-8") == render()
        print("PASS group nearby vectors match" if ok else "FAIL group nearby vectors differ")
        sys.exit(0 if ok else 1)
    FIXTURE.write_text(render(), encoding="utf-8", newline="\n")
