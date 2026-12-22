"""Shell commands for direct chats and this PC's test position. Arguments are never logged (codes, positions)."""
from __future__ import annotations

from . import codec_direct as d
from .cli import command, extension
from .direct import DirectClient
from .location import LocationClient, parse_degrees
from .session import MemberSession, SessionError

FINAL_PHASES = ('collected', 'failed')


def client(member: MemberSession) -> DirectClient:
    return extension(member, 'direct', lambda: DirectClient(member))


def locator(member: MemberSession) -> LocationClient:
    return extension(member, 'location', lambda: LocationClient(member))


async def _chat(member: MemberSession, ref: str):
    chats = client(member)
    if not chats.chats:
        await chats.refresh()
    return chats.find(ref)


def _show_binding(binding: d.Binding) -> None:
    print(f'  the other board is {binding.peer_device_id()}')


async def _review_then_accept(member, args) -> None:
    chats = client(member)
    binding = await chats.wait_review()
    _show_binding(binding)
    if 'wait' in args:
        print('  check the Device ID, then `chat-accept` (or `chat-decline`)')
        return
    chat = await chats.accept(binding)
    print(f'  chat ready in slot {chat.slot} with {chat.label()}')


@command('chats', 'chats                      list direct chats')
async def _chats(member, _args):
    found = await client(member).refresh()
    if not found:
        print('  no chats')
    for c in found:
        print(f'  [{c.slot}] {c.label():<20} {c.device_id}  {c.state}')


@command('chat-start', 'chat-start [wait]          start a chat: say the code shown to the other person')
async def _start(member, args):
    code = DirectClient.new_code()
    await client(member).begin(d.ROLE_START, code)
    print(f'  code {code // 1000:03d} {code % 1000:03d}')
    await _review_then_accept(member, args)


@command('chat-join', 'chat-join CODE [wait]      join a chat by the other person\'s six-digit code')
async def _join(member, args):
    if len(args) >= 2 and len(args[0]) == 3 and len(args[1]) == 3:
        code, rest = args[0] + args[1], args[2:]  # "123 456" as shown
    else:
        code, rest = (args[0], args[1:]) if args else ('', [])
    if len(code) != 6 or not code.isdigit():
        raise SessionError('usage: chat-join CODE (six digits)')
    await client(member).begin(d.ROLE_JOIN, int(code))
    await _review_then_accept(member, rest)


@command('chat-accept', 'chat-accept                accept the chat waiting for review')
async def _accept(member, _args):
    chat = await client(member).accept()
    print(f'  chat ready in slot {chat.slot} with {chat.label()}')


@command('chat-decline', 'chat-decline               decline the chat waiting for review')
async def _decline(member, _args):
    await client(member).decline()
    print('  declined')


@command('chat-requests', 'chat-requests              chat requests from people nearby')
async def _requests(member, _args):
    found = await client(member).requests()
    if not found:
        print('  no requests')
    for request_id, name, remaining in found:
        print(f'  {request_id}  {name}  ({remaining // 1000} s left)')


@command('chat-answer', 'chat-answer ID [wait]      accept a request from someone nearby')
async def _answer(member, args):
    if not args or not args[0].isdigit():
        raise SessionError('usage: chat-answer ID [wait]  (ID from chat-requests)')
    chats = client(member)
    binding = await chats.answer_request(int(args[0]))
    _show_binding(binding)
    if 'wait' in args[1:]:
        print('  check the Device ID, then `chat-accept` (or `chat-decline`)')
        return
    chat = await chats.accept(binding)
    print(f'  chat ready in slot {chat.slot} with {chat.label()}')


@command('chat-send', 'chat-send CHAT TEXT        send a text (up to 86 bytes)')
async def _send(member, args):
    if len(args) < 2:
        raise SessionError('usage: chat-send CHAT TEXT')
    sent = await client(member).send(await _chat(member, args[0]), ' '.join(args[1:]))
    print(f'  sent as #{sent.message_id}: {sent.phase}')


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
    for s in chats.sent:
        phase = s.phase if s.phase in FINAL_PHASES else await chats.delivery(s)
        print(f'  #{s.message_id} "{s.text}": {phase}')


@command('chat-end', 'chat-end CHAT              end a chat')
async def _end(member, args):
    await client(member).end(await _chat(member, args[0] if args else ''))
    print('  ended')


@command('chat-block', 'chat-block CHAT            block the other person')
async def _block(member, args):
    chats = client(member)
    if args and args[0] == 'pending' and chats.pending_review is not None:
        r = await chats._ask(d.block(chats.pending_review))
        chats.pending_review = None
        print(f'  {r.status}')
        return
    await chats.block(await _chat(member, args[0] if args else ''))
    print('  blocked')


@command('chat-share', 'chat-share CHAT on|off     location sharing in a chat')
async def _share(member, args):
    if len(args) < 2 or args[1] not in ('on', 'off'):
        raise SessionError('usage: chat-share CHAT on|off')
    chat = await _chat(member, args[0])
    if args[1] == 'on' and not chat.ready:
        raise SessionError('the chat is not Ready')
    reply = await locator(member).direct_share(chat.binding.scope, chat.generation, args[1] == 'on')
    print(f'  {reply.status}')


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
    await read_all(member)
    for s in chats.sent:
        if s.phase not in FINAL_PHASES:
            before = s.phase
            phase = await chats.delivery(s)
            if phase != before:
                print(f'  #{s.message_id} "{s.text}": {phase}')
    seen = member.__dict__.setdefault('extensions', {}).setdefault('requests_seen', set())
    for request_id, name, _remaining in await chats.requests():
        if request_id not in seen:
            seen.add(request_id)
            print(f'  chat request {request_id} from {name}: `chat-answer {request_id}`')
