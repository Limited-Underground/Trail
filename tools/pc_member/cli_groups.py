"""Shell commands for groups. Arguments are never logged (invite codes); GroupClient logs what happened."""
from __future__ import annotations

import asyncio
import shutil
import subprocess

from .cli import command, extension
from .groups import GroupClient
from .session import MemberSession, SessionError

RULES = ('off', 'preferred', 'required')


def client(member: MemberSession) -> GroupClient:
    return extension(member, 'groups', lambda: GroupClient(member))


async def _group(member: MemberSession, ref: str):
    groups = client(member)
    if not groups.groups:
        await groups.refresh()
    return groups.find(ref)


def _print_groups(groups: list) -> None:
    if not groups:
        print('  no groups on this board')
    for x in groups:
        print(f'  [{x.slot}] {x.name or "(no name)"}  id ..{x.short_id}  v{x.version}  location {x.location_rule}'
              f'  {x.state}')
        for m in x.members:
            print(f'      {"admin " if m.administrator else "      "}{m.alias:<20} {m.device_id}')


def _delivery_line(d) -> str:
    parts = [f'{d.delivered}/{d.total} delivered']
    if d.failed:
        parts.append(f'{d.failed} failed')
    if d.no_pair:
        parts.append(f'{d.no_pair} not connected yet')
    return ', '.join(parts)


@command('groups', 'groups                     list the board\'s groups and members')
async def _groups(member, _args):
    _print_groups(await client(member).refresh())


@command('group-create', 'group-create NAME [off|preferred|required] [share]   new group (share: agree to share)')
async def _create(member, args):
    if not args:
        raise SessionError('usage: group-create NAME [off|preferred|required] [share]')
    share = args[-1] == 'share'
    words = args[:-1] if share else args
    rule = words[-1] if len(words) > 1 and words[-1] in RULES else 'off'
    name = ' '.join(words[:-1] if len(words) > 1 and words[-1] in RULES else words)
    group = await client(member).create(name or None, rule, share)
    print(f'  created [{group.slot}] {group.name} (location {group.location_rule})')


@command('invite', 'invite GROUP LABEL         make an invite code (once, 3 minutes)')
async def _invite(member, args):
    if len(args) < 2:
        raise SessionError('usage: invite GROUP LABEL')
    text = await client(member).invite(await _group(member, args[0]), ' '.join(args[1:]))
    # On its own line with no indent, and on the clipboard: a terminal copy of the long line can wrap or cut
    # it short. The page (`gui`) shows it as a QR code too, the one way a phone camera can take it.
    copied = copy_to_clipboard(text)
    print(f'  invite code, {len(text)} characters (works once, for 3 minutes)'
          f'{"; also copied to the clipboard" if copied else ""}:')
    print(text)


def copy_to_clipboard(text: str) -> bool:
    """Windows' clip.exe; False where it is missing or fails (nothing is printed or logged about it)."""
    clip = shutil.which('clip')
    if clip is None:
        return False
    try:
        return subprocess.run([clip], input=text.encode('utf-16-le'), timeout=5).returncode == 0
    except (OSError, subprocess.TimeoutExpired):
        return False


@command('invite-check', 'invite-check CODE          show what an invite code is for, without joining')
async def _invite_check(_member, args):
    if not args:
        raise SessionError('usage: invite-check CODE')
    invite = GroupClient.review(args[0])
    print(f'  group "{invite.label}", location {invite.location_rule}')


@command('join', 'join CODE [share] [SECONDS] join by invite code; share = agree to share location')
async def _join(member, args):
    if not args:
        raise SessionError('usage: join CODE [share] [SECONDS]')
    share = 'share' in args[1:]
    wait = next((float(a) for a in args[1:] if a.replace('.', '', 1).isdigit()), 180.0)
    group = await client(member).join(args[0], share, wait)
    if group is not None:
        _print_groups([group])


