"""OTDC v1 direct conversation codec.

Port of CompanionDirectConfiguration.kt. Wire checks only: the board's
direct conversation owner decides consent, block and traffic authority.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass
from typing import Optional

from .codec import Redacted, device_id, i32, le, nonzero, u32, u64, utf8, zero

MAGIC = b'OTDC'
HEADER = 8
ID = 32
CONVERSATIONS = 8
BLOCKED = 16
MAX_TEXT_BYTES = 90
SEND_TEXT_BYTES = 86  # D-309: what the app lets a person send in one text
MAX_PAYLOAD_BYTES = 128
CODE_MIN, CODE_MAX = 1, 999_999
TEXT_ID_LIMIT = 0x8000_0000
TEXT_HEADER = HEADER + 16
RECEIVED_HEADER = TEXT_HEADER + 4
READ_RESULT = HEADER + 12 + 2 * ID
PEER_NAME_BYTES = MAX_PAYLOAD_BYTES - READ_RESULT
PIN_STALE_SECONDS, PIN_REMOVE_SECONDS = 750, 1200
ATTEMPT_BYTES = 16
APPROVAL_WINDOW_MS = 300_000
REQUEST_WINDOW_MS = 300_000
PAIRING_WINDOW_MS = 120_000
HEARD_ENTRIES, REQUEST_ENTRIES = 16, 3
PROBE_BYTES, SALT_BYTES, TOKEN_BYTES = 4, 8, 10
NAME_BYTES, REQUEST_NAME_BYTES = 20, 13


class Op:
    BEGIN, REVIEW, ACCEPT, DECLINE, FINISH, READ, END, BLOCK, UNBLOCK = 1, 2, 3, 4, 5, 6, 7, 8, 9
    READ_BLOCKED, SEND, RECEIVED, DELIVERY, LOCATION, COLLECTED = 10, 11, 12, 13, 14, 15
    APPROVAL, APPROVE, REJECT = 16, 17, 18
    SEARCH, HEARD, ASK, OUTGOING, REQUESTS, ANSWER, START = 19, 20, 21, 22, 23, 24, 25
    FORGET, CONTACTS_ONLY, AGAIN, BLOCK_KEY = 26, 27, 28, 29
    END_CHAT, REOPEN = 30, 31  # I-538: decoded only; this tool does not name feature bit 19
    SEND_FIRST = 32  # I-563: an urgent text; body and answers as SEND
    NAMES = {1: 'begin', 2: 'review', 3: 'accept', 4: 'decline', 5: 'finish', 6: 'read', 7: 'end', 8: 'block',
             9: 'unblock', 10: 'read_blocked', 11: 'send', 12: 'received', 13: 'delivery', 14: 'location',
             15: 'collected', 16: 'approval', 17: 'approve', 18: 'reject', 19: 'search', 20: 'heard', 21: 'ask',
             22: 'outgoing', 23: 'requests', 24: 'answer', 25: 'start', 26: 'forget', 27: 'contacts_only',
             28: 'again', 29: 'block_key', 30: 'end_chat', 31: 'reopen', 32: 'send_first'}


STATUSES = ('ok', 'busy', 'refused', 'blocked', 'full', 'expired', 'stale', 'unavailable', 'declined',
            'wrong_code', 'other_needs_update', 'try_later')
# I-539: what a chat by code found out about the code comes only from the steps that can find it out.
STATUS_OPS = {'wrong_code': (Op.REVIEW, Op.ACCEPT, Op.FINISH), 'other_needs_update': (Op.REVIEW,),
              'try_later': (Op.BEGIN,)}
# 'ended' (I-538): location sharing outlives the chat; not a chat to list.
STATES = ('empty', 'waiting_for_peer', 'accepted', 'ready', 'ending', 'ended')
DELIVERY = {1: 'queued', 2: 'delivered', 3: 'failed', 4: 'unconfirmed', 5: 'collected'}
APPROVAL_KINDS = {1: 'chat_out', 2: 'chat_in', 3: 'qr_share', 4: 'group_qr', 5: 'group_pin', 6: 'group_approval',
                  7: 'board_pair', 8: 'post_check'}
OUTGOING_STATES = {1: 'waiting', 2: 'answered', 3: 'no_answer'}
ROLE_START, ROLE_JOIN = 1, 2
ANSWER_ACCEPT, ANSWER_NOT_NOW, ANSWER_MUTE = 1, 2, 3
SEARCH_START, SEARCH_STOP = 1, 2
CONTACTS_READ, CONTACTS_OFF, CONTACTS_ON = 0, 1, 2


@dataclass(frozen=True, repr=False)
class Binding(Redacted):
    peer: bytes
    scope: bytes

    def valid(self) -> bool:
        return len(self.peer) == ID and len(self.scope) == ID and nonzero(self.peer) and nonzero(self.scope)

    def peer_device_id(self) -> str:
        return device_id(self.peer) or ''


def _header(size: int, op: int) -> bytearray:
    out = bytearray(size)
    out[0:4] = MAGIC
    out[4] = 1
    out[5] = op
    return out


def _with(op: int, body: bytes) -> bytes:
    out = _header(HEADER + len(body), op)
    out[HEADER:] = body
    return bytes(out)


# ---- commands (each returns None where the app's encoder would)

def begin(role: int, code: int, people_nearby: bool = False) -> Optional[bytes]:
    if role not in (ROLE_START, ROLE_JOIN) or not CODE_MIN <= code <= CODE_MAX:
        return None
    return _with(Op.BEGIN, bytes([role + (2 if people_nearby else 0)]) + le(code, 4))


def review() -> bytes:
    return _with(Op.REVIEW, b'')


def decline() -> bytes:
    return _with(Op.DECLINE, b'')


def _binding_command(op: int, binding: Binding) -> Optional[bytes]:
    return _with(op, binding.peer + binding.scope) if binding.valid() else None


def accept(binding: Binding) -> Optional[bytes]:
    return _binding_command(Op.ACCEPT, binding)


def finish(binding: Binding) -> Optional[bytes]:
    return _binding_command(Op.FINISH, binding)


def end(binding: Binding) -> Optional[bytes]:
    return _binding_command(Op.END, binding)


def block(binding: Binding) -> Optional[bytes]:
    return _binding_command(Op.BLOCK, binding)


def _peer_command(op: int, peer: bytes) -> Optional[bytes]:
    return _with(op, peer) if len(peer) == ID and nonzero(peer) else None


def unblock(peer: bytes) -> Optional[bytes]:
    return _peer_command(Op.UNBLOCK, peer)


def block_key(peer: bytes) -> Optional[bytes]:
    return _peer_command(Op.BLOCK_KEY, peer)


def again(peer: bytes) -> Optional[bytes]:
    return _peer_command(Op.AGAIN, peer)


def forget(peer: bytes) -> Optional[bytes]:
    return _peer_command(Op.FORGET, peer)


def read(slot: int) -> Optional[bytes]:
    return _with(Op.READ, bytes([slot])) if 0 <= slot < CONVERSATIONS else None


def read_blocked(slot: int) -> Optional[bytes]:
    return _with(Op.READ_BLOCKED, bytes([slot])) if 0 <= slot < BLOCKED else None


def send(slot: int, generation: int, message_id: int, text: str, op: int = Op.SEND) -> Optional[bytes]:
    body = text.encode('utf-8')
    if not 0 <= slot < CONVERSATIONS or generation == 0 or not 1 <= len(body) <= MAX_TEXT_BYTES:
        return None
    return _with(op, bytes([slot, 0, 0, 0]) + le(generation, 8) + le(message_id, 4) + body)


def _poll(op: int, slot: int, generation: int, value: int) -> Optional[bytes]:
    if not 0 <= slot < CONVERSATIONS or generation == 0:
        return None
    return _with(op, bytes([slot, 0, 0, 0]) + le(generation, 8) + le(value, 4))


def poll_received(slot: int, generation: int, after: int) -> Optional[bytes]:
    return _poll(Op.RECEIVED, slot, generation, after)


def poll_delivery(slot: int, generation: int, message_id: int) -> Optional[bytes]:
    return None if message_id == 0 else _poll(Op.DELIVERY, slot, generation, message_id)


def poll_location(slot: int, generation: int) -> Optional[bytes]:
    return _poll(Op.LOCATION, slot, generation, 0)


def collected(slot: int, generation: int, message_id: int) -> Optional[bytes]:
    if not 0 < message_id < TEXT_ID_LIMIT:
        return None
    return _poll(Op.COLLECTED, slot, generation, message_id)


def read_approval() -> bytes:
    return _with(Op.APPROVAL, b'')


def approve(attempt: bytes, kind: int, peer: bytes, value: bytes) -> Optional[bytes]:
    if len(attempt) != ATTEMPT_BYTES or not nonzero(attempt) or len(peer) != ID or not nonzero(peer) or \
            len(value) != ID or kind not in APPROVAL_KINDS:
        return None
    return _with(Op.APPROVE, attempt + bytes([kind, 0, 0, 0]) + peer + value)


def reject(attempt: bytes) -> Optional[bytes]:
    return _with(Op.REJECT, attempt) if len(attempt) == ATTEMPT_BYTES and nonzero(attempt) else None


def search(action: int) -> Optional[bytes]:
    return _with(Op.SEARCH, bytes([action, 0, 0, 0])) if action in (SEARCH_START, SEARCH_STOP) else None


def read_heard(index: int) -> Optional[bytes]:
    return _with(Op.HEARD, bytes([index])) if 0 <= index < HEARD_ENTRIES else None


def ask(probe: bytes, salt: bytes, token: bytes) -> Optional[bytes]:
    if len(probe) != PROBE_BYTES or len(salt) != SALT_BYTES or len(token) != TOKEN_BYTES or not nonzero(token):
        return None
    return _with(Op.ASK, probe + salt + token + bytes(2))


def read_outgoing() -> bytes:
    return _with(Op.OUTGOING, b'')


def read_request(index: int) -> Optional[bytes]:
    return _with(Op.REQUESTS, bytes([index])) if 0 <= index < REQUEST_ENTRIES else None


def answer(request_id: int, value: int) -> Optional[bytes]:
    if request_id == 0 or value not in (ANSWER_ACCEPT, ANSWER_NOT_NOW, ANSWER_MUTE):
        return None
    return _with(Op.ANSWER, le(request_id, 4) + bytes([value, 0, 0, 0]))


def read_start() -> bytes:
    return _with(Op.START, b'')


def contacts_only(action: int) -> Optional[bytes]:
    return _with(Op.CONTACTS_ONLY, bytes([action, 0, 0, 0])) if action in (0, 1, 2) else None


def _operation(b: bytes) -> Optional[int]:
    if not HEADER <= len(b) <= MAX_PAYLOAD_BYTES or b[:4] != MAGIC or b[4] != 1 or b[7] != 0 or b[5] not in Op.NAMES:
        return None
    return b[5]


def _read_binding(b: bytes) -> Optional[Binding]:
    if len(b) != HEADER + 2 * ID:
        return None
    binding = Binding(bytes(b[HEADER:HEADER + ID]), bytes(b[HEADER + ID:]))
    return binding if binding.valid() else None


def decode_command(b: bytes) -> Optional[bytes]:
    """The canonical command bytes if the app's decodeCommand accepts them (decode, then re-encode equal)."""
    op = _operation(b)
    if op is None or b[6] != 0:
        return None
    n = len(b)
    body = bytes(b[HEADER:])
    again_bytes: Optional[bytes] = None
    if op == Op.BEGIN:
        if n != HEADER + 5:
            return None
        wire = b[HEADER]
        people = wire in (3, 4)
        again_bytes = begin(wire - 2 if people else wire, int.from_bytes(b[HEADER + 1:HEADER + 5], 'little', signed=True), people)
    elif op in (Op.REVIEW, Op.DECLINE, Op.APPROVAL, Op.OUTGOING, Op.START):
        again_bytes = bytes(b) if n == HEADER else None
    elif op in (Op.ACCEPT, Op.FINISH, Op.END, Op.BLOCK, Op.END_CHAT, Op.REOPEN):
        binding = _read_binding(b)
        again_bytes = _binding_command(op, binding) if binding else None
    elif op in (Op.UNBLOCK, Op.BLOCK_KEY, Op.AGAIN, Op.FORGET):
        again_bytes = _peer_command(op, body) if n == HEADER + ID else None
    elif op == Op.READ:
        again_bytes = read(b[HEADER]) if n == HEADER + 1 else None
    elif op == Op.READ_BLOCKED:
        again_bytes = read_blocked(b[HEADER]) if n == HEADER + 1 else None
    elif op in (Op.SEND, Op.SEND_FIRST):
        if TEXT_HEADER + 1 <= n <= TEXT_HEADER + MAX_TEXT_BYTES and zero(b, HEADER + 1, 3):
            text = utf8(bytes(b[TEXT_HEADER:]))
            if text is not None:
                again_bytes = send(b[HEADER], u64(b, HEADER + 4), u32(b, HEADER + 12), text, op)
    elif op in (Op.RECEIVED, Op.DELIVERY, Op.LOCATION, Op.COLLECTED):
        if n != TEXT_HEADER or not zero(b, HEADER + 1, 3):
            return None
        slot, gen, value = b[HEADER], u64(b, HEADER + 4), u32(b, HEADER + 12)
        if op == Op.RECEIVED:
            again_bytes = poll_received(slot, gen, value)
        elif op == Op.DELIVERY:
            again_bytes = poll_delivery(slot, gen, value)
        elif op == Op.COLLECTED:
            again_bytes = collected(slot, gen, value)
        else:
            again_bytes = poll_location(slot, gen) if value == 0 else None
    elif op == Op.APPROVE:
        if n != HEADER + ATTEMPT_BYTES + 4 + 2 * ID:
            return None
        keys = HEADER + ATTEMPT_BYTES + 4
        again_bytes = approve(bytes(b[HEADER:HEADER + ATTEMPT_BYTES]), b[HEADER + ATTEMPT_BYTES],
                              bytes(b[keys:keys + ID]), bytes(b[keys + ID:keys + 2 * ID]))
    elif op == Op.REJECT:
        again_bytes = reject(body) if n == HEADER + ATTEMPT_BYTES else None
    elif op == Op.SEARCH:
        again_bytes = search(b[HEADER]) if n == HEADER + 4 else None
    elif op == Op.HEARD:
        again_bytes = read_heard(b[HEADER]) if n == HEADER + 1 else None
    elif op == Op.ASK:
        if n != HEADER + 24:
            return None
        salt = HEADER + PROBE_BYTES
        token = salt + SALT_BYTES
        again_bytes = ask(bytes(b[HEADER:salt]), bytes(b[salt:token]), bytes(b[token:token + TOKEN_BYTES]))
    elif op == Op.REQUESTS:
        again_bytes = read_request(b[HEADER]) if n == HEADER + 1 else None
    elif op == Op.ANSWER:
        again_bytes = answer(u32(b, HEADER), b[HEADER + 4]) if n == HEADER + 8 else None
    elif op == Op.CONTACTS_ONLY:
        again_bytes = contacts_only(b[HEADER]) if n == HEADER + 4 else None
    return again_bytes if again_bytes == bytes(b) else None


