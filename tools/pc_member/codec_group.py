"""OTGC v1 group configuration and OTGR roster codecs (port of CompanionGroupConfiguration.kt, GroupRosterWire.kt).

Wire checks only: the board verifies signatures and decides authority.
"""
from __future__ import annotations

import hashlib
import hmac
import struct
from dataclasses import dataclass
from typing import Optional

from .codec import Redacted, le, u16, u32, u64, i32, utf8, zero, nonzero

MAGIC = b'OTGC'
HEADER = 8
SCOPE_BYTES = 72
SLOT_COUNT = 4
MAX_CHUNK_BYTES = 42
MAX_ROSTER_BYTES = 584
MAX_GROUP_TEXT_BYTES = 80
SENDER_TAG_BYTES = 8
MAX_LOCATION_PEERS = 5
MAX_PAIR_MEMBERS = 5
INVITE_ID_BYTES = 16
MIN_INVITE_BYTES = 167
MAX_INVITE_BYTES = 287
INVITE_PAGE_BYTES = 96
MAX_INVITE_LABEL_BYTES = 47
DIGEST_DOMAIN = b'OpenTrail group roster digest v1'


class Op:
    DISCOVER = 1
    CREATE = 2
    STOP_TRUST = 3
    READ_ROSTER = 4
    INVITE = 5
    READ_INVITE = 6
    JOIN = 7
    JOIN_PROGRESS = 8
    END_GROUP = 9
    SEND_GROUP_TEXT = 10
    READ_GROUP_MESSAGES = 11
    GROUP_DELIVERY = 12
    READ_GROUP_LOCATIONS = 13
    GROUP_PAIRS = 15
    FORGET_GROUP = 16
    LEAVE_GROUP = 17
    GROUP_COMING = 18  # feature bit 16
    GROUP_ADMIN = 19  # feature bit 17
    NAMES = {1: 'discover', 2: 'create', 3: 'stop_trust', 4: 'read_roster', 5: 'invite', 6: 'read_invite',
             7: 'join', 8: 'join_progress', 9: 'end_group', 10: 'send_group_text', 11: 'read_group_messages',
             12: 'group_delivery', 13: 'read_group_locations', 15: 'group_pairs',
             16: 'forget_group', 17: 'leave_group', 18: 'group_coming', 19: 'group_admin'}


STATUSES = ('ok', 'unavailable', 'refused', 'stale', 'uncertain', 'missing', 'records_full')
ROSTER_STATES = {1: 'active', 2: 'distrusted', 3: 'ended'}
# 2 was "needs your OK" (operation 14, retired): the app reads it as waiting (D-375).
PAIR_STATES = ('none', 'connected', 'waiting', 'waiting', 'connecting', 'failed')
JOIN_STEPS = ('none', 'waiting', 'review_ids', 'review_code', 'waiting_peer', 'saving', 'joined', 'cancelled',
              'failed', 'update_this_device', 'update_other_device')
JOIN_SIDES = ('none', 'joiner', 'admin')
LOCATION_RULES = ('off', 'preferred', 'required')


@dataclass(frozen=True, repr=False)
class Scope(Redacted):
    admin: bytes
    group_id: int
    digest: bytes
    _shown = ()

    def valid(self) -> bool:
        return self.group_id != 0 and len(self.admin) == 32 and len(self.digest) == 32 and \
            nonzero(self.admin) and nonzero(self.digest)

    def encode(self) -> bytes:
        return self.admin + le(self.group_id, 8) + self.digest


def read_scope(b: bytes, start: int) -> Optional[Scope]:
    s = Scope(bytes(b[start:start + 32]), u64(b, start + 32), bytes(b[start + 40:start + SCOPE_BYTES]))
    return s if s.valid() else None


def _command(size: int, op: int) -> bytearray:
    out = bytearray(size)
    out[0:4] = MAGIC
    out[4] = 1
    out[5] = op
    return out


def _label_valid(text: str) -> bool:
    raw = text.encode('utf-8')
    return 1 <= len(raw) <= MAX_INVITE_LABEL_BYTES and text[0] != ' ' and text[-1] != ' ' and \
        len(text) <= 40 and not any(ord(c) < 0x20 or 0x7f <= ord(c) <= 0x9f for c in text)


