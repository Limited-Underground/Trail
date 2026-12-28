"""Command line for the PC member tool.

    python tools/pc_member scan
    python tools/pc_member pair board-c --code K7M2QX     (board shows the setup code; you type its passkey)
    python tools/pc_member status board-c
    python tools/pc_member shell board-c                   (stay connected; type `help`)
    python tools/pc_member run board-c steps.txt           (the shell's commands, one per line)
    python tools/pc_member gui                             (the test page in the browser)

Every command and event goes to D:\\LimitedUnderground\\Build\\pc-member\\<label>-<time>.jsonl.
"""
from __future__ import annotations

import argparse
import asyncio
import shlex
import sys
from dataclasses import asdict
from typing import Awaitable, Callable, Optional

from .boards import BoardBook, open_board
from .eventlog import EventLog
from .session import MemberSession, SessionError
from .version import version

Command = Callable[[MemberSession, list[str]], Awaitable[None]]
COMMANDS: dict[str, tuple[Command, str]] = {}


def command(name: str, usage: str):
    def register(fn: Command) -> Command:
        COMMANDS[name] = (fn, usage)
        return fn
    return register


def extension(member: MemberSession, name: str, make: Callable[[], object]):
    """Per-session helpers (groups, direct chats) kept on the session for the shell's lifetime."""
    store = member.__dict__.setdefault('extensions', {})
    if name not in store:
        store[name] = make()
    return store[name]


def show(record) -> None:
    items = asdict(record) if hasattr(record, '__dataclass_fields__') else dict(record)
    width = max((len(k) for k in items), default=0)
    for key, value in items.items():
        print(f'  {key:<{width}}  {"-" if value is None else value}')


@command('status', 'status                     name, battery, GPS, firmware version, radio')
async def _status(member: MemberSession, _args: list[str]) -> None:
    show(await member.status())


@command('public-name', 'public-name NAME [hidden]  set the name other people see')
async def _public_name(member: MemberSession, args: list[str]) -> None:
    if not args:
        raise SessionError('usage: public-name NAME [hidden]')
    visible = not (len(args) > 1 and args[-1] == 'hidden')
    name = ' '.join(args[:-1] if not visible else args)
    reply = await member.set_public_name(name, visible)
    print('  applied' if reply.kind == 0x82 else f'  not applied (kind 0x{reply.kind:02x}, reason {reply.reason})')


@command('name', 'name TEXT                  set "Your name" (the board\'s name, up to 32 characters)')
async def _name(member: MemberSession, args: list[str]) -> None:
    if not args:
        raise SessionError('usage: name TEXT')
    reply = await member.set_device_name(' '.join(args))
    print(f'  saved: {reply.name}' if reply.kind == 0x82 else
          f'  not saved (kind 0x{reply.kind:02x}, reason {reply.reason})')


@command('nearby-name', 'nearby-name TEXT           set "Nearby name" (what people nearby see)')
async def _nearby_name(member: MemberSession, args: list[str]) -> None:
    if not args:
        raise SessionError('usage: nearby-name TEXT')
    reply = await member.set_public_name(' '.join(args), True)
    print(f'  saved: {reply.name}' if reply.kind == 0x82 else
          f'  not saved (kind 0x{reply.kind:02x}, reason {reply.reason})')


@command('region', 'region [us915]             show the radio region, or set it (V1: US915 only, D-309)')
async def _region(member: MemberSession, args: list[str]) -> None:
    if not args:
        current = await member.region()
        print(f'  {current.label} (revision {current.revision})' if current.selection_id else
              '  none saved: the board holds its transmitter until a region is set')
        return
    from . import codec
    selection = codec.region_id(args[0])
    if selection != 1:
        raise SessionError('V1 supports US915 only (D-309): region us915')
    reply = await member.set_region(selection)
    if reply.kind == 0x82:
        print(f'  saved: {reply.label} (revision {reply.revision}); the board may transmit now')
    else:
        print(f'  not saved: {codec.REGION_REASONS.get(reply.status, reply.status)}')


