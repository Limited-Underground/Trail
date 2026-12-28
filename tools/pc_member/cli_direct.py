"""Shell commands for direct chats and this PC's test position. Arguments are never logged (codes, positions)."""
from __future__ import annotations

from . import codec_direct as d
from .cli import command, extension
from .direct import DirectClient
from .location import SHARE_REFUSED, LocationClient, parse_degrees, sharing_words
from .session import MemberSession, SessionError


def client(member: MemberSession) -> DirectClient:
    return extension(member, 'direct', lambda: DirectClient(member))


def locator(member: MemberSession) -> LocationClient:
    return extension(member, 'location', lambda: LocationClient(member))


async def _chat(member: MemberSession, ref: str):
    chats = client(member)
    if not chats.chats:
        await chats.refresh()
    return chats.find(ref)


def _say(text: str) -> None:
    print(f'  {text}')


def _ready(chat) -> None:
    print(f'  chat ready in slot {chat.slot} with {chat.label()}, {chat.device_id}')


@command('chats', 'chats                      list direct chats')
async def _chats(member, _args):
    found = await client(member).refresh()
    if not found:
        print('  no chats')
    for c in found:
        print(f'  [{c.slot}] {c.label():<20} {c.device_id}  {c.state}')


@command('chat-start', 'chat-start                 start a chat: say the code shown to the other person')
async def _start(member, _args):
    code = DirectClient.new_code()
    print(f'  code {code // 1000:03d} {code % 1000:03d}')
    _ready(await client(member).by_code(d.ROLE_START, code, say=_say))


@command('chat-join', 'chat-join CODE             join a chat by the other person\'s six-digit code')
async def _join(member, args):
    code = ''.join(args)  # "123 456" as shown, or in one piece
    if len(code) != 6 or not code.isdigit():
        raise SessionError('usage: chat-join CODE (six digits)')
    _ready(await client(member).by_code(d.ROLE_JOIN, int(code), say=_say))


@command('chat-requests', 'chat-requests              chat requests from people nearby')
async def _requests(member, _args):
    found = await client(member).requests()
    if not found:
        print('  no requests')
    for request_id, name, remaining in found:
        print(f'  {request_id}  {name}  ({remaining // 1000} s left)')


@command('chat-answer', 'chat-answer ID             accept a request from someone nearby')
async def _answer(member, args):
    if len(args) != 1 or not args[0].isdigit():
        raise SessionError('usage: chat-answer ID  (ID from chat-requests)')
    _ready(await client(member).answer_request(int(args[0]), say=_say))


@command('chat-send', 'chat-send CHAT TEXT        send a text (up to 86 bytes)')
async def _send(member, args):
    if len(args) < 2:
        raise SessionError('usage: chat-send CHAT TEXT')
    chats = client(member)
    sent = await chats.send(await _chat(member, args[0]), ' '.join(args[1:]))
    print(f'  #{sent.message_id}: {chats.words(sent)}')


@command('chat-read', 'chat-read                  show new texts in every Ready chat')
async def _read(member, _args):
    if not await read_all(member):
        print('  nothing new')


async def read_all(member: MemberSession) -> int:
    chats = client(member)
    if not chats.chats:
        await chats.refresh()
    count = 0
    for chat in [c for c in chats.chats if c.ready]:
        for text in await chats.receive(chat):
            print(f'  [{chat.label()}] {text}')
            count += 1
    return count


@command('chat-delivery', 'chat-delivery              delivery of the texts this tool sent in chats')
async def _delivery(member, _args):
    chats = client(member)
    if not chats.sent:
        print('  nothing sent yet')
    for chat in [c for c in chats.chats if c.ready]:
        await chats.pump(chat)
    for s in chats.sent:
        print(f'  #{s.message_id} "{s.text}": {chats.words(s)}')


@command('chat-end', 'chat-end CHAT              end a chat')
async def _end(member, args):
    await client(member).end(await _chat(member, args[0] if args else ''))
    print('  ended')


@command('chat-block', 'chat-block CHAT            block the other person')
async def _block(member, args):
    await client(member).block(await _chat(member, args[0] if args else ''))
    print('  blocked')


@command('chat-share', 'chat-share CHAT [on|off]   location sharing in a chat: show it, or turn it on or off')
async def _share(member, args):
    if not args or (len(args) > 1 and args[1] not in ('on', 'off')):
        raise SessionError('usage: chat-share CHAT [on|off]')
    chat, where = await _chat(member, args[0]), locator(member)
    if len(args) > 1:
        if args[1] == 'on' and not chat.ready:
            raise SessionError('the chat is not ready yet')
        if (await where.direct_share(chat.binding.scope, chat.generation, args[1] == 'on')).status != 'ok':
            raise SessionError(SHARE_REFUSED)
    print(f'  {sharing_words(await where.direct_state(chat.binding.scope, chat.generation))}')


@command('chat-where', 'chat-where CHAT            the other person\'s shared position (screen only)')
async def _where(member, args):
    found = await client(member).peer_location(await _chat(member, args[0] if args else ''))
    if found is None:
        print('  no shared position')
    else:
        state = 'current' if found['current'] else 'old'
        print(f'  {found["lat"]:.4f}, {found["lon"]:.4f}  ({state}, {found["age_seconds"]} s)')


@command('position', 'position LAT LON | off     this PC\'s fixed test position, sent every 5 s')
async def _position(member, args):
    where = locator(member)
    if args and args[0] == 'off':
        where.position = None
        member._log.write('test_position', on=False)
        print('  stopped')
        return
    if len(args) != 2:
        raise SessionError('usage: position LAT LON  (degrees)  or  position off')
    where.position = parse_degrees(args[0], args[1])
    member._log.write('test_position', on=True)
    reply = await where.send_position()
    print(f'  sent: {reply.status}; it goes every 5 s while `listen on` runs')


async def poll_once(member: MemberSession) -> None:
    """One background round: the test position, new chat texts, delivery, and new requests."""
    await locator(member).tick()
    chats = client(member)
    before = {s.message_id: chats.words(s) for s in chats.sent}
    await read_all(member)
    for chat in [c for c in chats.chats if c.ready]:
        await chats.pump(chat)
    for s in chats.sent:
        if chats.words(s) != before.get(s.message_id):
            print(f'  #{s.message_id} "{s.text}": {chats.words(s)}')
    seen = member.__dict__.setdefault('extensions', {}).setdefault('requests_seen', set())
    for request_id, name, _remaining in await chats.requests():
        if request_id not in seen:
            seen.add(request_id)
            print(f'  chat request {request_id} from {name}: `chat-answer {request_id}`')