# ---- commands

def discover() -> bytes:
    return bytes(_command(HEADER, Op.DISCOVER))


def join_progress() -> bytes:
    return bytes(_command(HEADER, Op.JOIN_PROGRESS))


def create(location_rule: int, name: Optional[str] = None) -> Optional[bytes]:
    if location_rule not in (0, 1, 2) or (name is not None and not _label_valid(name)):
        return None
    text = name.encode('utf-8') if name else b''
    out = _command(HEADER + 1 if not text else HEADER + 2 + len(text), Op.CREATE)
    out[HEADER] = location_rule
    if text:
        out[HEADER + 1] = len(text)
        out[HEADER + 2:] = text
    return bytes(out)


def _scope_command(op: int, scope: Scope) -> Optional[bytes]:
    if not scope.valid():
        return None
    out = _command(HEADER + SCOPE_BYTES, op)
    out[HEADER:] = scope.encode()
    return bytes(out)


def stop_trust(scope: Scope) -> Optional[bytes]:
    return _scope_command(Op.STOP_TRUST, scope)


def end_group(scope: Scope) -> Optional[bytes]:
    return _scope_command(Op.END_GROUP, scope)


def forget_group(scope: Scope) -> Optional[bytes]:
    return _scope_command(Op.FORGET_GROUP, scope)


def leave_group(scope: Scope) -> Optional[bytes]:
    return _scope_command(Op.LEAVE_GROUP, scope)


def _position_valid(slot: int, offset: int) -> bool:
    return 0 <= slot < SLOT_COUNT and 0 <= offset < MAX_ROSTER_BYTES and offset % MAX_CHUNK_BYTES == 0


def read_roster(slot: int, offset: int = 0, scope: Optional[Scope] = None,
                state: Optional[int] = None) -> Optional[bytes]:
    if not _position_valid(slot, offset):
        return None
    if offset == 0 and (scope is not None or state is not None):
        return None
    if offset != 0 and (scope is None or not scope.valid() or state is None):
        return None
    out = _command(HEADER + 4 + (SCOPE_BYTES if offset else 0), Op.READ_ROSTER)
    out[HEADER] = slot
    out[HEADER + 1] = state or 0
    out[HEADER + 2:HEADER + 4] = le(offset, 2)
    if scope is not None:
        out[HEADER + 4:] = scope.encode()
    return bytes(out)


def invite(scope: Scope, label: str) -> Optional[bytes]:
    if not scope.valid() or not _label_valid(label):
        return None
    text = label.encode('utf-8')
    out = _command(HEADER + SCOPE_BYTES + 1 + len(text), Op.INVITE)
    out[HEADER:HEADER + SCOPE_BYTES] = scope.encode()
    out[HEADER + SCOPE_BYTES] = len(text)
    out[HEADER + SCOPE_BYTES + 1:] = text
    return bytes(out)


def _id_valid(invite_id: bytes) -> bool:
    return len(invite_id) == INVITE_ID_BYTES and nonzero(invite_id)


def read_invite(invite_id: bytes, offset: int) -> Optional[bytes]:
    if not _id_valid(invite_id) or not 0 <= offset < MAX_INVITE_BYTES or offset % INVITE_PAGE_BYTES:
        return None
    out = _command(HEADER + INVITE_ID_BYTES + 2, Op.READ_INVITE)
    out[HEADER:HEADER + INVITE_ID_BYTES] = invite_id
    out[HEADER + INVITE_ID_BYTES:] = le(offset, 2)
    return bytes(out)


def _invite_page(offset: int, total: int) -> int:
    if not MIN_INVITE_BYTES <= total <= MAX_INVITE_BYTES or not 0 <= offset < total or offset % INVITE_PAGE_BYTES:
        return 0
    return min(INVITE_PAGE_BYTES, total - offset)


def join_page(invite_bytes: bytes, offset: int) -> Optional[bytes]:
    count = _invite_page(offset, len(invite_bytes))
    if count == 0:
        return None
    out = _command(HEADER + 4 + count, Op.JOIN)
    out[HEADER:HEADER + 2] = le(offset, 2)
    out[HEADER + 2:HEADER + 4] = le(len(invite_bytes), 2)
    out[HEADER + 4:] = invite_bytes[offset:offset + count]
    return bytes(out)


