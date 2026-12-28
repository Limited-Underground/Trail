"""A local web page over the PC member session (D-373): the owner can test without a terminal.

Test only, never released. The page is served on 127.0.0.1 only, on a free port, and every request must carry
this run's random token (in the page address, then in a header), so other programs on the PC cannot drive it.
Nothing new is written to disk: codes, positions and passkeys stay in memory; the log rules are the tool's own.
"""
from __future__ import annotations

import asyncio
import datetime as _dt
import json
import secrets
import socket
import sys
import threading
import time
import webbrowser
from collections import deque
from pathlib import Path
from typing import Any, Callable, Optional
from urllib.parse import parse_qs, urlsplit

from .boards import BoardBook, open_board as _open_board
from . import codec_direct as d, codec_location as loc
from .direct import STATE_WORDS, DirectClient
from .eventlog import EventLog
from .groups import GroupClient
from .location import SHARE_REFUSED, FixedPosition, LocationClient, parse_degrees, sharing_words
from .session import ClaimDenied, SessionError

PAGE = Path(__file__).with_name('gui_page.html')
POLL_S = 2.0
MAX_BODY = 16 * 1024
PASSKEY_WAIT_S = 90.0
QUICK_S = 1.5
MAX_MESSAGES = 200
COMING_S = 15.0
READ_AGAIN_ROUNDS = 15  # about 30 s: names, members and chat states change without this PC
# These wait for other people or boards, so new messages are read meanwhile.
WAITING_ACTIONS = ('join', 'chat_start', 'chat_join', 'chat_answer')
# A made-up spot (a field in Kansas), ready to use without typing; Device can change it.
TEST_POSITION = FixedPosition(400_000, -1_000_000)
ONE_AT_A_TIME_PORT = 47613


class Refused(Exception):
    """An action the page asked for that cannot go now: the text is shown as it is."""


def _now() -> str:
    return _dt.datetime.now().strftime('%H:%M:%S')


def qr_svg(text: str) -> Optional[str]:
    """The invite code as a QR image, if the `segno` package is installed (pip install segno)."""
    try:
        import segno  # noqa: PLC0415 - optional
    except ImportError:
        return None
    import io
    out = io.BytesIO()
    segno.make(text, error='m', micro=False).save(out, kind='svg', scale=4, border=4, xmldecl=False)
    return out.getvalue().decode('utf-8')


