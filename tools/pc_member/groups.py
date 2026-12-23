"""Groups, as the app drives them (BleGroupRosterSession.kt, V1GroupChat.kt, V1BoardGroupPanel.kt).

The board decides and signs everything; the tool asks, reads back and shows. Every action ends the way the app's
does: read the board's group slots again and check the result there.
"""
from __future__ import annotations

import asyncio
import base64
import re
from dataclasses import dataclass, field
from typing import Optional

from . import codec_group as g
from . import codec_location as loc
from .codec import ConfigKind, device_id
from .session import MemberSession, SessionError

INVITE_PREFIX = 'MESHTRAIL-INVITE-1:'
_INVITE_BODY = re.compile(r'^[A-Za-z0-9_-]{1,400}$')
_STATE_CODES = {name: code for code, name in g.ROSTER_STATES.items()}
JOIN_DONE = ('joined', 'cancelled', 'failed', 'update_this_device', 'update_other_device')


def encode_invite_text(invite: bytes) -> str:
    """V1InviteCodeText.encode: the text a QR code carries and a person can paste."""
    return INVITE_PREFIX + base64.urlsafe_b64encode(invite).decode('ascii').rstrip('=')


def invite_text_problem(text: str) -> Optional[str]:
    """Why an invitation text would be refused, in words, or None when it reads as an invite. The commonest
    cause at the bench is a copy cut short (a wrapped terminal line): the label length inside the
    invite says how long the whole invite must be, so a cut copy is named as such."""
    trimmed = text.strip()
    if not trimmed.startswith(INVITE_PREFIX):
        return f'that is not a MeshTrail invite code (it must start with {INVITE_PREFIX})'
    body = trimmed[len(INVITE_PREFIX):]
    if not _INVITE_BODY.match(body):
        return 'that invite code has characters it cannot contain (a line break or a space inside it?)'
    whole = body[:-1] if len(body) % 4 == 1 else body  # a cut can leave one character no byte uses
    try:
        raw = base64.urlsafe_b64decode(whole + '=' * (-len(whole) % 4))
    except ValueError:
        raw = b''
    if raw[:4] == b'OTGQ' and len(raw) > 102:
        need = g.MIN_INVITE_BYTES + raw[102]
        if len(raw) < need:
            return (f'that invite code is cut short: {len(raw)} of {need} bytes '
                    f'({len(trimmed)} of {len(encode_invite_text(bytes(need)))} characters); copy all of it')
    elif raw[:4] == b'OTGQ' and len(raw) < g.MIN_INVITE_BYTES:
        return (f'that invite code is cut short: {len(raw)} bytes, at least {g.MIN_INVITE_BYTES} needed; '
                'copy all of it')
    raw = decode_invite_text(trimmed)
    if raw is None or g.decode_invite(raw) is None:
        return 'that is not a MeshTrail invite code'
    return None


def decode_invite_text(text: str) -> Optional[bytes]:
    """V1InviteCodeText.decode: the prefix, base64url without padding, and it must encode back exactly."""
    trimmed = text.strip()
    if not trimmed.startswith(INVITE_PREFIX):
        return None
    body = trimmed[len(INVITE_PREFIX):]
    if not _INVITE_BODY.match(body):
        return None
    try:
        raw = base64.urlsafe_b64decode(body + '=' * (-len(body) % 4))
    except ValueError:
        return None
    if not g.MIN_INVITE_BYTES <= len(raw) <= g.MAX_INVITE_BYTES or encode_invite_text(raw) != trimmed:
        return None
    return raw


@dataclass(frozen=True)
class Member:
    alias: str
    administrator: bool
    device_id: str
    tag: str  # the sender tag (first 8 bytes of the member's key, hex), how texts name their sender