def send_group_text(group_id: int, text: str) -> Optional[bytes]:
    raw = text.encode('utf-8')
    if group_id == 0 or not 1 <= len(raw) <= MAX_GROUP_TEXT_BYTES:
        return None
    out = _command(HEADER + 9 + len(raw), Op.SEND_GROUP_TEXT)
    out[HEADER:HEADER + 8] = le(group_id, 8)
    out[HEADER + 8] = len(raw)
    out[HEADER + 9:] = raw
    return bytes(out)


def read_group_messages(after: int) -> bytes:
    out = _command(HEADER + 4, Op.READ_GROUP_MESSAGES)
    out[HEADER:] = le(after, 4)
    return bytes(out)


def group_delivery(group_id: int, number: int) -> Optional[bytes]:
    if group_id == 0 or number == 0:
        return None
    out = _command(HEADER + 12, Op.GROUP_DELIVERY)
    out[HEADER:HEADER + 8] = le(group_id, 8)
    out[HEADER + 8:] = le(number, 4)
    return bytes(out)


def read_group_locations(group_id: int, index: int) -> Optional[bytes]:
    if group_id == 0 or not 0 <= index < MAX_LOCATION_PEERS:
        return None
    out = _command(HEADER + 9, Op.READ_GROUP_LOCATIONS)
    out[HEADER:HEADER + 8] = le(group_id, 8)
    out[HEADER + 8] = index
    return bytes(out)


def _group_command(op: int, group_id: int) -> Optional[bytes]:
    if group_id == 0:
        return None
    out = _command(HEADER + 8, op)
    out[HEADER:] = le(group_id, 8)
    return bytes(out)


def group_pairs(group_id: int) -> Optional[bytes]:
    return _group_command(Op.GROUP_PAIRS, group_id)


def group_coming(group_id: int) -> Optional[bytes]:
    return _group_command(Op.GROUP_COMING, group_id)


def group_admin(group_id: int) -> Optional[bytes]:
    return _group_command(Op.GROUP_ADMIN, group_id)


def _operation(b: bytes) -> Optional[int]:
    if len(b) < HEADER or b[:4] != MAGIC or b[4] != 1 or b[7] != 0 or b[5] not in Op.NAMES:
        return None
    return b[5]


def valid_command(b: bytes) -> bool:
    """CompanionGroupConfigurationCodec.validCommand."""
    op = _operation(b)
    if op is None or b[6] != 0:
        return False
    n = len(b)
    if op == Op.INVITE:
        return n >= HEADER + SCOPE_BYTES + 1 and read_scope(b, HEADER) is not None and \
            1 <= b[HEADER + SCOPE_BYTES] <= MAX_INVITE_LABEL_BYTES and n == HEADER + SCOPE_BYTES + 1 + b[HEADER + SCOPE_BYTES]
    if op == Op.READ_INVITE:
        return n == HEADER + INVITE_ID_BYTES + 2 and _id_valid(bytes(b[HEADER:HEADER + INVITE_ID_BYTES])) and \
            u16(b, HEADER + INVITE_ID_BYTES) < MAX_INVITE_BYTES and u16(b, HEADER + INVITE_ID_BYTES) % INVITE_PAGE_BYTES == 0
    if op == Op.JOIN:
        if n < HEADER + 4:
            return False
        page = _invite_page(u16(b, HEADER), u16(b, HEADER + 2))
        return page != 0 and n == HEADER + 4 + page
    if op in (Op.DISCOVER, Op.JOIN_PROGRESS):
        return n == HEADER
    if op == Op.SEND_GROUP_TEXT:
        return HEADER + 10 <= n <= HEADER + 9 + MAX_GROUP_TEXT_BYTES and u64(b, HEADER) != 0 and n == HEADER + 9 + b[HEADER + 8]
    if op == Op.READ_GROUP_MESSAGES:
        return n == HEADER + 4
    if op == Op.READ_GROUP_LOCATIONS:
        return n == HEADER + 9 and u64(b, HEADER) != 0 and b[HEADER + 8] < MAX_LOCATION_PEERS
    if op in (Op.GROUP_PAIRS, Op.GROUP_COMING, Op.GROUP_ADMIN):
        return n == HEADER + 8 and u64(b, HEADER) != 0
    if op == Op.GROUP_DELIVERY:
        return n == HEADER + 12 and u64(b, HEADER) != 0
    if op == Op.CREATE:
        return n > HEADER and b[HEADER] <= 2 and (n == HEADER + 1 or (
            n > HEADER + 2 and 1 <= b[HEADER + 1] <= MAX_INVITE_LABEL_BYTES and n == HEADER + 2 + b[HEADER + 1]))
    if op in (Op.STOP_TRUST, Op.END_GROUP, Op.FORGET_GROUP, Op.LEAVE_GROUP):
        return n == HEADER + SCOPE_BYTES and read_scope(b, HEADER) is not None
    if op == Op.READ_ROSTER:
        if n < HEADER + 4:
            return False
        slot, state, offset = b[HEADER], b[HEADER + 1], u16(b, HEADER + 2)
        if not _position_valid(slot, offset):
            return False
        if offset == 0:
            return n == HEADER + 4 and state == 0
        return n == HEADER + 4 + SCOPE_BYTES and state in ROSTER_STATES and read_scope(b, HEADER + 4) is not None
    return False