class GuiApp:
    """The page's state and actions. One action at a time; reading new messages runs in the background."""

    def __init__(self, book: Optional[BoardBook] = None, open_board: Callable = _open_board,
                 transport: Any = None, log_factory: Callable = EventLog):
        self.book = book or BoardBook()
        self._open_board = open_board
        self._transport = transport
        self._log_factory = log_factory
        self.log = log_factory('gui')
        self.member = None
        self.label: Optional[str] = None
        self.groups: Optional[GroupClient] = None
        self.direct: Optional[DirectClient] = None
        self.location: Optional[LocationClient] = None
        self.status: Optional[dict] = None
        self.adverts: list = []
        self.activity: Optional[str] = None
        self.notices: deque = deque(maxlen=12)
        self.invite: Optional[dict] = None
        self.chat_code: Optional[str] = None
        self.requests: list = []
        self.peer_positions: dict = {}
        self.sharing: dict = {}  # conversation key -> the board's last answer about this PC's location there
        self.coming: dict = {}  # group key -> [(member, texts still coming)]
        self.open: dict = {'key': None, 'n': 0}  # the page opens this conversation when n goes up
        self.test_position = TEST_POSITION
        self.conversations: dict = {}
        self.passkey_wanted = False
        self._passkey: Optional[str] = None
        self._passkey_ready = threading.Event()
        self._task: Optional[asyncio.Task] = None
        self._poller: Optional[asyncio.Task] = None
        self._task_name = ''
        self._sent: list = []  # (message dict, SentGroupText or SentText)
        self._last: Optional[tuple] = None  # (label, groups, direct) of the last board, to go on after a new connect
        self._seen_connections = 0
        self._rounds = 0
        self._share_turn = 0
        self._coming_at = 0.0
        self._coming_turn = 0

    # ------------------------------------------------------------ page state

    def state(self) -> dict:
        m = self.member
        connection = 'not connected'
        if m is not None:
            connection = 'connected' if m.ready else 'reconnecting'
        position = self.location.position if self.location else None
        return {
            'board': self.label,
            'connection': connection,
            'connections': m.connections if m else 0,
            'boards': sorted(self.book.load()),
            'status': self.status,
            'scan': self.adverts,
            'activity': self.activity,
            'notices': list(self.notices),
            'passkey_wanted': self.passkey_wanted,
            'groups': [self._group_view(g) for g in (self.groups.groups if self.groups else [])],
            'chats': [self._chat_view(c) for c in (self.direct.chats if self.direct else [])],
            'invite': self.invite,
            'chat_code': self.chat_code,
            'update_needed': m.update_needed if m else None,
            'open': self.open,
            'test_position': {'lat': self.test_position.latitude_e4 / 10_000,
                              'lon': self.test_position.longitude_e4 / 10_000},
            'requests': self.requests,
            'position': None if position is None else {'lat': position.latitude_e4 / 10_000,
                                                       'lon': position.longitude_e4 / 10_000},
            'conversations': self.conversations,
        }

    def _group_view(self, g) -> dict:
        key, admin = f'g:{g.short_id}', self.groups.admins.get(g.group_id)
        return {'slot': g.slot, 'key': key, 'name': g.name or '(no name)', 'id': g.short_id,
                'rule': g.location_rule, 'state': g.state, 'admin': admin, 'sharing': self._sharing_view(key),
                'coming': [f'{n} text{"" if n == 1 else "s"} from {who} still coming'
                           for who, n in self.coming.get(key, [])],
                'members': [{'name': m.alias, 'admin': m.administrator, 'device_id': m.device_id}
                            for m in g.members]}

    def _chat_view(self, c) -> dict:
        key = f'c:{c.device_id}'
        return {'slot': c.slot, 'key': key, 'name': c.label(), 'device_id': c.device_id,
                'state': STATE_WORDS.get(c.state, c.state), 'ready': c.ready, 'sharing': self._sharing_view(key),
                'position': self.peer_positions.get(key)}

    def _sharing_view(self, key: str) -> dict:
        reply = self.sharing.get(key)
        on = None if reply is None or reply.status != 'ok' else bool(reply.flags & loc.FLAG_SHARING)
        return {'on': on, 'words': sharing_words(reply),
                'fix': on and bool(reply.flags & (loc.FLAG_BOARD_FIX | loc.FLAG_PHONE_FIX))}

    def _open(self, key: str) -> None:
        self.open = {'key': key, 'n': self.open['n'] + 1}

    def _say(self, text: str) -> None:
        self.activity = text.rstrip('.')

    def notice(self, text: str, level: str = 'info') -> None:
        self.notices.appendleft({'time': _now(), 'level': level, 'text': text})

    def _conversation(self, key: str, title: str) -> list:
        entry = self.conversations.setdefault(key, {'title': title, 'messages': []})
        entry['title'] = title
        return entry['messages']

    def _add(self, key: str, title: str, message: dict) -> dict:
        messages = self._conversation(key, title)
        message.setdefault('time', _now())
        messages.append(message)
        del messages[:-MAX_MESSAGES]
        return message

    # ------------------------------------------------------------ actions

    async def act(self, name: str, args: dict) -> dict:
        """Run one action from the page. Short ones answer at once; long ones keep running and report later."""
        handler = getattr(self, f'_do_{name}', None)
        if handler is None:
            return {'ok': False, 'error': 'The page asked for something this tool does not know.'}
        if name in ('passkey', 'cancel', 'invite_check'):
            return await self._run_safely(name, handler(args), clear_activity=False)
        if self._task is not None and not self._task.done():
            return {'ok': False, 'error': f'Still busy: {self.activity or "working"}. Wait for it to finish.'}
        self.log.write('gui_action', action=name)
        task = asyncio.get_running_loop().create_task(self._run_safely(name, handler(args)))
        self._task, self._task_name = task, name
        done, _ = await asyncio.wait({task}, timeout=QUICK_S)
        if done:
            return task.result()
        return {'ok': True, 'pending': True}

    async def _run_safely(self, name: str, coro, clear_activity: bool = True) -> dict:
        try:
            message = await coro
            if isinstance(message, dict):
                return {'ok': True, **message}
            if message:
                self.notice(message)
            return {'ok': True, 'message': message}
        except asyncio.CancelledError:
            self.notice('Stopped.')
            return {'ok': False, 'error': 'Stopped.'}
        except (Refused, SessionError) as error:
            text = str(error).strip("'\"") or 'That did not work.'
            text = text[0].upper() + text[1:]
            self.log.write('gui_action_failed', action=name, error=text)
            self.notice(text, 'error')
            return {'ok': False, 'error': text}
        except Exception as error:  # noqa: BLE001 - the page shows words, the log keeps the type
            text = self._plain_error(error)
            self.log.write('gui_action_failed', action=name, error=type(error).__name__)
            self.notice(text, 'error')
            return {'ok': False, 'error': text}
        finally:
            if clear_activity:
                self.activity = None

    async def _do_cancel(self, _args) -> str:
        if self._task is None or self._task.done():
            return ''
        self._task.cancel()
        self.chat_code = None
        return ''

    @staticmethod
    def _plain_error(error: Exception) -> str:
        kind = type(error).__name__
        if isinstance(error, (ValueError, KeyError, TypeError)):
            return 'The page sent something the tool could not read. Check what you typed.'
        if any(c.__name__ == 'TransportError' for c in type(error).__mro__):
            return str(error)[:1].upper() + str(error)[1:]
        if isinstance(error, (asyncio.TimeoutError, TimeoutError)):
            return 'The board did not answer in time.'
        if kind.startswith('Bleak') or isinstance(error, OSError):
            return 'Bluetooth could not reach the board. Check that Bluetooth is on and the board is near.'
        return f'Something went wrong ({kind}). The log has the details.'

    def _need_board(self) -> None:
        if self.member is None:
            raise Refused('Connect to a board first.')
        if not self.member.ready:
            raise Refused('The board is reconnecting. Wait until it shows connected.')

    def _need_current(self) -> None:
        self._need_board()
        if self.member.update_needed:
            raise Refused(self.member.update_needed)

    # ---- device

    def _t(self):
        if self._transport is None:
            from . import transport  # noqa: PLC0415 - needs Bluetooth packages
            self._transport = transport
        return self._transport

    async def _do_scan(self, _args) -> str:
        self.activity = 'Looking for boards (10 seconds)'
        adverts = await self._t().scan(10.0)
        saved = {v: k for k, v in self.book.load().items()}
        self.adverts = [{'pairable': a.pairable, 'setup_code': a.setup_code, 'signal': a.rssi,
                         'saved_as': saved.get(a.address.upper())} for a in adverts]
        return f'Found {len(adverts)} MeshTrail board' + ('' if len(adverts) == 1 else 's') + '.'

    async def _do_pair(self, args) -> str:
        code = str(args.get('code', '')).strip().upper()
        label = '-'.join(str(args.get('label', '')).split())
        if len(code) != 6:
            raise Refused('Type the 6-character setup code the board shows.')
        if not label:
            raise Refused('Give the board a name for this PC, like board-c.')
        if len(label) > 32 or not label.replace('-', '').replace('_', '').isalnum() or not label.isascii():
            raise Refused('A board name here is letters, digits and dashes, like board-c.')
        self.activity = 'Looking for the board with that setup code'
        address = None
        for _ in range(6):
            found = [a for a in await self._t().scan(10.0) if a.pairable and (a.setup_code or '').upper() == code]
            if found:
                address = found[0].address
                break
        if address is None:
            raise Refused('No board with that setup code. Restart the board: it can pair for 60 seconds after it '
                          'starts.')
        self.activity = 'Pairing: type the six-digit passkey the board shows'
        self._passkey = None
        self._passkey_ready.clear()

        def ask() -> str:
            self.passkey_wanted = True
            try:
                if not self._passkey_ready.wait(PASSKEY_WAIT_S):
                    return ''
                return self._passkey or ''
            finally:
                self.passkey_wanted = False
                self._passkey = None
        result = await self._t().pair_with_passkey(address, ask)
        self.log.write('gui_paired', result=result)
        self.book.save(label, address)
        self.notice(f'Paired with the board, saved as {label}.')
        return await self._do_connect({'label': label})

    async def _do_passkey(self, args) -> str:
        digits = str(args.get('passkey', '')).strip()
        if not self.passkey_wanted:
            raise Refused('No pairing is waiting for a passkey.')
        if len(digits) != 6 or not digits.isdigit():
            raise Refused('The passkey is six digits.')
        self._passkey = digits
        self._passkey_ready.set()
        return ''

    async def _do_connect(self, args) -> str:
        label = str(args.get('label', '')).strip()
        if not label:
            raise Refused('Choose a saved board.')
        await self._close_board()
        self.activity = f'Connecting to {label}'
        try:
            member = await self._open_board(label, log=self._log_factory(label),
                                            warn=lambda text: self.notice(f'Warning: {text}.', 'error'))
        except ClaimDenied:
            raise Refused('The board refused this PC: it belongs to another phone or PC now.') from None
        self.member, self.label = member, label
        self.groups, self.direct, self.location = GroupClient(member), DirectClient(member), LocationClient(member)
        self.status = None
        if self._last is not None and self._last[0] == label:
            # The same board again: go on with its messages, and with the texts still on their way.
            _, groups, direct = self._last
            self.groups.seen, self.groups.sent, self.groups.pending = groups.seen, groups.sent, groups.pending
            self.direct.adopt(direct)
        else:
            self.conversations.clear()
            self._sent.clear()
        self._last = (label, self.groups, self.direct)
        self._seen_connections = member.connections
        member.on_ready.append(lambda: self.notice('The board is connected again.'))
        self.activity = 'Reading the board'
        self._poller = asyncio.get_running_loop().create_task(self._poll_forever())
        await self._do_status({})
        if member.update_needed:
            raise Refused(member.update_needed)
        await self._read_all()
        return f'Connected to {label}.'

    async def _do_forget(self, args) -> str:
        """Remove the pairing from Windows, so the board can be paired again. The board keeps its own half."""
        label = str(args.get('label', '')).strip()
        if label not in self.book.load():
            raise Refused('Choose a saved board.')
        if self.label == label:
            await self._close_board()
        self.activity = 'Removing the pairing'
        result = await self._t().unpair(self.book.address(label))
        self.log.write('gui_unpaired', result=result)
        self.book.forget(label)
        self._last = None
        return f'{label} is no longer paired with this PC.'

    async def _do_disconnect(self, _args) -> str:
        await self._close_board()
        return 'Disconnected.'

    async def _close_board(self) -> None:
        if self._poller is not None:
            self._poller.cancel()
            self._poller = None
        if self.member is not None:
            await self.member.close()
        self.member = self.label = None
        self.groups = self.direct = self.location = None
        self.status = self.invite = self.chat_code = None
        self.requests = []
        self.sharing, self.coming, self.peer_positions = {}, {}, {}

    async def _read_all(self) -> None:
        await self.groups.refresh()
        await self.direct.refresh()
        for key in self._shareable():
            await self._read_sharing(key)

    async def _do_status(self, _args) -> str:
        self._need_board()
        self.activity = 'Reading status'
        s = await self.member.status()
        self.status = {
            'name': s.name, 'public_name': s.public_name, 'battery': None if s.battery_percent is None else
            f'{s.battery_percent}% ({s.battery_mv} mV)', 'power': s.power_source or s.power,
            'gps': s.gnss + (f', {s.gnss_satellites} satellites' if s.gnss_satellites is not None else ''),
            'firmware': s.firmware_version, 'radio': s.radio, 'location_sharing': s.location_sharing,
            'version_check': s.compatibility, 'region': await self._region_text()}
        return ''

    async def _region_text(self) -> str:
        try:
            r = await self.member.region()
        except (SessionError, asyncio.TimeoutError, TimeoutError):
            return 'could not read'
        return r.label if r.selection_id else 'none saved (the board does not transmit)'

    async def _do_region(self, args) -> str:
        self._need_board()
        if str(args.get('region', '')).upper() != 'US915':
            raise Refused('V1 uses US915 only.')
        self.activity = 'Saving the radio region'
        reply = await self.member.set_region(1)
        if reply.kind != 0x82:
            from .codec import REGION_REASONS  # noqa: PLC0415
            raise Refused(f'The board did not save the region: {REGION_REASONS.get(reply.status, "refused")}.')
        await self._do_status({})
        return 'Radio region saved: US915. The board may transmit now.'

    async def _do_device_name(self, args) -> str:
        self._need_board()
        name = str(args.get('name', '')).strip()
        if not name:
            raise Refused('Type a name.')
        reply = await self.member.set_device_name(name)
        if reply.kind != 0x82:
            raise Refused('The board did not take that name.')
        await self._do_status({})
        return 'Your name saved.'

    async def _do_public_name(self, args) -> str:
        self._need_board()
        name = str(args.get('name', '')).strip()
        if not name:
            raise Refused('Type a name.')
        reply = await self.member.set_public_name(name, True)
        if reply.kind != 0x82:
            raise Refused('The board did not take that name.')
        await self._do_status({})
        return 'Nearby name saved.'

    # ---- groups

    def _group(self, args):
        self._need_current()
        try:
            return self.groups.find(str(args.get('slot', '')))
        except SessionError:
            raise Refused('That group is no longer on the board.') from None

    async def _do_groups(self, _args) -> str:
        self._need_current()
        self.activity = 'Reading groups'
        await self.groups.refresh()
        return ''

    async def _do_group_create(self, args) -> str:
        self._need_current()
        rule = str(args.get('rule', 'off'))
        if rule not in ('off', 'preferred', 'required'):
            raise Refused('Choose a location rule.')
        self.activity = 'Creating the group'
        g = await self.groups.create(str(args.get('name', '')).strip() or None, rule, bool(args.get('agree')))
        self._open(f'g:{g.short_id}')
        return f'Group "{g.name}" created.'

    async def _do_invite(self, args) -> str:
        g = self._group(args)
        label = str(args.get('label', '')).strip() or 'Invite'
        self.activity = 'Making an invitation'
        text = await self.groups.invite(g, label)
        self.invite = {'group': g.name, 'code': text, 'qr': qr_svg(text), 'made': _now()}
        return 'Invitation ready. It works once, for 3 minutes.'

    async def _do_invite_check(self, args) -> dict:
        invite = GroupClient.review(str(args.get('code', '')))
        return {'label': invite.label, 'rule': invite.location_rule}

    async def _do_join(self, args) -> str:
        self._need_current()
        code = str(args.get('code', ''))
        invite = GroupClient.review(code)
        agree = bool(args.get('agree'))
        if invite.location_rule == 'required' and not agree:
            raise Refused('This group requires location sharing. Agree to share to join.')
        self.activity = f'Joining "{invite.label}"'
        g = await self.groups.join(code, agree and invite.location_rule != 'off', 180.0, say=self._say)
        if g is None:
            return ("Joined. The group shows here once the administrator's device has sent its list. "
                    'Nothing to press.')
        return await self._joined(g)

    async def _joined(self, g) -> str:
        await self._read_sharing(f'g:{g.short_id}')
        self._open(f'g:{g.short_id}')
        return f'Joined "{g.name}".'

    async def _group_change(self, args, what: str) -> str:
        g = self._group(args)
        self.activity = 'Updating the group'
        await getattr(self.groups, what)(g)
        return {'leave': 'Leave sent. The group stays until the administrator\'s new list arrives.',
                'end': 'Group ended.', 'stop_trust': 'Group removed from this board.',
                'forget': 'Cleared. Its place is free.'}[what]

    async def _do_group_leave(self, args) -> str:
        return await self._group_change(args, 'leave')

    async def _do_group_end(self, args) -> str:
        return await self._group_change(args, 'end')

    async def _do_group_remove(self, args) -> str:
        return await self._group_change(args, 'stop_trust')

    async def _do_group_clear(self, args) -> str:
        return await self._group_change(args, 'forget')

    async def _do_group_share(self, args) -> str:
        g, on = self._group(args), bool(args.get('on'))
        if g.location_rule == 'off':
            raise Refused('Location sharing is off in this group.')
        if not on and g.location_rule == 'required' and g.active:
            raise Refused('This group requires sharing. To stop, ' +
                          ('end' if self.groups.admins.get(g.group_id) else 'leave') + ' the group.')
        reply = await self.groups.share(g, on)
        await self._read_sharing(f'g:{g.short_id}')
        if reply.status != 'ok':
            raise Refused(SHARE_REFUSED)
        return f'Location sharing with "{g.name}" is {"on" if on else "off"}.'

    async def _do_group_send(self, args) -> str:
        g = self._group(args)
        text = str(args.get('text', '')).strip()
        if not text:
            raise Refused('Enter a message before sending.')
        if len(text.encode('utf-8')) > 80:
            raise Refused('Shorten your message before sending.')
        sent = await self.groups.send(g, text)
        self._sent.append((self._add(f'g:{g.short_id}', g.name, {'mine': True, 'from': 'You', 'text': text,
                                                                 'state': sent.words()}), sent))
        return ''

    # ---- direct chats

    def _chat(self, args):
        self._need_current()
        try:
            return self.direct.find(str(args.get('slot', '')))
        except SessionError:
            raise Refused('That chat is no longer on the board.') from None

    async def _do_chats(self, _args) -> str:
        self._need_current()
        await self.direct.refresh()
        return ''

    async def _do_chat_start(self, _args) -> str:
        self._need_current()
        code = DirectClient.new_code()
        self.chat_code = f'{code // 1000:03d} {code % 1000:03d}'
        self.activity = 'Waiting for the other person to type the code'
        try:
            return await self._chat_ready(await self.direct.by_code(d.ROLE_START, code, say=self._chat_say))
        finally:
            self.chat_code = None

    async def _do_chat_join(self, args) -> str:
        self._need_current()
        code = ''.join(ch for ch in str(args.get('code', '')) if ch.isdigit())
        if len(code) != 6:
            raise Refused('The code is six digits.')
        self.activity = 'Looking for the other device'
        return await self._chat_ready(await self.direct.by_code(d.ROLE_JOIN, int(code), say=self._chat_say))

    async def _do_chat_answer(self, args) -> str:
        self._need_current()
        try:
            request_id = int(args.get('id', 0))
        except (TypeError, ValueError):
            raise Refused('That chat request is no longer there.') from None
        self.activity = 'Starting the chat'
        self.requests = [r for r in self.requests if r['id'] != request_id]
        return await self._chat_ready(await self.direct.answer_request(request_id, say=self._chat_say))

    def _chat_say(self, text: str) -> None:
        if text.startswith('Setting up'):
            self.chat_code = None  # the code did its work
        self._say(text)

    async def _chat_ready(self, chat) -> str:
        await self._read_sharing(f'c:{chat.device_id}')
        self._open(f'c:{chat.device_id}')
        return f'Chat with {chat.label()} is ready.'

    async def _do_chat_send(self, args) -> str:
        c = self._chat(args)
        text = str(args.get('text', '')).strip()
        sent = await self.direct.send(c, text)
        self._sent.append((self._add(f'c:{c.device_id}', c.label(), {'mine': True, 'from': 'You', 'text': text,
                                                                     'state': self.direct.words(sent)}), sent))
        return ''

    async def _do_chat_end(self, args) -> str:
        c = self._chat(args)
        await self.direct.end(c)
        return f'Chat with {c.label()} ended.'

    async def _do_chat_block(self, args) -> str:
        c = self._chat(args)
        await self.direct.block(c)
        return f'{c.label()} is blocked.'

    async def _do_chat_share(self, args) -> str:
        c = self._chat(args)
        on = bool(args.get('on'))
        if on and not c.ready:
            raise Refused('The chat is not ready yet.')
        reply = await self.location.direct_share(c.binding.scope, c.generation, on)
        await self._read_sharing(f'c:{c.device_id}')
        if reply.status != 'ok':
            raise Refused(SHARE_REFUSED)
        return f'Location sharing with {c.label()} is {"on" if on else "off"}.'

    async def _do_position(self, args) -> str:
        self._need_current()
        if args.get('off'):
            self.location.position = None
            self.log.write('test_position', on=False)
            return 'Test position off.'
        try:
            if 'lat' in args or 'lon' in args:
                self.test_position = parse_degrees(str(args.get('lat', '')), str(args.get('lon', '')))
            self.location.position = self.test_position
        except ValueError:
            raise Refused('Type the latitude and longitude as numbers in degrees, with a dot for decimals.') from None
        self.log.write('test_position', on=True)
        reply = await self.location.send_position()
        for key in self._shareable():
            await self._read_sharing(key)
        if reply.status != 'ok':
            return 'The board did not take the test position yet. It is sent again every 5 seconds.'
        return 'Test position on. Only the groups and chats you share with get it.'

    def _shareable(self) -> list:
        """Where this PC's location can go: active groups with a location rule, and Ready chats."""
        return [f'g:{g.short_id}' for g in self.groups.groups if g.active and g.location_rule != 'off'] + \
            [f'c:{c.device_id}' for c in self.direct.chats if c.ready]

    async def _read_sharing(self, key: str) -> None:
        g = next((g for g in self.groups.groups if f'g:{g.short_id}' == key), None)
        c = next((c for c in self.direct.chats if f'c:{c.device_id}' == key), None)
        if g is not None:
            self.sharing[key] = await self.groups.share_state(g)
        elif c is not None:
            self.sharing[key] = await self.location.direct_state(c.binding.scope, c.generation)

    # ------------------------------------------------------------ background

    async def _poll_forever(self) -> None:
        while True:
            await asyncio.sleep(POLL_S)
            if self.member is None or not self.member.ready:
                continue
            if self._task is not None and not self._task.done() and self._task_name not in WAITING_ACTIONS:
                continue  # an action is talking to the board; the next round reads
            try:
                await self.poll_once()
            except Exception as error:  # noqa: BLE001 - keep polling; the log keeps the type
                self.log.write('gui_poll_failed', error=type(error).__name__)

    async def poll_once(self) -> None:
        """New texts, how far sent texts got, chat requests, shared positions, the test position."""
        if self.member.update_needed:
            return
        self._rounds += 1
        if self.member.connections != self._seen_connections or self._rounds % READ_AGAIN_ROUNDS == 0:
            self._seen_connections = self.member.connections
            await self.groups.refresh()
            await self.direct.refresh()
        elif any(not c.ready for c in self.direct.chats):
            await self.direct.refresh()
        if self.groups.pending is not None and (self._task is None or self._task.done()):
            joined = await self.groups.settle_join()
            if joined is not None:
                self.notice(await self._joined(joined))
        await self.location.tick()
        for r in await self.groups.receive():
            g = r.group
            key = f'g:{g.short_id}' if g else 'g:?'
            self._add(key, g.name if g else 'A group', {'mine': False, 'from': r.sender, 'text': r.text,
                                                         'missed_before': r.missing_before})
        for sent in [s for s in self.groups.sent if s.due()]:
            await self.groups.delivery(sent)
        for chat in [c for c in self.direct.chats if c.ready]:
            for text in await self.direct.receive(chat):
                self._add(f'c:{chat.device_id}', chat.label(), {'mine': False, 'from': chat.label(), 'text': text})
            await self.direct.pump(chat)
        for message, sent in self._sent:
            message['state'] = self.direct.words(sent) if hasattr(sent, 'peer') else sent.words()
        self.requests = [{'id': rid, 'name': name, 'seconds_left': remaining // 1000}
                         for rid, name, remaining in await self.direct.requests()]
        places = self._shareable()
        self.sharing = {k: v for k, v in self.sharing.items() if k in places}
        if places:
            self._share_turn += 1
            await self._read_sharing(places[self._share_turn % len(places)])
        await self._coming_once()
        if self._rounds % 3 == 0:
            await self.peer_positions_once()

    async def _coming_once(self) -> None:
        active = [g for g in self.groups.groups if g.active]
        if active and time.monotonic() - self._coming_at >= COMING_S:
            self._coming_at = time.monotonic()
            self._coming_turn += 1
            g = active[self._coming_turn % len(active)]
            self.coming[f'g:{g.short_id}'] = await self.groups.coming(g)

    async def peer_positions_once(self) -> None:
        for chat in [c for c in self.direct.chats if c.ready]:
            found = await self.direct.peer_location(chat)
            self.peer_positions[f'c:{chat.device_id}'] = found

    async def close(self) -> None:
        if self._task is not None:
            self._task.cancel()
        await self._close_board()


# ---------------------------------------------------------------- the local web server

class GuiServer:
    def __init__(self, app: GuiApp, port: int = 0):
        self.app = app
        self.token = secrets.token_urlsafe(24)
        self.nonce = secrets.token_urlsafe(16)
        self._port = port
        self.port = 0
        self._server = None

    @property
    def url(self) -> str:
        return f'http://127.0.0.1:{self.port}/?t={self.token}'

    async def start(self) -> None:
        self._server = await asyncio.start_server(self._client, '127.0.0.1', self._port)
        self.port = self._server.sockets[0].getsockname()[1]

    async def stop(self) -> None:
        if self._server is not None:
            self._server.close()
            await self._server.wait_closed()

    async def _client(self, reader: asyncio.StreamReader, writer: asyncio.StreamWriter) -> None:
        try:
            status, ctype, body, extra = await self.handle(reader)
        except Exception:  # noqa: BLE001 - never a stack trace to the page
            status, ctype, body, extra = 400, 'text/plain; charset=utf-8', b'Bad request', {}
        head = [f'HTTP/1.1 {status} {"OK" if status == 200 else "Error"}', f'Content-Type: {ctype}',
                f'Content-Length: {len(body)}', 'Cache-Control: no-store', 'X-Content-Type-Options: nosniff',
                'Referrer-Policy: no-referrer', 'X-Frame-Options: DENY', 'Connection: close']
        head += [f'{k}: {v}' for k, v in extra.items()]
        writer.write(('\r\n'.join(head) + '\r\n\r\n').encode('ascii') + body)
        try:
            await writer.drain()
        finally:
            writer.close()

    async def handle(self, reader: asyncio.StreamReader):
        line = (await reader.readline()).decode('ascii', 'replace').strip()
        method, target, _ = (line.split(' ') + ['', '', ''])[:3]
        headers = {}
        while True:
            raw = (await reader.readline()).decode('latin-1').strip()
            if not raw:
                break
            name, _, value = raw.partition(':')
            headers[name.strip().lower()] = value.strip()
        length = int(headers.get('content-length', '0') or 0)
        if length > MAX_BODY:
            return 413, 'text/plain; charset=utf-8', b'Too large', {}
        body = await reader.readexactly(length) if length else b''
        return await self.route(method, target, headers, body)

    def _allowed_host(self, headers: dict) -> bool:
        return headers.get('host') in (f'127.0.0.1:{self.port}', f'localhost:{self.port}')

    async def route(self, method: str, target: str, headers: dict, body: bytes):
        """The whole HTTP surface: the page (token in the address), its state, and its actions."""
        text = 'text/plain; charset=utf-8'
        if not self._allowed_host(headers):
            return 403, text, b'Open the address the tool printed.', {}
        url = urlsplit(target)
        if method == 'GET' and url.path == '/':
            if not secrets.compare_digest(parse_qs(url.query).get('t', [''])[0], self.token):
                return 403, text, b'Open the address the tool printed (it carries a key for this run).', {}
            page = PAGE.read_text(encoding='utf-8').replace('__TOKEN__', self.token).replace('__NONCE__',
                                                                                              self.nonce)
            csp = (f"default-src 'none'; script-src 'nonce-{self.nonce}'; style-src 'unsafe-inline'; "
                   "img-src data:; connect-src 'self'; base-uri 'none'; form-action 'none'")
            return 200, 'text/html; charset=utf-8', page.encode('utf-8'), {'Content-Security-Policy': csp}
        if not url.path.startswith('/api/'):
            return 404, text, b'Not found', {}
        if not secrets.compare_digest(headers.get('x-token', ''), self.token):
            return 403, text, b'Wrong key', {}
        if method == 'GET' and url.path == '/api/state':
            return 200, 'application/json', json.dumps(self.app.state()).encode('utf-8'), {}
        if method == 'POST' and url.path == '/api/action':
            if headers.get('content-type', '').split(';')[0] != 'application/json':
                return 415, text, b'JSON only', {}
            request = json.loads(body.decode('utf-8') or '{}')
            name = str(request.get('name', ''))
            args = request.get('args') or {}
            if not name.replace('_', '').isalnum() or not isinstance(args, dict):
                return 400, text, b'Bad request', {}
            result = await self.app.act(name, args)
            return 200, 'application/json', json.dumps(result).encode('utf-8'), {}
        return 404, text, b'Not found', {}


def only_one() -> Optional[socket.socket]:
    """Held while the tool runs, so a second double-click does not fight over the board. None: one runs already."""
    held = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    if sys.platform == 'win32':
        held.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
    try:
        held.bind(('127.0.0.1', ONE_AT_A_TIME_PORT))
    except OSError:
        held.close()
        return None
    return held


async def run_gui(open_browser: bool = True, port: int = 0) -> int:
    held = only_one()
    if held is None:
        print('MeshTrail PC member is running already. Look for its page in your browser, or copy the address from')
        print('its window. To start fresh, close that window first.')
        return 1
    app = GuiApp()
    server = GuiServer(app, port)
    await server.start()
    print('MeshTrail PC member is running. Your browser opens it; if not, open this address:')
    print(f'  {server.url}')
    print('Close this window (or press Ctrl+C) to stop.')
    app.log.write('gui_started', port=server.port)
    if open_browser:
        webbrowser.open(server.url)
    try:
        await asyncio.Event().wait()
    finally:
        await app.close()
        await server.stop()
        held.close()