@dataclass(frozen=True, repr=False)
class Group:
    slot: int
    scope: g.Scope
    version: int
    name: str
    location_rule: str
    state: str
    members: tuple

    @property
    def group_id(self) -> int:
        return self.scope.group_id

    @property
    def short_id(self) -> str:
        return f'{self.group_id:016x}'[-6:]

    @property
    def active(self) -> bool:
        return self.state == 'active'

    def member_by_tag(self, tag: str) -> Optional[Member]:
        return next((m for m in self.members if m.tag == tag), None)

    def __repr__(self) -> str:
        return f'Group(slot={self.slot}, name={self.name!r}, id=..{self.short_id}, version={self.version}, ' \
               f'rule={self.location_rule}, state={self.state}, members={len(self.members)})'


@dataclass(frozen=True)
class Received:
    group: Optional[Group]
    sender: str
    number: int
    text: str
    missing_before: int
    conflict: bool


@dataclass
class _Sent:
    group_id: int
    number: int
    text: str
    last: Optional[g.Delivery] = None


@dataclass
class GroupClient:
    session: MemberSession
    groups: list = field(default_factory=list)
    sent: list = field(default_factory=list)
    _boot: Optional[int] = None
    _last_serial: int = 0
    _boot_confirmed: bool = False
    _connection: int = -1

    @property
    def log(self):
        return self.session._log

    async def _ask(self, payload: Optional[bytes], timeout: float = 6.0) -> g.GroupResult:
        if payload is None:
            raise SessionError('the request does not encode (a value is out of range)')
        operation = payload[5]
        reply = await self.session.request(ConfigKind.GROUP_REQUEST, payload, timeout)
        result = g.decode_result(reply)
        if result is None or result.operation != operation:
            raise SessionError(f'malformed group reply to {g.Op.NAMES[operation]}')
        self.log.write('group_reply', operation=g.Op.NAMES[operation], status=result.status)
        return result

    # ------------------------------------------------------------ listing

    async def refresh(self) -> list:
        """Discover, then read every slot's signed roster and check it against the scope the board names."""
        result = await self._ask(g.discover())
        if result.status != 'ok':
            raise SessionError(f'the board has no groups available ({result.status})')
        found = []
        for slot in range(g.SLOT_COUNT):
            group = await self._read_slot(slot)
            if group is not None:
                if any(x.group_id == group.group_id and x.scope.admin == group.scope.admin for x in found):
                    raise SessionError('the board listed one group twice')
                found.append(group)
        self.groups = found
        self.log.write('groups', count=len(found), slots=[x.slot for x in found],
                       states=[x.state for x in found], members=[len(x.members) for x in found])
        return found

    async def _read_slot(self, slot: int) -> Optional[Group]:
        first = await self._ask(g.read_roster(slot))
        if first.status == 'missing':
            return None
        if first.status != 'ok' or first.chunk is None or first.scope is None or first.chunk.slot != slot:
            raise SessionError(f'slot {slot}: {first.status}')
        scope, state, total = first.scope, first.chunk.state, first.chunk.total
        data = bytearray(first.chunk.data)
        while len(data) < total:
            more = await self._ask(g.read_roster(slot, len(data), scope, _STATE_CODES[state]))
            chunk = more.chunk
            if more.status != 'ok' or chunk is None or more.scope != scope or chunk.state != state or \
                    chunk.offset != len(data) or chunk.total != total or not chunk.data:
                raise SessionError(f'slot {slot}: the roster changed while it was read')
            data += chunk.data
        roster = g.decode_roster(bytes(data[:total]), scope)
        if roster is None:
            raise SessionError(f'slot {slot}: the roster does not match its signed scope')
        members = tuple(Member(m.alias, m.admin, device_id(m.key) or '?', m.key[:g.SENDER_TAG_BYTES].hex())
                        for m in roster.members)
        return Group(slot, scope, roster.version, roster.name, roster.location_rule, state, members)

    def find(self, ref: str) -> Group:
        """A group by slot number, name, or the end of its ID."""
        ref = ref.strip()
        matches = [x for x in self.groups if (ref.isdigit() and len(ref) == 1 and x.slot == int(ref)) or
                   x.name.lower() == ref.lower() or x.short_id == ref.lower()]
        if not matches:
            matches = [x for x in self.groups if x.name.lower().startswith(ref.lower())]
        if len(matches) != 1:
            raise SessionError(f'no single group matches "{ref}"; list them with `groups`')
        return matches[0]

    def _by_scope(self, scope: g.Scope) -> Optional[Group]:
        return next((x for x in self.groups if x.scope == scope), None)

    # ------------------------------------------------------------ create, invite, join

    async def create(self, name: Optional[str], rule: str = 'off', share: bool = False) -> Group:
        """D-360: creating a Required group needs the creator's agreement to share, like a member's."""
        code = g.LOCATION_RULES.index(rule)
        if rule == 'required' and not share:
            raise SessionError('a Required group needs the agreement to share: add `share`')
        if len(self.groups) >= g.SLOT_COUNT:
            await self.refresh()
            if len(self.groups) >= g.SLOT_COUNT:
                raise SessionError('the board holds 4 groups already')
        result = await self._ask(g.create(code, name))
        if result.status != 'ok' or result.scope is None:
            raise SessionError(f'create: {result.status}')
        await self.refresh()
        group = self._by_scope(result.scope)
        if group is None or not group.active or group.location_rule != rule:
            raise SessionError('create: the board does not list the new group')
        self.log.write('group_created', slot=group.slot, location_rule=rule)
        if share and rule != 'off':
            await self.share(group, True)
        return group

    async def invite(self, group: Group, label: str) -> str:
        """An invite code (works once, for 3 minutes). The code is printed, never logged."""
        if len(group.members) >= 6:
            raise SessionError('the group is full')
        result = await self._ask(g.invite(group.scope, label))
        if result.status != 'ok' or result.scope != group.scope or result.invite is None:
            raise SessionError(f'invite: {result.status}')
        invite_id, total = result.invite.invite_id, result.invite.total
        data = bytearray()
        while len(data) < total:
            page = await self._ask(g.read_invite(invite_id, len(data)))
            p = page.invite
            if page.status != 'ok' or p is None or p.invite_id != invite_id or p.offset != len(data) or \
                    p.total != total or not p.data:
                raise SessionError(f'invite read: {page.status}')
            data += p.data
        decoded = g.decode_invite(bytes(data))
        if decoded is None or decoded.group_id != group.group_id or decoded.admin != group.scope.admin or \
                decoded.invite_id != invite_id:
            raise SessionError('the invite the board made does not match the group')
        text = encode_invite_text(bytes(data))
        if decode_invite_text(text) != bytes(data) or invite_text_problem(text) is not None:
            raise SessionError('the invite code did not read back (a tool fault): make a new one')
        self.log.write('invite_made', slot=group.slot, length=total, characters=len(text))
        await self.refresh()
        return text

    @staticmethod
    def review(text: str) -> g.Invite:
        raw = decode_invite_text(text)
        invite = g.decode_invite(raw) if raw else None
        if invite is None:
            raise SessionError(invite_text_problem(text) or 'that is not a MeshTrail invite code')
        return invite

    async def join(self, text: str, share: bool = False, wait_s: float = 180.0) -> Optional[Group]:
        """Upload the invite in pages, then follow the board's join progress until it ends or wait_s passes.

        Required groups need `share` (the member's agreement); Preferred ones share only with it.
        People confirm the join on the boards; the tool only shows the steps.
        """
        raw = decode_invite_text(text)
        invite = g.decode_invite(raw) if raw else None
        if invite is None:
            raise SessionError(invite_text_problem(text) or 'that is not a MeshTrail invite code')
        if invite.location_rule == 'required' and not share:
            raise SessionError('this group requires location sharing: join with `share` to agree')
        await self.refresh()
        if len(self.groups) >= g.SLOT_COUNT:
            raise SessionError('the board holds 4 groups already')
        self.log.write('join_start', location_rule=invite.location_rule, share=share, length=len(raw))
        offset = 0
        result = None
        while offset < len(raw):
            result = await self._ask(g.join_page(raw, offset))
            page = result.invite
            if result.status != 'ok' or page is None or page.offset != offset or page.total != len(raw):
                raise SessionError(f'join: {result.status}')
            offset += min(g.INVITE_PAGE_BYTES, len(raw) - offset)
            if offset < len(raw) and result.scope is not None:
                raise SessionError('join: the board answered out of order')
        scope = result.scope
        if scope is None or scope.group_id != invite.group_id or scope.admin != invite.admin or \
                result.invite.invite_id != invite.invite_id:
            raise SessionError('join: the board accepted a different invitation')
        print('  the board took the invitation; confirm on the boards when they ask')
        step = await self.follow_join(wait_s)
        await self.refresh()
        group = next((x for x in self.groups if x.group_id == invite.group_id and x.scope.admin == invite.admin), None)
        if step == 'joined' and group is not None and share and group.location_rule != 'off':
            await self.share(group, True)
        return group

    async def progress(self) -> Optional[g.JoinProgress]:
        result = await self._ask(g.join_progress())
        if result.status != 'ok' or result.progress is None or result.progress.step == 'none':
            return None
        return result.progress

    async def follow_join(self, wait_s: float, poll_s: float = 1.0) -> Optional[str]:
        last = None
        loop = asyncio.get_running_loop()
        end = loop.time() + wait_s
        while loop.time() < end:
            p = await self.progress()
            step = p.step if p else None
            if step != last:
                self.log.write('join_progress', state=step, side=p.side if p else None)
                print(f'  join: {step or "no join in progress"}' + (f' ({p.side})' if p else ''))
                last = step
            if step is None or step in JOIN_DONE:
                return step
            await asyncio.sleep(poll_s)
        return last

    # ------------------------------------------------------------ membership changes

    async def _scoped(self, group: Group, payload: Optional[bytes], label: str) -> None:
        result = await self._ask(payload)
        if result.status != 'ok':
            raise SessionError(f'{label}: {result.status}')
        if result.scope is not None and result.scope.group_id != group.group_id:
            raise SessionError(f'{label}: the board answered for another group')
        self.log.write(f'group_{label}', slot=group.slot)
        await self.refresh()

    async def leave(self, group: Group) -> None:
        """A member leaves; the board keeps the group until the administrator's new roster arrives (I-425).
        The administrator's board refuses: it ends the group instead."""
        await self._scoped(group, g.leave_group(group.scope), 'leave')

    async def end(self, group: Group) -> None:
        await self._scoped(group, g.end_group(group.scope), 'end')

    async def stop_trust(self, group: Group) -> None:
        await self._scoped(group, g.stop_trust(group.scope), 'stop_trust')

    async def forget(self, group: Group) -> None:
        if group.active:
            raise SessionError('only a removed or ended group can be cleared')
        await self._scoped(group, g.forget_group(group.scope), 'forget')

    async def pairs(self, group: Group) -> list:
        result = await self._ask(g.group_pairs(group.group_id))
        if result.status != 'ok' or result.pairs is None or result.pairs_group != group.group_id:
            raise SessionError(f'pairs: {result.status}')
        out = []
        for pair in result.pairs:
            member = group.member_by_tag(pair.member.hex())
            out.append((member.alias if member else pair.member.hex(), pair.state))
        return out

    async def accept(self, group: Group, who: str) -> None:
        """The administrator's OK for a member's board pair ("needs your OK")."""
        member = next((m for m in group.members if not m.administrator and
                       (m.alias.lower() == who.lower() or m.device_id.replace(' ', '').startswith(
                           who.replace(' ', '').upper()))), None)
        if member is None:
            raise SessionError(f'no member "{who}" in {group.name or "the group"}')
        result = await self._ask(g.accept_member(group.group_id, bytes.fromhex(member.tag)))
        if result.status != 'ok':
            raise SessionError(f'accept: {result.status}')
        self.log.write('group_accept', slot=group.slot, device_id=member.device_id)
        await self.refresh()

    # ------------------------------------------------------------ location agreement

    async def share(self, group: Group, on: bool) -> loc.LocationReply:
        """Share on (or off) for a group, naming its exact scope, as the app does after the agreement."""
        request = loc.LocationRequest(loc.LocOp.SHARE_ON if on else loc.LocOp.SHARE_OFF, kind=loc.GROUP_KIND,
                                      slot=group.slot, scope_id=group.group_id, generation=group.version,
                                      admin=group.scope.admin, digest=group.scope.digest)
        payload = loc.encode_location(request)
        if payload is None:
            raise SessionError('share: the request does not encode')
        reply = loc.decode_location_reply(await self.session.request(ConfigKind.LOCATION_REQUEST, payload))
        if reply is None or reply.operation != ('share_on' if on else 'share_off') or reply.scope_id != group.group_id:
            raise SessionError('share: malformed reply')
        self.log.write('group_share', slot=group.slot, on=on, status=reply.status,
                       sharing=bool(reply.flags & loc.FLAG_SHARING), board_fix=bool(reply.flags & loc.FLAG_BOARD_FIX))
        return reply

    # ------------------------------------------------------------ texts

    async def send(self, group: Group, text: str) -> g.Delivery:
        result = await self._ask(g.send_group_text(group.group_id, text))
        if result.status != 'ok' or result.delivery is None or result.delivery.group_id != group.group_id:
            raise SessionError(f'send: {result.status}')
        d = result.delivery
        self.sent.append(_Sent(group.group_id, d.number, text, d))
        self.log.write('group_text_sent', slot=group.slot, number=d.number, text=text, total=d.total,
                       no_pair=d.no_pair)
        return d

    async def delivery(self, group_id: int, number: int) -> Optional[g.Delivery]:
        result = await self._ask(g.group_delivery(group_id, number))
        if result.status != 'ok' or result.delivery is None:
            return None
        d = result.delivery
        for s in self.sent:
            if s.group_id == group_id and s.number == number:
                if s.last != d:
                    self.log.write('group_delivery', number=number, total=d.total, delivered=d.delivered,
                                   failed=d.failed, no_pair=d.no_pair)
                s.last = d
        return d

    async def receive(self) -> list:
        """New texts since the last read. Each connection starts from the board's first text (I-210)."""
        if self._connection != self.session.connections:
            self._connection = self.session.connections
            self._boot_confirmed = False
        out = []
        while True:
            after = self._last_serial if self._boot is not None and self._boot_confirmed else 0
            result = await self._ask(g.read_group_messages(after))
            m = result.message
            if result.status != 'ok' or m is None:
                return out
            catching_up = False
            if self._boot != m.boot:
                catching_up = self._boot is not None
                self._boot, self._last_serial = m.boot, 0
            self._boot_confirmed = True
            if m.serial <= self._last_serial:
                if after == 0:
                    # Read from the start again: skip what was already shown.
                    self._last_serial = max(self._last_serial, m.serial)
                    continue
                return out
            self._last_serial = m.serial
            group = next((x for x in self.groups if x.group_id == m.group_id), None)
            member = group.member_by_tag(m.sender.hex()) if group else None
            sender = member.alias if member else 'someone in the group'
            got = Received(group, sender, m.number, m.text, m.missing_before, m.conflict)
            self.log.write('group_text_received', slot=group.slot if group else None, sender=sender,
                           device_id=member.device_id if member else None, number=m.number, text=m.text,
                           missing_before=m.missing_before, catching_up=catching_up)
            out.append(got)