# ---- results

@dataclass(frozen=True, repr=False)
class Chunk(Redacted):
    slot: int
    state: str
    offset: int
    total: int
    data: bytes
    _shown = ('slot', 'state', 'offset', 'total')


@dataclass(frozen=True, repr=False)
class InvitePage(Redacted):
    invite_id: Optional[bytes]
    offset: int
    total: int
    data: bytes
    _shown = ('offset', 'total')


@dataclass(frozen=True)
class JoinProgress:
    step: str
    side: str
    group_id: int


@dataclass(frozen=True, repr=False)
class GroupMessage(Redacted):
    boot: int
    serial: int
    group_id: int
    sender: bytes
    number: int
    conflict: bool
    missing_before: int
    text: str
    _shown = ('serial', 'number')


@dataclass(frozen=True)
class Delivery:
    group_id: int
    number: int
    total: int
    no_pair: int
    delivered: int = 0
    failed: int = 0


@dataclass(frozen=True, repr=False)
class GroupLocation(Redacted):
    group_id: int
    index: int
    count: int
    member: bytes
    stale: bool
    latitude_e4: int
    longitude_e4: int
    age_seconds: int
    _shown = ('index', 'count', 'stale')


@dataclass(frozen=True, repr=False)
class Pair(Redacted):
    member: bytes
    state: str
    _shown = ('state',)


@dataclass(frozen=True)
class GroupResult:
    operation: int
    status: str
    scope: Optional[Scope] = None
    chunk: Optional[Chunk] = None
    invite: Optional[InvitePage] = None
    progress: Optional[JoinProgress] = None
    message: Optional[GroupMessage] = None
    delivery: Optional[Delivery] = None
    location: Optional[GroupLocation] = None
    pairs: Optional[tuple] = None
    pairs_group: int = 0
    coming: Optional[tuple] = None  # (sender tag, texts still coming) for each member
    administrator: Optional[bool] = None


def _plain(op: int, status: str, b: bytes) -> Optional[GroupResult]:
    return GroupResult(op, status) if len(b) == HEADER else None


