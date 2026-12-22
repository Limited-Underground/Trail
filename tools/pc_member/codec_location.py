"""Profile 5 location codec (port of CompanionLocationConfiguration.kt). Big-endian; v1 ops 1-5, v2 ops 6-10."""
from __future__ import annotations

import struct
from dataclasses import dataclass
from typing import Optional

from .codec import Redacted, nonzero

LOCATION_REQUEST_BYTES = 112
LOCATION_REPLY_BYTES = 28
MAX_FIX_AGE_MS = 15_000
GROUP_KIND, DIRECT_KIND, DIRECT_SLOT = 1, 2, 255


class LocOp:
    CONSENT, START, RENEW, STOP, WITHDRAW = 1, 2, 3, 4, 5
    SHARE_ON, SHARE_OFF, PHONE_POSITION, STATE, REQUEST = 6, 7, 8, 9, 10
    NAMES = {1: 'consent', 2: 'start', 3: 'renew', 4: 'stop', 5: 'withdraw', 6: 'share_on', 7: 'share_off',
             8: 'phone_position', 9: 'state', 10: 'request'}


LOCATION_STATUSES = {1: 'ok', 2: 'denied', 3: 'unavailable'}
FLAG_SHARING, FLAG_BOARD_FIX, FLAG_PHONE_FIX, FLAG_PEER_SHARES, FLAG_REQUEST_OUT, FLAG_PEER_NO_FIX = \
    0x01, 0x02, 0x04, 0x08, 0x10, 0x20
FLAGS_ALL = 0x3f


@dataclass(frozen=True, repr=False)
class LocationRequest(Redacted):
    operation: int
    kind: int = 0
    slot: int = 0
    scope_id: int = 0
    generation: int = 0
    lease: int = 0
    sample: int = 0
    age_ms: int = 0
    latitude_e4: int = 0
    longitude_e4: int = 0
    admin: bytes = bytes(32)
    digest: bytes = bytes(32)
    _shown = ('operation', 'kind')


def _version(op: int) -> int:
    return 2 if op >= LocOp.SHARE_ON else 1


def _fresh(r: LocationRequest) -> bool:
    return r.sample != 0 and 0 <= r.age_ms < MAX_FIX_AGE_MS and -900_000 <= r.latitude_e4 <= 900_000 and \
        -1_800_000 <= r.longitude_e4 <= 1_800_000


def _zero_fix(r: LocationRequest) -> bool:
    return r.sample == 0 and r.age_ms == 0 and r.latitude_e4 == 0 and r.longitude_e4 == 0


def _valid_location(r: LocationRequest) -> bool:
    if len(r.admin) != 32 or len(r.digest) != 32 or r.operation not in LocOp.NAMES:
        return False
    has_admin, has_digest = nonzero(r.admin), nonzero(r.digest)
    if r.operation >= LocOp.SHARE_ON:
        if r.lease:
            return False
        if r.kind == GROUP_KIND:
            named = r.scope_id != 0 and 0 <= r.slot < 4 and r.generation <= 0xffffffff
        elif r.kind == DIRECT_KIND:
            named = r.scope_id != 0 and r.slot == DIRECT_SLOT and not has_admin and not has_digest
        else:
            named = False
        exact = named and r.generation != 0 and (r.kind != GROUP_KIND or (has_admin and has_digest))
        if r.operation == LocOp.SHARE_ON:
            return exact and _zero_fix(r)
        if r.operation == LocOp.REQUEST:
            return exact and r.kind == DIRECT_KIND and _zero_fix(r)
        if r.operation in (LocOp.SHARE_OFF, LocOp.STATE):
            return named and _zero_fix(r)
        return r.kind == 0 and r.slot == 0 and r.scope_id == 0 and r.generation == 0 and not has_admin and \
            not has_digest and _fresh(r)
    if r.scope_id == 0 or r.generation == 0:
        return False
    if r.kind == GROUP_KIND:
        scope_ok = 0 <= r.slot < 4 and r.generation <= 0xffffffff and has_admin and has_digest
    elif r.kind == DIRECT_KIND:
        scope_ok = r.slot == DIRECT_SLOT and not has_admin and not has_digest
    else:
        scope_ok = False
    if not scope_ok:
        return False
    if r.operation in (LocOp.CONSENT, LocOp.WITHDRAW):
        return r.lease == 0 and _zero_fix(r)
    if r.operation == LocOp.START:
        return r.lease == 0 and _fresh(r)
    if r.operation == LocOp.RENEW:
        return r.lease != 0 and (_fresh(r) or _zero_fix(r))
    return r.lease != 0 and _zero_fix(r)


def encode_location(r: LocationRequest) -> Optional[bytes]:
    if not _valid_location(r):
        return None
    return struct.pack('>BBBBQQQQiii', _version(r.operation), r.operation, r.kind, r.slot, r.scope_id, r.generation,
                       r.lease, r.sample, r.age_ms, r.latitude_e4, r.longitude_e4) + r.admin + r.digest


def phone_position(sample: int, age_ms: int, latitude_e4: int, longitude_e4: int) -> LocationRequest:
    return LocationRequest(LocOp.PHONE_POSITION, sample=sample, age_ms=age_ms, latitude_e4=latitude_e4,
                           longitude_e4=longitude_e4)


def valid_location_command(b: bytes) -> bool:
    if len(b) != LOCATION_REQUEST_BYTES or b[1] not in LocOp.NAMES or b[0] != _version(b[1]):
        return False
    _, op, kind, slot, sid, gen, lease, sample, age, lat, lon = struct.unpack('>BBBBQQQQiii', b[:48])
    return _valid_location(LocationRequest(op, kind, slot, sid, gen, lease, sample, age, lat, lon,
                                           bytes(b[48:80]), bytes(b[80:112])))


@dataclass(frozen=True)
class LocationReply:
    operation: str
    status: str
    scope_id: int
    generation: int
    lease: int
    flags: int


def decode_location_reply(b: bytes) -> Optional[LocationReply]:
    if len(b) != LOCATION_REPLY_BYTES or b[1] not in LocOp.NAMES or b[0] != _version(b[1]) or \
            b[2] not in LOCATION_STATUSES:
        return None
    op, status, flags = b[1], LOCATION_STATUSES[b[2]], b[3]
    sid, gen, lease = struct.unpack('>QQQ', b[4:28])
    if op >= LocOp.SHARE_ON:
        phone = op == LocOp.PHONE_POSITION
        if lease or flags & ~FLAGS_ALL or phone != (sid == 0) or (phone and gen):
            return None
        return LocationReply(LocOp.NAMES[op], status, sid, gen, 0, flags)
    if flags:
        return None
    requires_lease = status == 'ok' and op in (LocOp.START, LocOp.RENEW)
    if sid == 0 or gen == 0 or requires_lease != (lease != 0):
        return None
    return LocationReply(LocOp.NAMES[op], status, sid, gen, lease, 0)
