"""Direct chats, as the app drives them (BleDirectSession in V1DirectChat.kt, V1DirectConversations.kt).

Starting by code: the starter sends Begin(START, a random six-digit code) and says the code; the joiner sends
Begin(JOIN, code). Both then poll Review each second. Review names the other board (its Device ID), and the person
accepts. That tap is the only confirmation: Accept(binding), then Finish(binding) each second until OK, then read
the slots until the chat is Ready. The tool's `chat-start` and `chat-join` stand in for that tap: they show the
Device ID and accept, unless asked to wait for `chat-accept`.
"""
from __future__ import annotations

import asyncio
import secrets
from dataclasses import dataclass, field
from typing import Optional

from . import codec_direct as d
from .codec import ConfigKind
from .session import MemberSession, SessionError

POLL_S = 1.0
SETTLE_S = 120.0
TEXT_ID_MAX = d.TEXT_ID_LIMIT - 1
SEEN_PER_CHAT = 256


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
    slot: int
    generation: int
    message_id: int
    text: str
    phase: Optional[str] = None


@dataclass
class _Cursor:
    generation: int = 0
    after: int = 0
    seen: list = field(default_factory=list)
    to_collect: list = field(default_factory=list)


class DirectClient:
    def __init__(self, session: MemberSession):
        self.session = session
        self.chats: list = []
        self.sent: list = []
        self.pending_review: Optional[d.Binding] = None
        self._next_id = secrets.randbelow(TEXT_ID_MAX) + 1
        self._cursors: dict = {}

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
            if r.status == 'ok' and r.get('state') != 'empty':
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

    async def begin(self, role: int, code: int, people_nearby: bool = False) -> None:
        r = await self._ask(d.begin(role, code, people_nearby))
        if r.status not in ('ok', 'busy'):
            raise SessionError(f'begin: {r.status}')
        self.log.write('chat_begin', role='start' if role == d.ROLE_START else 'join', people_nearby=people_nearby)

    async def wait_review(self, wait_s: float = 180.0) -> d.Binding:
        loop = asyncio.get_running_loop()
        end = loop.time() + wait_s
        while loop.time() < end:
            r = await self._ask(d.review())
            if r.status == 'ok':
                binding = r.get('binding')
                self.pending_review = binding
                self.log.write('chat_review', peer_device_id=binding.peer_device_id())
                return binding
            if r.status == 'refused':
                raise SessionError('the attempt ended (not connected)')
            if r.status != 'busy':
                raise SessionError(f'review: {r.status}')
            await asyncio.sleep(POLL_S)
        raise SessionError('no other board answered in time')

    async def accept(self, binding: Optional[d.Binding] = None, wait_s: float = 120.0) -> Chat:
        binding = binding or self.pending_review
        if binding is None:
            raise SessionError('no chat waiting for review')
        r = await self._ask(d.accept(binding))
        if r.status != 'ok':
            raise SessionError(f'accept: {r.status}')
        self.pending_review = None
        loop = asyncio.get_running_loop()
        end = loop.time() + wait_s
        while True:
            r = await self._ask(d.finish(binding))
            if r.status == 'ok':
                break
            if r.status == 'refused':
                raise SessionError('the other side did not connect')
            if r.status != 'busy':
                raise SessionError(f'finish: {r.status}')
            if loop.time() > end:
                raise SessionError('the chat did not finish in time')
            await asyncio.sleep(POLL_S)
        self.log.write('chat_connected', peer_device_id=binding.peer_device_id())
        end = loop.time() + SETTLE_S
        while True:
            await self.refresh()
            chat = self._by_binding(binding)
            if chat is not None and chat.ready:
                return chat
            if loop.time() > end:
                raise SessionError('the board has not listed the chat as Ready')
            await asyncio.sleep(POLL_S)

    async def decline(self) -> None:
        r = await self._ask(d.decline())
        self.pending_review = None
        if r.status != 'ok':
            raise SessionError(f'decline: {r.status}')

    async def requests(self) -> list:
        """Chat requests from people nearby: indexes 0, 1, 2 until the first that is not a request."""
        out = []
        for index in range(d.REQUEST_ENTRIES):
            r = await self._ask(d.read_request(index))
            if r.status != 'ok' or r.kind != 'request':
                break
            out.append((r.get('request_id'), r.get('name'), r.get('remaining_ms')))
        return out

    async def answer_request(self, request_id: int, wait_s: float = 120.0) -> d.Binding:
        """Accept a request, wait for the board's pairing start, then Begin as it says (people nearby)."""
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
                await self.begin(s.get('role'), s.get('code'), people_nearby=True)
                return await self.wait_review(wait_s)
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

    async def send(self, chat: Chat, text: str) -> SentText:
        if not chat.ready:
            raise SessionError('the chat is not Ready')
        if len(text.encode('utf-8')) > d.SEND_TEXT_BYTES:
            raise SessionError(f'a text is at most {d.SEND_TEXT_BYTES} bytes')
        sent = SentText(chat.slot, chat.generation, self._take_id(), text)
        r = await self._ask(d.send(chat.slot, chat.generation, sent.message_id, text))
        if r.status == 'stale':
            await self.refresh()
            raise SessionError('the chat changed; send again')
        if r.status != 'ok':
            raise SessionError(f'send: {r.status}')
        sent.phase = 'queued'
        self.sent.append(sent)
        self.log.write('direct_text_sent', peer_device_id=chat.device_id, number=sent.message_id, text=text)
        return sent

    async def delivery(self, sent: SentText) -> Optional[str]:
        r = await self._ask(d.poll_delivery(sent.slot, sent.generation, sent.message_id))
        if r.status == 'ok':
            order = ('queued', 'unconfirmed', 'failed', 'delivered', 'collected')
            phase = r.get('phase')
            if sent.phase is None or order.index(phase) > order.index(sent.phase):
                sent.phase = phase
                self.log.write('direct_delivery', number=sent.message_id, phase=phase)
        elif r.status == 'stale':
            await self.refresh()
        return sent.phase

    async def receive(self, chat: Chat) -> list:
        """New texts in a chat. Repeats are dropped by the sender's id; each one is reported collected."""
        cursor = self._cursors.setdefault(chat.binding, _Cursor())
        if cursor.generation != chat.generation:
            cursor.generation, cursor.after = chat.generation, 0
        out = []
        while True:
            r = await self._ask(d.poll_received(chat.slot, chat.generation, cursor.after))
            if r.status == 'stale':
                await self.refresh()
                break
            if r.status != 'ok':
                break
            cursor.after = max(cursor.after, r.get('serial'))
            sender_id = r.get('sender_id')
            if sender_id not in cursor.seen:
                cursor.seen.append(sender_id)
                del cursor.seen[:-SEEN_PER_CHAT]
                out.append(r.get('text'))
                self.log.write('direct_text_received', peer_device_id=chat.device_id, number=sender_id,
                               text=r.get('text'))
            if sender_id not in cursor.to_collect:
                cursor.to_collect.append(sender_id)
        for sender_id in list(cursor.to_collect):
            c = await self._ask(d.collected(chat.slot, chat.generation, sender_id))
            if c.status == 'ok':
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