def decode_result(b: bytes) -> Optional[GroupResult]:
    op = _operation(b)
    if op is None or b[6] >= len(STATUSES):
        return None
    status = STATUSES[b[6]]
    n = len(b)
    if status == 'records_full' and op not in (Op.CREATE, Op.JOIN):
        return None
    if op == Op.JOIN_PROGRESS:
        if status == 'missing':
            return None
        if status != 'ok':
            return _plain(op, status, b)
        if n != HEADER + 12 or b[HEADER + 2] or b[HEADER + 3] or b[HEADER] >= len(JOIN_STEPS) or \
                b[HEADER + 1] >= len(JOIN_SIDES):
            return None
        step, side, group = JOIN_STEPS[b[HEADER]], JOIN_SIDES[b[HEADER + 1]], u64(b, HEADER + 4)
        none = step == 'none'
        if none != (side == 'none') or none != (group == 0):
            return None
        return GroupResult(op, status, progress=JoinProgress(step, side, group))
    if op == Op.READ_GROUP_LOCATIONS:
        if status != 'ok':
            return _plain(op, status, b)
        if n != HEADER + 8 + 2 + SENDER_TAG_BYTES + 1 + 12:
            return None
        group, index, count = u64(b, HEADER), b[HEADER + 8], b[HEADER + 9]
        p = HEADER + 10 + SENDER_TAG_BYTES
        stale, lat, lon, age = b[p], i32(b, p + 1), i32(b, p + 5), u32(b, p + 9)
        if group == 0 or not 1 <= count <= MAX_LOCATION_PEERS or index >= count or stale > 1 or \
                not -900_000 <= lat <= 900_000 or not -1_800_000 <= lon <= 1_800_000:
            return None
        return GroupResult(op, status, location=GroupLocation(
            group, index, count, bytes(b[HEADER + 10:HEADER + 10 + SENDER_TAG_BYTES]), stale == 1, lat, lon, age))
    if op in (Op.GROUP_PAIRS, Op.GROUP_COMING, Op.GROUP_ADMIN):
        if status != 'ok':
            return _plain(op, status, b)
        if n < HEADER + 8 or u64(b, HEADER) == 0:
            return None
        group = u64(b, HEADER)
        if op == Op.GROUP_ADMIN:
            if n != HEADER + 9 or b[HEADER + 8] > 1:
                return None
            return GroupResult(op, status, pairs_group=group, administrator=b[HEADER + 8] == 1)
        if n < HEADER + 9:
            return None
        count = b[HEADER + 8]
        if count > MAX_PAIR_MEMBERS or n != HEADER + 9 + count * 9:
            return None
        members = []
        for i in range(count):
            at = HEADER + 9 + i * 9
            tag, value = bytes(b[at:at + 8]), b[at + 8]
            if not nonzero(tag) or (op == Op.GROUP_PAIRS and value >= len(PAIR_STATES)):
                return None
            members.append((tag, value) if op == Op.GROUP_COMING else Pair(tag, PAIR_STATES[value]))
        if op == Op.GROUP_COMING:
            return GroupResult(op, status, coming=tuple(members), pairs_group=group)
        return GroupResult(op, status, pairs=tuple(members), pairs_group=group)
    if op in (Op.SEND_GROUP_TEXT, Op.READ_GROUP_MESSAGES, Op.GROUP_DELIVERY):
        if status != 'ok':
            return _plain(op, status, b)
        if op == Op.READ_GROUP_MESSAGES:
            fixed = HEADER + 4 + 4 + 8 + SENDER_TAG_BYTES + 4 + 3
            if n < fixed + 1:
                return None
            p = HEADER + 20 + SENDER_TAG_BYTES
            conflict, size = b[p], b[p + 2]
            if conflict > 1 or not 1 <= size <= MAX_GROUP_TEXT_BYTES or n != fixed + size:
                return None
            text = utf8(bytes(b[fixed:]))
            serial, group, number = u32(b, HEADER + 4), u64(b, HEADER + 8), u32(b, HEADER + 16 + SENDER_TAG_BYTES)
            if text is None or serial == 0 or group == 0 or number == 0:
                return None
            return GroupResult(op, status, message=GroupMessage(
                u32(b, HEADER), serial, group, bytes(b[HEADER + 16:HEADER + 24]), number, conflict == 1,
                b[p + 1], text))
        send = op == Op.SEND_GROUP_TEXT
        if n != (HEADER + 14 if send else HEADER + 16):
            return None
        d = Delivery(u64(b, HEADER), u32(b, HEADER + 8), b[HEADER + 12], b[HEADER + 13],
                     0 if send else b[HEADER + 14], 0 if send else b[HEADER + 15])
        end_progress = not send and d.number == 0
        if d.group_id == 0 or (send and d.number == 0) or (end_progress and d.failed != 0) or \
                d.delivered + d.failed > d.total or d.total + d.no_pair > 5:
            return None
        return GroupResult(op, status, delivery=d)
    if op in (Op.INVITE, Op.READ_INVITE, Op.JOIN):
        if status == 'missing':
            return None
        if status != 'ok':
            return _plain(op, status, b)
        if op == Op.INVITE:
            if n != HEADER + SCOPE_BYTES + INVITE_ID_BYTES + 2:
                return None
            scope = read_scope(b, HEADER)
            iid = bytes(b[HEADER + SCOPE_BYTES:HEADER + SCOPE_BYTES + INVITE_ID_BYTES])
            total = u16(b, HEADER + SCOPE_BYTES + INVITE_ID_BYTES)
            if scope is None or not _id_valid(iid) or not MIN_INVITE_BYTES <= total <= MAX_INVITE_BYTES:
                return None
            return GroupResult(op, status, scope, invite=InvitePage(iid, 0, total, b''))
        if op == Op.READ_INVITE:
            fixed = HEADER + INVITE_ID_BYTES + 4
            if n < fixed:
                return None
            iid = bytes(b[HEADER:HEADER + INVITE_ID_BYTES])
            offset, total = u16(b, HEADER + INVITE_ID_BYTES), u16(b, HEADER + INVITE_ID_BYTES + 2)
            count = _invite_page(offset, total)
            if not _id_valid(iid) or count == 0 or n != fixed + count:
                return None
            return GroupResult(op, status, invite=InvitePage(iid, offset, total, bytes(b[fixed:])))
        final_bytes = HEADER + 4 + SCOPE_BYTES + INVITE_ID_BYTES
        if n not in (HEADER + 4, final_bytes):
            return None
        offset, total = u16(b, HEADER), u16(b, HEADER + 2)
        count = _invite_page(offset, total)
        if count == 0:
            return None
        last = offset + count == total
        if last != (n == final_bytes):
            return None
        if not last:
            return GroupResult(op, status, invite=InvitePage(None, offset, total, b''))
        scope = read_scope(b, HEADER + 4)
        iid = bytes(b[HEADER + 4 + SCOPE_BYTES:final_bytes])
        if scope is None or not _id_valid(iid):
            return None
        return GroupResult(op, status, scope, invite=InvitePage(iid, offset, total, b''))
    if status == 'missing' and op != Op.READ_ROSTER:
        return None
    if op == Op.DISCOVER:
        if status not in ('ok', 'unavailable'):
            return None
        return _plain(op, status, b)
    if status != 'ok':
        return _plain(op, status, b)
    if op != Op.READ_ROSTER:
        if n != HEADER + SCOPE_BYTES:
            return None
        scope = read_scope(b, HEADER)
        return GroupResult(op, status, scope) if scope else None
    read_result = HEADER + 4 + 2 + SCOPE_BYTES
    if not read_result + 1 <= n <= read_result + MAX_CHUNK_BYTES:
        return None
    slot, state, offset, total = b[HEADER], b[HEADER + 1], u16(b, HEADER + 2), u16(b, HEADER + 4)
    if state not in ROSTER_STATES or not _position_valid(slot, offset) or not offset + 1 <= total <= MAX_ROSTER_BYTES \
            or n - read_result != min(MAX_CHUNK_BYTES, total - offset):
        return None
    scope = read_scope(b, HEADER + 6)
    if scope is None:
        return None
    return GroupResult(op, status, scope, Chunk(slot, ROSTER_STATES[state], offset, total, bytes(b[read_result:])))