# ---- results

@dataclass(frozen=True)
class DirectResult:
    operation: int
    status: str
    kind: str = 'plain'  # plain, reviewed, conversation, blocked_peer, received, delivery, location, approval, ...
    fields: dict = None  # decoded fields; may hold keys, so never logged whole

    def __repr__(self) -> str:
        return f'DirectResult({Op.NAMES.get(self.operation)}, {self.status}, {self.kind})'

    def get(self, name, default=None):
        return (self.fields or {}).get(name, default)


def _claimed_name(b: bytes, start: int, size: int, maximum: int, field_bytes: int) -> Optional[str]:
    """The board's name_valid: 1..max bytes of well-formed UTF-8, no C0/C1 controls or DEL, zero padded."""
    if not 1 <= size <= maximum or not zero(b, start + size, field_bytes - size):
        return None
    text = utf8(bytes(b[start:start + size]))
    if text is None or any(ord(c) < 0x20 or 0x7f <= ord(c) <= 0x9f for c in text):
        return None
    return text


def decode_result(b: bytes) -> Optional[DirectResult]:
    op = _operation(b)
    if op is None or b[6] >= len(STATUSES):
        return None
    status = STATUSES[b[6]]
    if op not in STATUS_OPS.get(status, (op,)):
        return None
    n = len(b)
    if status != 'ok' or n == HEADER:
        if n != HEADER:
            return None
        needs_body = op in (Op.REVIEW, Op.READ, Op.READ_BLOCKED, Op.APPROVAL, Op.RECEIVED, Op.DELIVERY,
                            Op.LOCATION, Op.HEARD, Op.OUTGOING, Op.REQUESTS, Op.START, Op.CONTACTS_ONLY)
        if status == 'ok' and needs_body:
            return None
        return DirectResult(op, status)

    def ok(kind: str, **fields) -> DirectResult:
        return DirectResult(op, 'ok', kind, fields)

    if op == Op.REVIEW:
        binding = _read_binding(b)
        return ok('reviewed', binding=binding) if binding else None
    if op == Op.READ:
        if n < READ_RESULT:
            return None
        name_size = b[HEADER + 2]
        if name_size > PEER_NAME_BYTES or n != READ_RESULT + name_size or b[HEADER + 3] != 0:
            return None
        slot, state = b[HEADER], b[HEADER + 1]
        if state >= len(STATES) or slot >= CONVERSATIONS:
            return None
        gen = u64(b, HEADER + 4)
        peer, scope = bytes(b[HEADER + 12:HEADER + 12 + ID]), bytes(b[HEADER + 12 + ID:READ_RESULT])
        if STATES[state] == 'empty':
            if gen or name_size or nonzero(peer) or nonzero(scope):
                return None
            return ok('conversation', slot=slot, state='empty', generation=0, binding=None, peer_name=None)
        binding = Binding(peer, scope)
        if not binding.valid() or (STATES[state] != 'ended' and (STATES[state] == 'ready') != (gen != 0)):
            return None
        name = None
        if name_size:
            if STATES[state] not in ('accepted', 'ready', 'ended'):
                return None
            name = _claimed_name(b, READ_RESULT, name_size, PEER_NAME_BYTES, name_size)
            if name is None:
                return None
        return ok('conversation', slot=slot, state=STATES[state], generation=gen, binding=binding, peer_name=name)
    if op == Op.READ_BLOCKED:
        if n != HEADER + 4 + ID or not zero(b, HEADER + 1, 3) or b[HEADER] >= BLOCKED:
            return None
        peer = bytes(b[HEADER + 4:])
        return ok('blocked_peer', slot=b[HEADER], peer=peer if nonzero(peer) else None)
    if op == Op.RECEIVED:
        if not RECEIVED_HEADER + 1 <= n <= RECEIVED_HEADER + MAX_TEXT_BYTES or not zero(b, HEADER + 1, 3):
            return None
        slot, gen, sender = b[HEADER], u64(b, HEADER + 4), u32(b, HEADER + 16)
        text = utf8(bytes(b[RECEIVED_HEADER:]))
        if slot >= CONVERSATIONS or gen == 0 or not 0 < sender < TEXT_ID_LIMIT or text is None:
            return None
        return ok('received', slot=slot, generation=gen, serial=u32(b, HEADER + 12), sender_id=sender, text=text)
    if op == Op.DELIVERY:
        if n != TEXT_HEADER or not zero(b, HEADER + 2, 2) or b[HEADER + 1] not in DELIVERY:
            return None
        slot, gen = b[HEADER], u64(b, HEADER + 4)
        if slot >= CONVERSATIONS or gen == 0:
            return None
        return ok('delivery', slot=slot, generation=gen, message_id=u32(b, HEADER + 12), phase=DELIVERY[b[HEADER + 1]])
    if op == Op.LOCATION:
        if n != HEADER + 24 or not zero(b, HEADER + 2, 2) or b[HEADER + 1] not in (1, 2):
            return None
        slot, current = b[HEADER], b[HEADER + 1] == 1
        gen, age, lat, lon = u64(b, HEADER + 4), u32(b, HEADER + 12), i32(b, HEADER + 16), i32(b, HEADER + 20)
        if slot >= CONVERSATIONS or gen == 0 or age >= PIN_REMOVE_SECONDS or current != (age < PIN_STALE_SECONDS) or \
                not -900_000 <= lat <= 900_000 or not -1_800_000 <= lon <= 1_800_000:
            return None
        return ok('location', slot=slot, generation=gen, current=current, age_seconds=age,
                  latitude_e4=lat, longitude_e4=lon)
    if op == Op.APPROVAL:
        if n != HEADER + ATTEMPT_BYTES + 8 + 3 * ID or not zero(b, HEADER + ATTEMPT_BYTES + 1, 3):
            return None
        kind = b[HEADER + ATTEMPT_BYTES]
        remaining = u32(b, HEADER + ATTEMPT_BYTES + 4)
        keys = HEADER + ATTEMPT_BYTES + 8
        attempt = bytes(b[HEADER:HEADER + ATTEMPT_BYTES])
        local, peer, value = bytes(b[keys:keys + ID]), bytes(b[keys + ID:keys + 2 * ID]), bytes(b[keys + 2 * ID:])
        if kind not in APPROVAL_KINDS or not nonzero(attempt) or not nonzero(local) or not nonzero(peer) or \
                local == peer or not 0 < remaining <= APPROVAL_WINDOW_MS:
            return None
        return ok('approval', attempt=attempt, approval_kind=kind, remaining_ms=remaining, local=local, peer=peer,
                  value=value)
    if op == Op.HEARD:
        if n != HEADER + 48 or b[HEADER + 3] != 0 or not zero(b, HEADER + 26, 2):
            return None
        index = b[HEADER]
        salt = HEADER + 4 + PROBE_BYTES
        token = salt + SALT_BYTES
        token_bytes = bytes(b[token:token + TOKEN_BYTES])
        if index >= HEARD_ENTRIES or not nonzero(token_bytes):
            return None
        name = _claimed_name(b, HEADER + 28, b[HEADER + 2], NAME_BYTES, NAME_BYTES)
        if name is None:
            return None
        return ok('heard', index=index, flags=b[HEADER + 1], probe=bytes(b[HEADER + 4:salt]),
                  salt=bytes(b[salt:token]), token=token_bytes, name=name)
    if op == Op.OUTGOING:
        if n != HEADER + 4 or not zero(b, HEADER + 1, 3) or b[HEADER] not in OUTGOING_STATES:
            return None
        return ok('outgoing', state=OUTGOING_STATES[b[HEADER]])
    if op == Op.REQUESTS:
        if n != HEADER + 28 or not zero(b, HEADER + 2, 2) or not zero(b, HEADER + 12 + REQUEST_NAME_BYTES, 3):
            return None
        index, rid, remaining = b[HEADER], u32(b, HEADER + 4), u32(b, HEADER + 8)
        if index >= REQUEST_ENTRIES or rid == 0 or remaining > REQUEST_WINDOW_MS:
            return None
        name = _claimed_name(b, HEADER + 12, b[HEADER + 1], REQUEST_NAME_BYTES, REQUEST_NAME_BYTES)
        if name is None:
            return None
        return ok('request', index=index, request_id=rid, remaining_ms=remaining, name=name)
    if op == Op.START:
        if n != HEADER + 32 or b[HEADER + 3] != 0 or b[HEADER + 2] > 1 or b[HEADER] not in (ROLE_START, ROLE_JOIN):
            return None
        code = int.from_bytes(b[HEADER + 4:HEADER + 8], 'little', signed=True)
        remaining = u32(b, HEADER + 8)
        if not CODE_MIN <= code <= CODE_MAX or remaining > PAIRING_WINDOW_MS:
            return None
        is_again = b[HEADER + 2] == 1
        size = b[HEADER + 1]
        if is_again and size == 0 and zero(b, HEADER + 12, NAME_BYTES):
            name = ''
        else:
            name = _claimed_name(b, HEADER + 12, size, NAME_BYTES, NAME_BYTES)
            if name is None:
                return None
        return ok('pairing_start', role=b[HEADER], code=code, remaining_ms=remaining, name=name, again=is_again)
    if op == Op.CONTACTS_ONLY:
        if n != HEADER + 4 or not zero(b, HEADER + 1, 3) or b[HEADER] > 1:
            return None
        return ok('contacts_only', on=b[HEADER] == 1)
    return None