@command('wait', 'wait SECONDS               pause (for scripts)')
async def _wait(_member: MemberSession, args: list[str]) -> None:
    await asyncio.sleep(float(args[0]) if args else 1.0)


_POLLERS: list = []


@command('listen', 'listen on|off              keep showing new texts and deliveries in the background')
async def _listen(member: MemberSession, args: list[str]) -> None:
    task = extension(member, 'listener', lambda: {'task': None})
    on = not args or args[0] == 'on'
    if task['task'] is not None:
        task['task'].cancel()
        task['task'] = None
    if on:
        async def loop() -> None:
            while True:
                for poll in _POLLERS:
                    try:
                        if member.ready:
                            await poll(member)
                    except SessionError as error:
                        member._log.write('listen_failed', error=str(error))
                await asyncio.sleep(2.0)
        task['task'] = asyncio.get_running_loop().create_task(loop())
    print('  listening' if on else '  stopped listening')


async def run_line(member: MemberSession, line: str) -> bool:
    """Run one shell line. Returns False for quit. Only the verb is logged: arguments can be codes or text."""
    words = shlex.split(line, comments=True, posix=True)
    if not words:
        return True
    verb, args = words[0].lower(), words[1:]
    if verb in ('quit', 'exit'):
        return False
    if verb == 'help':
        for _name, (_fn, usage) in sorted(COMMANDS.items()):
            print(f'  {usage}')
        print('  quit')
        return True
    if verb not in COMMANDS:
        print(f'  unknown command "{verb}"; type help')
        return True
    member._log.write('command', command=verb, arguments=len(args))
    if not member.ready:
        print('  waiting for the board to reconnect ...')
        await member.wait_ready()
    try:
        await COMMANDS[verb][0](member, args)
        member._log.write('command_done', command=verb)
    except (SessionError, ValueError, IndexError) as error:
        member._log.write('command_failed', command=verb, error=str(error))
        print(f'  failed: {error}')
    return True


async def _read_line(prompt: str) -> Optional[str]:
    try:
        return await asyncio.get_running_loop().run_in_executor(None, input, prompt)
    except EOFError:
        return None


async def cmd_scan(args) -> int:
    from .transport import scan
    adverts = await scan(args.seconds)
    if not adverts:
        print('no MeshTrail boards seen')
    book = {v: k for k, v in BoardBook().load().items()}
    for advert in sorted(adverts, key=lambda a: -(a.rssi or -999)):
        state = f'pairable, setup code {advert.setup_code}' if advert.pairable else 'owned'
        label = book.get(advert.address.upper(), '')
        print(f'{advert.address}  {state:<30}  rssi {advert.rssi}  {label}')
    return 0


async def cmd_pair(args) -> int:
    from .transport import pair_with_passkey, scan
    address = args.address
    if address is None:
        print('Restart the board now: an unowned board accepts pairing for 60 s after it starts.')
        print('Scanning for a pairable board ...')
        for _ in range(6):
            pairable = [a for a in await scan(10.0) if a.pairable and
                        (args.code is None or (a.setup_code or '').upper() == args.code.upper())]
            if len(pairable) == 1:
                address = pairable[0].address
                break
            if len(pairable) > 1:
                print('more than one pairable board; give --code (the 6 characters on the board screen)')
                return 2
        if address is None:
            print('no pairable board found')
            return 1
    log = EventLog(args.label, echo=args.verbose)
    log.write('pair_start')
    print(f'Pairing {address}. The board shows a six-digit passkey.')

    def ask() -> str:
        return input('Passkey shown on the board: ')
    result = await pair_with_passkey(address, ask)
    log.write('pair_result', result=result)
    BoardBook().save(args.label, address)
    print(f'{result}; saved as "{args.label}". Claiming the board as this PC ...')
    member = await open_board(args.label, log=log, auto_reconnect=False, device=args.device, me=args.me)
    try:
        show(await member.status())
    finally:
        await member.close()
    print(f'log: {log.path}')
    return 0