# ---- signed invite layout (decodeInvite)

@dataclass(frozen=True, repr=False)
class Invite(Redacted):
    admin: bytes
    group_id: int
    roster_version: int
    location_rule: str
    label: str
    invite_id: bytes
    _shown = ('location_rule',)


def decode_invite(b: bytes) -> Optional[Invite]:
    if not MIN_INVITE_BYTES <= len(b) <= MAX_INVITE_BYTES or b[:4] != b'OTGQ' or b[4] != 1 or b[5] != 1 or \
            b[6] != 2 or b[7] != 0:
        return None
    label_bytes, rule = b[102], b[100]
    if len(b) != MIN_INVITE_BYTES + label_bytes or rule > 2 or b[101] != 1:
        return None
    group = int.from_bytes(b[40:48], 'big')
    version = int.from_bytes(b[48:52], 'big')
    label = utf8(bytes(b[103:103 + label_bytes]))
    if group == 0 or version == 0 or label is None or not _label_valid(label):
        return None
    iid = bytes(b[84:100])
    if not _id_valid(iid):
        return None
    return Invite(bytes(b[8:40]), group, version, LOCATION_RULES[rule], label, iid)


# ---- OTGR roster (GroupRosterWire.decode + decodeRoster)

@dataclass(frozen=True, repr=False)
class RosterMember(Redacted):
    alias: str
    admin: bool
    key: bytes
    added_in: int
    _shown = ('admin',)


