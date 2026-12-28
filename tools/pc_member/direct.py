"""Direct chats, as the app drives them (BleDirectSession in V1DirectChat.kt, V1DirectConversations.kt).

Starting by code: the starter sends Begin(START, a random six-digit code) and says the code; the joiner sends
Begin(JOIN, code). Both then poll Review each second. The two boards prove the code to each other (I-539), so once
Review names the other board nobody has to confirm anything: Accept(binding), then Finish(binding) each second until
OK, then read the slots until the chat is Ready.

Texts (D-428): one text per chat is on its way, the others wait here in the order written. A text goes again with the
same number until the other phone has it, so it shows there once.
"""
from __future__ import annotations

import asyncio
import secrets
import time
from dataclasses import dataclass, field
from typing import Callable, Optional

from . import codec_direct as d
from .codec import FEATURE_CODE_PROOF, ConfigKind
from .session import MemberSession, SessionError

POLL_S = 1.0
SETTLE_S = 120.0
TEXT_ID_MAX = d.TEXT_ID_LIMIT - 1
SEEN_PER_CHAT = 256
NO_DEVICE_YET_S = 60.0
QUEUE_LIMIT = 10  # texts waiting behind the one on its way
RESEND_FIRST_S, RESEND_DELIVERED_S, RESEND_MAX_S, RESEND_WINDOW_S = 60.0, 300.0, 1800.0, 24 * 3600.0
REPEAT_GAP_S = 20.0  # between repeats in different chats
RECEIPT_GRACE_S = 30.0
BUSY_RETRY_S = 5.0
NO_ANSWER_S = 60.0

# The app's words (V1DirectChatRules.outcomeText) for how a start ended.
_NOT_CONNECTED = "The devices couldn't connect. Keep them close and start again with a new code."
_ENDED_EARLY = 'No chat was started. The code ran out of time or the other person stopped. Start again with a new code.'
_STILL_ENDING = 'Your earlier chat with this device is still ending. Try again in a moment.'
NEEDS_UPDATE = 'Your device needs an update to chat by code. No chat was started.'
OUTCOMES = {
    'declined': 'They declined. No chat was started.',
    'blocked': 'No chat was started. That device is blocked.',
    'full': 'Your device already has 8 chats. End one before starting another.',
    'expired': 'The code ran out of time. Start again with a new code.',
    'stale': 'The other device changed. Start again with a new code.',
    'refused': "Your device couldn't start a chat. A device paired with another device by \"Pair two boards\" can't "
               'start chats.',
    'unavailable': "Your device isn't ready for chats. Check it is connected and try again.",
    'wrong_code': "The codes didn't match. No chat was started. Start again with a new code.",
    'other_needs_update': 'The other device needs an update to chat by code. No chat was started.',
    'try_later': 'Too many wrong codes. Try a code again in 30 minutes, or use Add a person.',
}
STATE_WORDS = {'ready': 'Connected', 'accepted': 'Setting up a secure connection. This can take up to 2 minutes.',
               'waiting_for_peer': 'Not finished. End it or start again.', 'ending': 'Ending this chat.'}


@dataclass
class Chat:
    slot: int
    state: str
    generation: int
    binding: Optional[d.Binding]
    peer_name: Optional[str]

    @property
    def ready(self) -> bool:
        return self.state == 'ready' and self.generation != 0

    @property
    def device_id(self) -> str:
        return self.binding.peer_device_id() if self.binding else ''

    def label(self) -> str:
        return self.peer_name or self.device_id or f'slot {self.slot}'


@dataclass
class SentText:
    """One text this PC wrote in a chat, and what is known about it (V1DirectMessage)."""
    peer: str  # the other device's Device ID: a chat started again goes on with the same texts
    message_id: int
    text: str
    phase: Optional[str] = None
    generation: int = 0
    here: bool = True  # the board never took it yet
    missed: bool = False  # no answer from the other device since it last failed
    held_since: Optional[float] = None  # the board was too busy to take it
    taken_at: Optional[float] = None
    first_at: Optional[float] = None
    issued_at: float = float('-inf')
    next_at: float = 0.0
    attempts: int = 0

    @property
    def done(self) -> bool:
        return self.phase == 'collected'

    def words(self, queued: bool = False) -> str:
        """The app's words (V1DirectChatRules.delivery)."""
        if self.done:
            return 'Delivered'
        if queued:
            return 'Queued'
        if self.phase == 'queued' and self.missed:
            return 'Failed sending. Retrying.'
        if self.phase in ('failed', 'unconfirmed') and not (self.held_since is not None and not self.missed):
            return 'Failed sending. Will retry.'
        return 'Sending\u2026'