async def cmd_unpair(args) -> int:
    from .transport import unpair
    book = BoardBook()
    address = book.address(args.label)
    print(f'Windows unpair: {await unpair(address)}')
    if book.forget(args.label):
        print(f'forgot "{args.label}"')
    return 0


async def cmd_boards(_args) -> int:
    boards = BoardBook().load()
    for label, address in sorted(boards.items()):
        print(f'{label:<16} {address}')
    if not boards:
        print('no saved boards; run pair')
    return 0


async def _session(args, script: Optional[list[str]]) -> int:
    log = EventLog(args.label, echo=args.verbose)
    member = await open_board(args.label, log=log, auto_reconnect=True, device=args.device, me=args.me)
    print(f'connected to {args.label} (log: {log.path})')
    if member.update_needed:
        print(f'  {member.update_needed}')
    try:
        if script is not None:
            for line in script:
                if line.strip():
                    print(f'> {line.strip()}')
                if not await run_line(member, line):
                    break
        else:
            while True:
                line = await _read_line(f'{args.label}> ')
                if line is None or not await run_line(member, line):
                    break
    finally:
        await member.close()
    return 0


async def cmd_gui(args) -> int:
    from .gui import run_gui
    return await run_gui(open_browser=not args.no_browser, port=args.port)


async def cmd_status(args) -> int:
    return await _session(args, ['status'])


async def cmd_shell(args) -> int:
    return await _session(args, None)


async def cmd_run(args) -> int:
    with open(args.script, encoding='utf-8') as handle:
        return await _session(args, handle.read().splitlines())


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog='pc_member', description='MeshTrail PC member (test-only, D-370)')
    parser.add_argument('--version', action='version', version=f'MeshTrail PC member {version()}')
    parser.add_argument('-v', '--verbose', action='store_true', help='also print every log record')
    parser.add_argument('--device', help='name in the device register (D-380); default: the board label')
    parser.add_argument('--as', dest='me', help='your name in the device register: no warning for your own claim')
    sub = parser.add_subparsers(dest='cmd', required=True)
    p = sub.add_parser('scan', help='list MeshTrail boards nearby')
    p.add_argument('--seconds', type=float, default=10.0)
    p.set_defaults(fn=cmd_scan)
    p = sub.add_parser('pair', help='bond with an unowned board (passkey) and claim it as this PC')
    p.add_argument('label')
    p.add_argument('--code', help='the setup code an unowned board shows')
    p.add_argument('--address', help='BLE address, if already known')
    p.set_defaults(fn=cmd_pair)
    p = sub.add_parser('unpair', help='remove the Windows bond and the saved label')
    p.add_argument('label')
    p.set_defaults(fn=cmd_unpair)
    p = sub.add_parser('gui', help='open the test page in the browser (Messages, Group, Device)')
    p.add_argument('--port', type=int, default=0, help='a fixed local port (default: any free one)')
    p.add_argument('--no-browser', action='store_true', help='print the address only')
    p.set_defaults(fn=cmd_gui)
    p = sub.add_parser('boards', help='saved board labels')
    p.set_defaults(fn=cmd_boards)
    for name, fn, text in (('status', cmd_status, 'connect, show status, disconnect'),
                           ('shell', cmd_shell, 'stay connected and take commands (reconnects by itself)')):
        p = sub.add_parser(name, help=text)
        p.add_argument('label')
        p.set_defaults(fn=fn)
    p = sub.add_parser('run', help='run shell commands from a file')
    p.add_argument('label')
    p.add_argument('script')
    p.set_defaults(fn=cmd_run)
    return parser


def main(argv: Optional[list[str]] = None) -> int:
    args = build_parser().parse_args(argv)
    try:
        return asyncio.run(args.fn(args))
    except KeyboardInterrupt:
        return 130
    except Exception as error:  # noqa: BLE001 - one line for the bench, details are in the log
        text = str(error).strip()
        print(f'error: {text or type(error).__name__}', file=sys.stderr)
        return 1


# Command sets for groups and direct chats register themselves here.
from . import cli_direct, cli_groups  # noqa: E402

_POLLERS.extend([cli_groups.poll_once, cli_direct.poll_once])