@dataclass(frozen=True, repr=False)
class Roster(Redacted):
    group_id: int
    version: int
    location_rule: str
    members: tuple
    name: str
    ended: bool
    _shown = ('version', 'location_rule', 'ended')


def decode_roster_wire(b: bytes) -> Optional[Roster]:
    if not 51 + 64 <= len(b) <= MAX_ROSTER_BYTES or b[:4] != b'OTGR':
        return None
    fmt = b[4]
    if fmt not in (1, 2) or (fmt == 1 and len(b) > 439):
        return None
    if b[49] > 2:
        return None
    body_end = len(b) - 64
    label, ended, count_at = '', False, 50
    if fmt == 2:
        if body_end < 53 or b[50] & ~1:
            return None
        ended = b[50] == 1
        label_len = b[51]
        if label_len > 47 or body_end - 52 < label_len + 1:
            return None
        if label_len:
            label = utf8(bytes(b[52:52 + label_len]))
            if label is None or any(ord(c) < 0x20 or 0x7f <= ord(c) <= 0x9f for c in label):
                return None
        count_at = 52 + label_len
    count = b[count_at]
    if not 1 <= count <= 6:
        return None
    alias_max = 16 if fmt == 1 else 32
    cursor = count_at + 1
    members = []
    previous_added = 0
    group_id = int.from_bytes(b[5:13], 'big')
    version = int.from_bytes(b[13:17], 'big')
    for index in range(count):
        if body_end - cursor < 38:
            return None
        role = b[cursor]
        added = int.from_bytes(b[cursor + 1:cursor + 5], 'big')
        key = bytes(b[cursor + 5:cursor + 37])
        alias_len = b[cursor + 37]
        cursor += 38
        if not 1 <= alias_len <= alias_max or body_end - cursor < alias_len:
            return None
        alias = utf8(bytes(b[cursor:cursor + alias_len]))
        if alias is None or any(ord(c) < 0x20 or 0x7f <= ord(c) <= 0x9f for c in alias):
            return None
        expected_role = 1 if index == 0 else 2
        if role != expected_role or (index == 0 and added != 1) or added <= previous_added or added > version:
            return None
        if any(m.key == key or m.alias == alias for m in members):
            return None
        previous_added = added
        members.append(RosterMember(alias, role == 1, key, added))
        cursor += alias_len
    if cursor != body_end:
        return None
    previous = bytes(b[17:49])
    if group_id == 0 or version == 0 or (version == 1) != (not nonzero(previous)) or (version == 1 and count != 1):
        return None
    if ended and (fmt == 1 or version < 2):
        return None
    return Roster(group_id, version, LOCATION_RULES[b[49]], tuple(members), label, ended)


def roster_digest(b: bytes) -> bytes:
    return hashlib.sha256(DIGEST_DOMAIN + b).digest()


def decode_roster(b: bytes, scope: Scope) -> Optional[Roster]:
    """The assembled signed roster, checked against the scope the board reported (format, group, admin, digest)."""
    if not scope.valid() or len(b) > MAX_ROSTER_BYTES:
        return None
    roster = decode_roster_wire(b)
    if roster is None or roster.group_id != scope.group_id or roster.members[0].key != scope.admin:
        return None
    if not hmac.compare_digest(roster_digest(b), scope.digest):
        return None
    return roster