@dataclass
class _Cursor:
    generation: int = 0
    after: int = 0
    seen: list = field(default_factory=list)
    to_collect: list = field(default_factory=list)
    pause_until: float = 0.0


class _RanOut(SessionError):
    """No other board in time."""


class DirectClient:
    def __init__(self, session: MemberSession):
        self.session = session
        self.chats: list = []
        self.sent: list = []
        self._next_id = secrets.randbelow(TEXT_ID_MAX) + 1
        self._cursors: dict = {}
        self._last_repeat = float('-inf')
        self._repeat_now: set = set()
        self.clock: Callable[[], float] = time.monotonic

    def adopt(self, old: 'DirectClient') -> None:
        """Go on with the texts of an earlier connection to the same board (kept in memory only)."""
        self.sent, self._cursors, self._next_id = old.sent, old._cursors, old._next_id

    @property
    def log(self):
        return self.session._log

    async def _ask(self, payload: Optional[bytes]) -> d.DirectResult:
        if payload is None:
            raise SessionError('the request does not encode (a value is out of range)')
        operation = payload[5]
        reply = d.decode_result(await self.session.request(ConfigKind.DIRECT_REQUEST, payload))
        if reply is None or reply.operation != operation:
            raise SessionError(f'malformed reply to {d.Op.NAMES[operation]}')
        if operation not in (d.Op.REVIEW, d.Op.FINISH, d.Op.RECEIVED, d.Op.DELIVERY, d.Op.REQUESTS, d.Op.START,
                             d.Op.READ, d.Op.LOCATION):
            self.log.write('direct_reply', operation=d.Op.NAMES[operation], status=reply.status)
        return reply

    # ------------------------------------------------------------ slots

    async def refresh(self) -> list:
        chats = []
        for slot in range(d.CONVERSATIONS):
            r = await self._ask(d.read(slot))
            if r.status == 'ok' and r.get('state') not in ('empty', 'ended'):
                chats.append(Chat(slot, r.get('state'), r.get('generation'), r.get('binding'), r.get('peer_name')))
        self.chats = chats
        self.log.write('chats', count=len(chats), states=[c.state for c in chats],
                       device_ids=[c.device_id for c in chats])
        return chats

    def find(self, ref: str) -> Chat:
        ref = ref.strip()
        flat = ref.replace(' ', '').upper()
        matches = [c for c in self.chats if (ref.isdigit() and len(ref) == 1 and c.slot == int(ref)) or
                   (c.peer_name and c.peer_name.lower().startswith(ref.lower())) or
                   (len(flat) >= 4 and c.device_id.replace(' ', '').startswith(flat))]
        if len(matches) != 1:
            raise SessionError(f'no single chat matches "{ref}"; list them with `chats`')
        return matches[0]

    def _by_binding(self, binding: d.Binding) -> Optional[Chat]:
        return next((c for c in self.chats if c.binding == binding), None)

    # ------------------------------------------------------------ starting

    @staticmethod
    def new_code() -> int:
        return 100_000 + secrets.randbelow(900_000)

    async def by_code(self, role: int, code: int, wait_s: float = 180.0,
                      say: Callable[[str], None] = lambda text: None) -> Chat:
        """Start (or join) a chat by code and follow it until it is Ready. Stopping it tells the board."""
        if not self.session.has(FEATURE_CODE_PROOF):
            raise SessionError(NEEDS_UPDATE)  # a board that cannot prove the code is not asked (I-539)
        return await self._connect(role, code, False, wait_s, say)

    async def _connect(self, role: int, code: int, people_nearby: bool, wait_s: float, say) -> Chat:
        try:
            r = await self._ask(d.begin(role, code, people_nearby))
            if r.status not in ('ok', 'busy'):
                raise SessionError(OUTCOMES.get(r.status, OUTCOMES['refused']))
            self.log.write('chat_begin', role='start' if role == d.ROLE_START else 'join',
                           people_nearby=people_nearby)
            binding = await self._wait_review(wait_s, None if people_nearby else say)
            say('Setting up a secure connection. This can take up to 2 minutes.')
            return await self._accept(binding)
        except (asyncio.CancelledError, _RanOut):
            await self._abandon()
            raise

    async def _abandon(self) -> None:
        """The person stopped, or time ran out: the board must not go on by itself."""
        try:
            await self._ask(d.decline())
        except (SessionError, OSError):
            self.log.write('chat_decline_failed')

    async def _wait_review(self, wait_s: float, say) -> d.Binding:
        loop = asyncio.get_running_loop()
        start = loop.time()
        while loop.time() < start + wait_s:
            r = await self._ask(d.review())
            if r.status == 'ok':
                binding = r.get('binding')
                self.log.write('chat_review', peer_device_id=binding.peer_device_id())
                return binding
            if r.status != 'busy':
                raise SessionError(_NOT_CONNECTED if r.status == 'refused' else OUTCOMES[r.status])
            if say is not None and loop.time() - start >= NO_DEVICE_YET_S:
                say('No device with this code found yet. Check the code.')
                say = None
            await asyncio.sleep(POLL_S)
        raise _RanOut(OUTCOMES['expired'])

    async def _accept(self, binding: d.Binding, wait_s: float = 120.0) -> Chat:
        r = await self._ask(d.accept(binding))
        if r.status != 'ok':
            raise SessionError(await self._refused(r.status, binding))
        loop = asyncio.get_running_loop()
        end = loop.time() + wait_s
        while True:
            r = await self._ask(d.finish(binding))
            if r.status == 'ok':
                break
            if r.status == 'refused':
                raise SessionError(_NOT_CONNECTED)
            if r.status != 'busy':
                raise SessionError(await self._refused(r.status, binding))
            if loop.time() > end:
                raise _RanOut(_NOT_CONNECTED)
            await asyncio.sleep(POLL_S)
        self.log.write('chat_connected', peer_device_id=binding.peer_device_id())
        end = loop.time() + SETTLE_S
        while True:
            await self.refresh()
            chat = self._by_binding(binding)
            if chat is not None and chat.ready:
                return chat
            if loop.time() > end:
                raise SessionError('Chat started. It opens for typing once both devices have a secure connection.')
            await asyncio.sleep(POLL_S)

    async def _refused(self, status: str, binding: d.Binding) -> str:
        if status == 'refused':
            return _ENDED_EARLY
        if status == 'stale':
            await self.refresh()
            if any(c.state == 'ending' and c.binding.peer == binding.peer for c in self.chats):
                return _STILL_ENDING
        return OUTCOMES.get(status, _NOT_CONNECTED)

    async def requests(self) -> list:
        """Chat requests from people nearby: indexes 0, 1, 2 until the first that is not a request."""
        out = []
        for index in range(d.REQUEST_ENTRIES):
            r = await self._ask(d.read_request(index))
            if r.status != 'ok' or r.kind != 'request':
                break
            out.append((r.get('request_id'), r.get('name'), r.get('remaining_ms')))
        return out

    async def answer_request(self, request_id: int, wait_s: float = 120.0,
                             say: Callable[[str], None] = lambda text: None) -> Chat:
        """Accept a request, wait for the board's pairing start, then connect as it says (people nearby)."""
        r = await self._ask(d.answer(request_id, d.ANSWER_ACCEPT))
        if r.status in ('stale', 'expired'):
            raise SessionError('that request has ended')
        if r.status == 'busy':
            raise SessionError('another chat is still starting')
        if r.status != 'ok':
            raise SessionError(f'answer: {r.status}')
        loop = asyncio.get_running_loop()
        end = loop.time() + wait_s
        while loop.time() < end:
            s = await self._ask(d.read_start())
            if s.status == 'ok' and s.get('role') != d.ROLE_START:
                return await self._connect(s.get('role'), s.get('code'), True, wait_s, say)
            await asyncio.sleep(POLL_S)
        raise SessionError('the board did not start the chat in time')

    # ------------------------------------------------------------ ending

    async def end(self, chat: Chat) -> None:
        r = await self._ask(d.end(chat.binding))
        if r.status != 'ok':
            raise SessionError(f'end: {r.status}')
        self.log.write('chat_ended', peer_device_id=chat.device_id)
        await self.refresh()

    async def block(self, chat: Chat) -> None:
        r = await self._ask(d.block(chat.binding))
        if r.status != 'ok':
            raise SessionError(f'block: {r.status}')
        self.log.write('chat_blocked', peer_device_id=chat.device_id)
        await self.refresh()

    # ------------------------------------------------------------ texts

    def _take_id(self) -> int:
        message_id = self._next_id
        self._next_id = 1 if self._next_id >= TEXT_ID_MAX else self._next_id + 1
        return message_id

    def _waiting(self, peer: str) -> list:
        """The chat's texts still to arrive, oldest first: the first is on its way, the others are queued."""
        return [s for s in self.sent if s.peer == peer and not s.done]

    def words(self, sent: SentText) -> str:
        return sent.words(queued=not sent.done and self._waiting(sent.peer)[0] is not sent)

    async def send(self, chat: Chat, text: str) -> SentText:
        """Keep a text for the chat; it goes now if no other is on its way."""
        if not chat.ready:
            raise SessionError("Not sent: this chat isn't ready yet.")
        if not text.strip():
            raise SessionError('Enter a message before sending.')
        if len(text.encode('utf-8')) > d.SEND_TEXT_BYTES:
            raise SessionError('Shorten your message before sending.')
        if len(self._waiting(chat.device_id)) > QUEUE_LIMIT:
            raise SessionError('Queue is full')
        sent = SentText(chat.device_id, self._take_id(), text)
        self.sent.append(sent)
        self.log.write('direct_text_written', peer_device_id=chat.device_id, number=sent.message_id, text=text)
        self._due_now(chat.device_id)
        await self.pump(chat)
        return sent

    def _due_now(self, peer: str) -> None:
        """The other person is there, or this one just wrote: a text that failed goes again now."""
        self._repeat_now.add(peer)
        for s in self._waiting(peer):
            if s.phase in ('failed', 'unconfirmed'):
                s.next_at, s.attempts = min(s.next_at, self.clock()), 0

    def _heard(self, chat: Chat) -> None:
        """A text came in: what failed goes again, and a text whose receipt never came asks for it again."""
        self._due_now(chat.device_id)
        waiting = self._waiting(chat.device_id)
        if waiting and waiting[0].phase == 'delivered' and self.clock() - waiting[0].issued_at >= RECEIPT_GRACE_S:
            waiting[0].next_at, waiting[0].attempts = min(waiting[0].next_at, self.clock()), 0

    async def pump(self, chat: Chat) -> None:
        """One round for a Ready chat: ask how far its text got, then send the copy that is due."""
        waiting = self._waiting(chat.device_id)
        if not chat.ready or not waiting:
            return
        s = waiting[0]
        if not s.here and s.generation != chat.generation:
            # New keys (the chat was started again, or a board restarted): the last copy's answer can't come.
            if s.phase in (None, 'queued'):
                s.phase, s.missed = 'unconfirmed', True
            s.next_at, s.generation = self.clock(), chat.generation
        if not s.here and s.phase in (None, 'queued', 'delivered'):
            await self._ask_delivery(chat, s)
            if s.done:
                waiting = waiting[1:]
                if not waiting:
                    return
                s = waiting[0]
        now = self.clock()
        overdue = s.taken_at is not None and now - s.taken_at >= NO_ANSWER_S
        held = s.held_since is not None and now - s.held_since >= NO_ANSWER_S
        if (s.phase == 'queued' and overdue) or (held and s.phase != 'delivered'):
            s.missed = True
        if now < s.next_at or (not s.here and (s.phase is None or (s.phase == 'queued' and not overdue))):
            return
        repeat = not s.here and s.held_since is None
        if repeat and chat.device_id not in self._repeat_now and now - self._last_repeat < REPEAT_GAP_S:
            return
        await self._send_copy(chat, s, now, repeat)

    async def _send_copy(self, chat: Chat, s: SentText, now: float, repeat: bool) -> None:
        r = await self._ask(d.send(chat.slot, chat.generation, s.message_id, s.text))
        if r.status == 'stale':
            await self.refresh()  # the chat changed: the next round uses its new keys
            return
        self._repeat_now.discard(chat.device_id)
        if repeat:
            self._last_repeat = now
        s.first_at = now if s.first_at is None else s.first_at
        s.issued_at, s.generation = now, chat.generation
        if r.status == 'busy':  # still sending an earlier text or receipt: this copy did not go
            s.held_since = now if s.held_since is None else s.held_since
            s.next_at = now + BUSY_RETRY_S
            if s.phase is None:
                s.phase = 'failed'
            return
        if now - s.first_at >= RESEND_WINDOW_S:
            wait = RESEND_MAX_S
        elif s.phase == 'delivered':
            wait = min(RESEND_FIRST_S * 2 ** min(s.attempts, 16), RESEND_DELIVERED_S)
        else:
            wait = RESEND_FIRST_S
        s.attempts, s.next_at, s.held_since = s.attempts + 1, now + wait, None
        if r.status == 'ok':
            s.here = False
            if s.phase != 'queued' or s.taken_at is None:
                s.taken_at = now
            if s.phase != 'delivered':
                s.phase = 'queued'
        elif s.phase is None:
            s.phase = 'failed'
        self.log.write('direct_text_sent', peer_device_id=chat.device_id, number=s.message_id, copy=s.attempts,
                       status=r.status)

    async def _ask_delivery(self, chat: Chat, s: SentText) -> None:
        r = await self._ask(d.poll_delivery(chat.slot, chat.generation, s.message_id))
        if r.status == 'stale':
            await self.refresh()
            return
        if r.status == 'busy':
            return
        phase = r.get('phase') if r.status == 'ok' else 'unconfirmed'  # it has no record of this text
        if phase == s.phase or (s.phase == 'delivered' and phase != 'collected'):
            return
        s.phase = phase
        s.missed = phase in ('failed', 'unconfirmed') or (s.missed and phase == 'queued')
        self.log.write('direct_delivery', number=s.message_id, phase=phase)
        if phase in ('delivered', 'collected'):
            self._due_now(chat.device_id)

    async def receive(self, chat: Chat) -> list:
        """New texts in a chat. Repeats are dropped by the sender's id; each one is reported collected."""
        cursor = self._cursors.setdefault(chat.device_id, _Cursor())
        if cursor.generation != chat.generation:
            cursor.generation, cursor.after, cursor.pause_until = chat.generation, 0, 0.0
        out = []
        heard = False
        while True:
            r = await self._ask(d.poll_received(chat.slot, chat.generation, cursor.after))
            if r.status == 'stale':
                await self.refresh()
                break
            if r.status != 'ok':
                break
            cursor.after = max(cursor.after, r.get('serial'))
            heard = True
            sender_id = r.get('sender_id')
            if not sender_id or sender_id not in cursor.seen:
                cursor.seen.append(sender_id)
                del cursor.seen[:-SEEN_PER_CHAT]
                out.append(r.get('text'))
                self.log.write('direct_text_received', peer_device_id=chat.device_id, number=sender_id,
                               text=r.get('text'))
            if sender_id and sender_id not in cursor.to_collect:
                cursor.to_collect.append(sender_id)
        if heard:
            self._heard(chat)
        for sender_id in list(cursor.to_collect):
            if self.clock() < cursor.pause_until:
                break
            c = await self._ask(d.collected(chat.slot, chat.generation, sender_id))
            if c.status == 'busy':
                cursor.pause_until = self.clock() + BUSY_RETRY_S
                break
            cursor.to_collect.remove(sender_id)
        return out

    async def peer_location(self, chat: Chat) -> Optional[dict]:
        """The other side's shared position, if any. Shown on screen by the caller; never logged."""
        r = await self._ask(d.poll_location(chat.slot, chat.generation))
        if r.status != 'ok':
            return None
        self.log.write('direct_peer_location', peer_device_id=chat.device_id, current=r.get('current'),
                       age_seconds=r.get('age_seconds'))
        return {'current': r.get('current'), 'age_seconds': r.get('age_seconds'),
                'lat': r.get('latitude_e4') / 10_000, 'lon': r.get('longitude_e4') / 10_000}