@command('join-progress', 'join-progress [SECONDS]    follow a join until it ends')
async def _progress(member, args):
    await client(member).follow_join(float(args[0]) if args else 0.5)


@command('group-send', 'group-send GROUP TEXT      send a group text')
async def _send(member, args):
    if len(args) < 2:
        raise SessionError('usage: group-send GROUP TEXT')
    d = await client(member).send(await _group(member, args[0]), ' '.join(args[1:]))
    print(f'  sent as #{d.number}: {_delivery_line(d)}')


@command('group-read', 'group-read                 show new group texts')
async def _read(member, _args):
    got = await client(member).receive()
    for r in got:
        _print_text(r)
    if not got:
        print('  nothing new')


def _print_text(r) -> None:
    where = r.group.name if r.group else '?'
    gap = f' ({r.missing_before} missed before)' if r.missing_before else ''
    print(f'  [{where}] {r.sender}: {r.text}{gap}')


@command('group-delivery', 'group-delivery             delivery of the texts this tool sent')
async def _delivery(member, _args):
    groups = client(member)
    if not groups.sent:
        print('  nothing sent yet')
    for s in groups.sent:
        d = await groups.delivery(s.group_id, s.number) or s.last
        print(f'  #{s.number} "{s.text}": {_delivery_line(d)}')


@command('group-leave', 'group-leave GROUP          leave (a member)')
async def _leave(member, args):
    await client(member).leave(await _group(member, args[0] if args else ''))
    print('  leave sent; the board keeps the group until the administrator\'s new list arrives')


@command('group-end', 'group-end GROUP            end the group (the administrator)')
async def _end(member, args):
    await client(member).end(await _group(member, args[0] if args else ''))
    print('  ended')


@command('group-remove', 'group-remove GROUP         stop trusting the group on this board')
async def _remove(member, args):
    await client(member).stop_trust(await _group(member, args[0] if args else ''))
    print('  removed from this board')


@command('group-forget', 'group-forget GROUP         clear a removed or ended group\'s place')
async def _forget(member, args):
    await client(member).forget(await _group(member, args[0] if args else ''))
    print('  cleared')


@command('group-pairs', 'group-pairs GROUP          board-to-board connections in the group')
async def _pairs(member, args):
    for alias, state in await client(member).pairs(await _group(member, args[0] if args else '')):
        print(f'  {alias:<20} {state}')


@command('group-accept', 'group-accept GROUP MEMBER  the administrator\'s OK for a member (alias or Device ID)')
async def _accept(member, args):
    if len(args) < 2:
        raise SessionError('usage: group-accept GROUP MEMBER')
    await client(member).accept(await _group(member, args[0]), ' '.join(args[1:]))
    print('  accepted')


@command('group-share', 'group-share GROUP on|off   location sharing with the group')
async def _share(member, args):
    if len(args) < 2 or args[1] not in ('on', 'off'):
        raise SessionError('usage: group-share GROUP on|off')
    reply = await client(member).share(await _group(member, args[0]), args[1] == 'on')
    print(f'  {reply.status}')


async def poll_once(member: MemberSession) -> None:
    """One background round: new texts, and delivery of sent texts not yet settled."""
    groups = client(member)
    if not groups.groups:
        await groups.refresh()
    for r in await groups.receive():
        _print_text(r)
    for s in groups.sent:
        if s.last and s.last.delivered + s.last.failed >= s.last.total:
            continue
        before = s.last
        d = await groups.delivery(s.group_id, s.number)
        if d and d != before:
            print(f'  #{s.number} "{s.text}": {_delivery_line(d)}')


async def watch(member: MemberSession, seconds: float, every: float = 2.0) -> None:
    loop = asyncio.get_running_loop()
    end = loop.time() + seconds
    while loop.time() < end:
        await poll_once(member)
        await asyncio.sleep(every)


@command('watch', 'watch SECONDS              show texts and deliveries as they come')
async def _watch(member, args):
    await watch(member, float(args[0]) if args else 30.0)
