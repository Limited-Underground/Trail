"""The server's end of the gateway link, for the bench: run a gateway board's groups from a terminal.

Test only, never released. The gateway board (docs/firmware/GATEWAY_BUILD_PROFILE.md) connects to this program
instead of MeshTrail Server; it then takes the dev-1 commands of docs/firmware/GATEWAY_LINK_COMMANDS.md.
With --server the board's positions and texts are also passed on to a real server, so they still reach its map.

    python tools/gateway_link_client.py --port 8090 --server ts-002.lan

Only the person at this terminal can give commands; the network side takes one gateway link and nothing else.
The link itself is plain, as dev-0 is: use it on the bench LAN only. Nothing is written to disk. The invite code
is shown as a QR page on 127.0.0.1 under a random address. Standard library; `segno` draws the QR if installed.
"""
from __future__ import annotations

import argparse
import base64
import datetime as _dt
import hashlib
import html
import json
import os
import re
import secrets
import shlex
import socket
import struct
import sys
import threading
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any, Callable, Optional

PATH = '/api/gateway/link'
MAX_FRAME = 8 * 1024
MAX_COMMAND = 1000
RESULT_WAIT_S = 10.0
SILENT_S = 90.0
RELAY_RETRY_S = 5.0
WS_GUID = b'258EAFA5-E914-47DA-95CA-C5AB0DC85B11'
OP_TEXT, OP_CLOSE, OP_PING, OP_PONG = 1, 8, 9, 10
RULES = ('off', 'optional', 'required')

HELP = """Commands (GROUP: its number in the last list, its name or its id; MEMBER: a name or the start of the key):
  list                          groups the board holds
  create NAME RULE              RULE: off, optional or required (location sharing); quote a name with spaces
  invite GROUP [LABEL]          show the invite as a QR code
  code                          print the last invite as text, to paste in the app
  roster GROUP                  members, who is connected, when last heard
  send GROUP TEXT               a group text from the gateway
  delivery GROUP [NUMBER]       how far a text went (the last one sent; 0: the group's end)
  remove GROUP MEMBER           take a member out
  dsend GROUP MEMBER TEXT       a private text to one member (made-up texts only: this link is not protected)
  ddelivery | dcancel GROUP MEMBER [NUMBER]   how far a private text went | take a waiting one back
  dstatus | dcheck GROUP MEMBER can it get private texts | ask its board again
  end GROUP | forget GROUP      end a group for everyone | clear an ended group from the board
  again                         send the last command again with the same id (must not run twice)
  raw NAME [FIELD=VALUE ...]    any command, unchecked, to see the board refuse it
  drop                          close the link; the board reconnects by itself
  help | quit"""


class LinkError(Exception):
    pass


def ws_accept(key: str) -> str:
    return base64.b64encode(hashlib.sha1(key.encode('ascii') + WS_GUID).digest()).decode('ascii')


class WebSocket:
    """One WebSocket over a connected socket. `client` masks what it sends and refuses masked frames."""

    def __init__(self, sock: socket.socket, client: bool, rest: bytes = b''):
        self.sock, self.client, self.buffer = sock, client, rest
        self._send_lock = threading.Lock()

    def send(self, payload: bytes, opcode: int = OP_TEXT) -> None:
        size, mask_bit = len(payload), 0x80 if self.client else 0
        if size < 126:
            head = struct.pack('!BB', 0x80 | opcode, mask_bit | size)
        else:
            head = struct.pack('!BBH', 0x80 | opcode, mask_bit | 126, size)
        if self.client:
            mask = os.urandom(4)
            payload = mask + bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        with self._send_lock:
            self.sock.sendall(head + payload)

    def send_json(self, message: dict) -> None:
        self.send(json.dumps(message, ensure_ascii=False, separators=(',', ':')).encode('utf-8'))

    def _take(self, size: int) -> bytes:
        while len(self.buffer) < size:
            data = self.sock.recv(4096)
            if not data:
                raise LinkError('the other end closed the link')
            self.buffer += data
        out, self.buffer = self.buffer[:size], self.buffer[size:]
        return out

    def receive(self) -> bytes:
        """The next text message; answers pings. Raises LinkError or OSError when the link ends."""
        while True:
            first, second = self._take(2)
            size = second & 0x7F
            if size == 126:
                size = struct.unpack('!H', self._take(2))[0]
            if not first & 0x80 or first & 0x70 or size > MAX_FRAME or size == 127:
                raise LinkError('a frame this client does not take (split, too long or with reserved bits)')
            if bool(second & 0x80) == self.client:
                raise LinkError('wrong masking')
            mask = self._take(4) if second & 0x80 else b''
            payload = self._take(size)
            if mask:
                payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
            opcode = first & 0x0F
            if opcode == OP_TEXT:
                return payload
            if opcode == OP_PING:
                self.send(payload, OP_PONG)
            elif opcode == OP_CLOSE:
                raise LinkError('the other end closed the link')
            elif opcode != OP_PONG:
                raise LinkError(f'unexpected frame type {opcode}')

    def close(self) -> None:
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        self.sock.close()


def _read_head(sock: socket.socket) -> tuple[str, dict, bytes]:
    data = b''
    while b'\r\n\r\n' not in data:
        more = sock.recv(1024)
        if not more or len(data) > 8192:
            raise LinkError('no WebSocket opening')
        data += more
    head, rest = data.split(b'\r\n\r\n', 1)
    first, *lines = head.decode('latin-1').split('\r\n')
    fields = {k.strip().lower(): v.strip() for k, _, v in (line.partition(':') for line in lines)}
    return first, fields, rest


def accept_link(sock: socket.socket) -> WebSocket:
    first, fields, rest = _read_head(sock)
    key = fields.get('sec-websocket-key', '')
    if first != f'GET {PATH} HTTP/1.1' or fields.get('upgrade', '').lower() != 'websocket' or not key:
        sock.sendall(b'HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n')
        raise LinkError('a connection that is not a gateway link')
    sock.sendall(('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                  f'Sec-WebSocket-Accept: {ws_accept(key)}\r\n\r\n').encode('ascii'))
    return WebSocket(sock, client=False, rest=rest)


def dial_link(host: str, port: int, timeout: float = 10.0) -> WebSocket:
    sock = socket.create_connection((host, port), timeout=timeout)
    try:
        key = base64.b64encode(os.urandom(16)).decode('ascii')
        name = host if port == 80 else f'{host}:{port}'
        sock.sendall((f'GET {PATH} HTTP/1.1\r\nHost: {name}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                      f'Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n').encode('ascii'))
        first, fields, rest = _read_head(sock)
        if not first.startswith('HTTP/1.1 101') or fields.get('sec-websocket-accept') != ws_accept(key):
            raise LinkError(f'the server did not open the link ({first})')
        sock.settimeout(SILENT_S)
        return WebSocket(sock, client=True, rest=rest)
    except BaseException:
        sock.close()
        raise


class Relay:
    """Passes the board's hello, positions and texts to a real server, and the server's answers back. The server
    sees a dev-0 gateway: commands and events stay between the board and this program."""

    KINDS = ('position', 'position_gone', 'group_text', 'ping')

    def __init__(self, host: str, port: int, answer: Callable[[dict], None], say: Callable[[str], None],
                 retry_s: float = RELAY_RETRY_S):
        self.host, self.port, self.answer, self.say, self.retry_s = host, port, answer, say, retry_s
        self._hello: Optional[dict] = None
        self._link: Optional[WebSocket] = None
        self._stop = threading.Event()
        self._have_hello = threading.Event()
        threading.Thread(target=self._run, daemon=True).start()

    def hello(self, message: dict) -> None:
        self._hello = {k: v for k, v in message.items() if k not in ('protocol', 'boot')}
        self.send(self._hello)  # a link that is already open; a new one starts with it (_run)
        self._have_hello.set()

    def send(self, message: dict) -> bool:
        """False when the server is not there: the board keeps the message and sends it again."""
        link = self._link
        if link is None:
            return False
        try:
            link.send_json(message)
            return True
        except OSError:
            return False

    def close(self) -> None:
        self._stop.set()
        self._have_hello.set()
        if self._link:
            self._link.close()

    def _run(self) -> None:
        self._have_hello.wait()
        reported = False
        while not self._stop.is_set():
            link = None
            try:
                link = dial_link(self.host, self.port)
                link.send_json(self._hello)
                self._link = link
                self.say(f'passing positions and texts on to {self.host}')
                reported = False
                while True:
                    message = json.loads(link.receive())
                    if message.get('type') in ('ack', 'error'):
                        self.answer(message)
            except (OSError, LinkError, ValueError) as error:
                if not reported and not self._stop.is_set():
                    self.say(f'{self.host} is not reachable ({error}); trying again. The board keeps its texts.')
                reported = True
            finally:
                self._link = None
                if link:
                    link.close()
            self._stop.wait(self.retry_s)


class Desk:
    """The dev-1 server side: one gateway link, its commands and their results, its events."""

    def __init__(self, say: Callable[[str], None], wait_s: float = RESULT_WAIT_S):
        self.say, self.wait_s = say, wait_s
        self.relay: Optional[Relay] = None
        self.link: Optional[WebSocket] = None
        self._taking = threading.Lock()
        self.hello: Optional[dict] = None
        self.groups: list[dict] = []
        self.members: dict[str, list[dict]] = {}
        self.invite: Optional[str] = None
        self.last: Optional[dict] = None
        self.last_number: dict[str, str] = {}
        # Private texts (direct.*): the welcome offers them; the present chat of each member.
        self.direct = False
        self.chats: dict[tuple[str, str], str] = {}
        self._seen: list[str] = []
        self._results: dict[str, dict] = {}
        self._changed = threading.Condition()
        self._run = secrets.token_hex(3)
        self._count = 0

    # --- the link

    def answer(self, message: dict) -> None:
        """An ack or error from the real server, for the board."""
        if message.get('type') == 'error':
            self.say(f"the server refused {message.get('id')}: {message.get('code')}")
        link = self.link
        if link:
            try:
                link.send_json(message)
            except OSError:
                pass

    def serve(self, link: WebSocket) -> None:
        """Runs one gateway link until it ends."""
        link.sock.settimeout(SILENT_S)
        hello = json.loads(link.receive())
        if not isinstance(hello, dict) or hello.get('type') != 'hello':
            raise LinkError('the first message was not hello')
        if self.hello and self.hello.get('boot') != hello.get('boot'):
            self.say('the board restarted: it no longer remembers earlier commands')
        self.hello = hello
        welcome = {'type': 'welcome', 'server': 'MeshTrail gateway test client', 'protocol': 'dev-1'}
        link.send_json({**welcome, 'directMessages': True} if self.direct else welcome)
        if self.relay:
            self.relay.hello(hello)
        with self._taking:
            self.link = link
        level = hello.get('protocol', 'dev-0')
        self.say(f"gateway \"{hello.get('gateway')}\" connected ({hello.get('firmware')}, {level})")
        if level != 'dev-1':
            self.say('this image takes no commands: it needs a dev-1 gateway build')
        try:
            while True:
                self._on_message(link, json.loads(link.receive()))
        finally:
            # A new link may have replaced this one already: that one stays.
            with self._taking:
                if self.link is link:
                    self.link = None

    def _on_message(self, link: WebSocket, message: Any) -> None:
        if not isinstance(message, dict):
            return
        kind, id_ = message.get('type'), message.get('id')
        if kind == 'ping':
            link.send_json({'type': 'pong'})
        elif kind == 'result':
            with self._changed:
                self._results[str(id_)] = message
                self._changed.notify_all()
            return
        elif kind == 'event':
            if self._first(id_):
                if str(message.get('event')).startswith('direct.'):
                    rest = [f'{k} {message[k]}' for k in ('direct', 'number', 'state', 'reason') if k in message]
                    self.say(f"event: {message.get('event')} {str(message.get('member'))[:8]}, "
                             f"{self.group_name(message.get('group'))}, {', '.join(rest)}")
                    link.send_json({'type': 'ack', 'id': id_})
                    return
                who = f" {message.get('name')} ({str(message.get('member'))[:8]})" if message.get('member') else ''
                self.say(f"event: {message.get('event')}{who}, {self.group_name(message.get('group'))}, "
                         f"version {message.get('version')}")
            link.send_json({'type': 'ack', 'id': id_})
            return
        elif kind == 'position':
            if self._first(id_):
                self.say(f"position: {message.get('name')} at {message.get('lat')}, {message.get('lon')}{self._in_group(message)}")
        elif kind == 'position_gone':
            if self._first(id_):
                self.say(f"stopped sharing: {str(message.get('member'))[:8]}{self._in_group(message)}")
        elif kind == 'group_text':
            if self._first(id_):
                self.say(f"text from {message.get('name')} in {self.group_name(message.get('group'))}: "
                         f"{message.get('text')}")
        elif kind == 'direct_text':
            # Never passed on to a server: this link is a bench link.
            if self._first(id_):
                self.say(f"PRIVATE text from {message.get('name')} in {self.group_name(message.get('group'))}, "
                         f"number {message.get('number')}, missing {message.get('missing')}: {message.get('text')}")
            link.send_json({'type': 'ack', 'id': id_})
            return
        elif kind != 'hello':
            self.say(f'a message this client does not know: {kind}')
            return
        if self.relay:
            if kind in Relay.KINDS:
                self.relay.send(message)
        elif kind in ('position', 'position_gone', 'group_text'):
            link.send_json({'type': 'ack', 'id': id_})

    def _in_group(self, message: dict) -> str:
        """The group and age of a position or stop; nothing from an image that does not send them."""
        if 'group' not in message:
            return ''
        return f" in {self.group_name(message['group'])}, heard {message.get('heardAgo')} s ago"

    def _first(self, id_: Any) -> bool:
        if id_ in self._seen:
            return False
        self._seen = (self._seen + [str(id_)])[-200:]
        return True

    def drop(self) -> None:
        if self.link:
            self.link.close()

    # --- commands

    def run(self, command: str, again: bool = False, **fields: str) -> Optional[dict]:
        """Sends one command and waits for its result: after 10 s once more with the same id, as the contract says.
        None when neither got an answer. The command may still have run."""
        if again:
            if not self.last:
                raise LinkError('no command has been sent yet')
            message = self.last
        else:
            self._count += 1
            message = {'type': 'command', 'id': f'c-{self._run}-{self._count}', 'command': command, **fields}
        if len(json.dumps(message, ensure_ascii=False, separators=(',', ':')).encode('utf-8')) > MAX_COMMAND:
            raise LinkError('that command is longer than a gateway takes')
        if not self.link:
            raise LinkError('no gateway is connected')
        self.last, id_ = message, message['id']
        with self._changed:
            self._results.pop(id_, None)
            for _ in range(2):
                link = self.link
                if link:
                    try:
                        link.send_json(message)
                    except OSError:
                        pass
                if self._changed.wait_for(lambda: id_ in self._results, self.wait_s):
                    result = self._results.pop(id_)
                    self._learn(message, result)
                    return result
        return None

    def _learn(self, message: dict, result: dict) -> None:
        if not result.get('ok'):
            return
        command, group = message['command'], str(result.get('group'))
        if command == 'group.list':
            self.groups = result.get('groups') or []
        elif command == 'group.create':
            self.groups.append({'group': group, 'name': message.get('name'), 'rule': message.get('rule'),
                                'state': 'active', 'admin': True, 'version': result.get('version'), 'members': 1})
        elif command == 'group.roster':
            self.members[group] = result.get('members') or []
        elif command == 'group.send':
            self.last_number[group] = str(result.get('number'))
        elif command == 'direct.send':
            self.last_number[f"{group} {result.get('member')}"] = str(result.get('number'))
        elif command == 'direct.status':
            self.chats[group, str(result.get('member'))] = str(result.get('chat') or '')
        elif command == 'group.invite':
            self.invite = result.get('code')

    # --- names a person types

    def group_name(self, group: Any) -> str:
        for g in self.groups:
            if g.get('group') == group and g.get('name'):
                return f"\"{g['name']}\""
        return f'group {group}'

    def group_id(self, text: str) -> str:
        if text.isdigit() and 1 <= int(text) <= len(self.groups):
            return self.groups[int(text) - 1]['group']
        named = [g['group'] for g in self.groups if g.get('name') == text]
        if len(named) == 1:
            return named[0]
        if text.isdigit():
            return text
        raise LinkError(f'more than one group is called "{text}"; use its number' if named
                        else f'no group "{text}"; type list first')

    def member_key(self, group: str, text: str) -> str:
        if re.fullmatch('[0-9a-f]{64}', text):
            return text
        found = [m['member'] for m in self.members.get(group, [])
                 if m.get('name') == text or (len(text) >= 4 and m['member'].startswith(text.lower()))]
        if len(found) == 1:
            return found[0]
        raise LinkError(f'"{text}" is more than one member; use the start of the key' if found
                        else f'no member "{text}"; read the roster first')


class InvitePage:
    """The invite as a QR image on 127.0.0.1, under a random address, in memory only."""

    def __init__(self) -> None:
        self.token, self.body = '', b''
        page = self

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self) -> None:  # noqa: N802
                known = bool(page.token) and secrets.compare_digest(self.path.encode(), f'/{page.token}'.encode())
                body = page.body if known else b'not found'
                self.send_response(200 if known else 404)
                self.send_header('Content-Type', 'text/html; charset=utf-8')
                self.send_header('Content-Length', str(len(body)))
                self.send_header('Cache-Control', 'no-store')
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args: Any) -> None:
                pass

        self.server = ThreadingHTTPServer(('127.0.0.1', 0), Handler)
        self.server.daemon_threads = True
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def show(self, svg: str, group: str, seconds: int) -> str:
        self.token = secrets.token_urlsafe(16)
        until = (_dt.datetime.now() + _dt.timedelta(seconds=seconds)).strftime('%H:%M:%S')
        self.body = (f'<!doctype html><title>MeshTrail invite</title><body style="font:18px sans-serif;'
                     f'text-align:center;background:#fff;color:#000"><h1>Join {html.escape(group)}</h1>{svg}'
                     f'<p>Scan it in the MeshTrail app before {until}.</p>').encode('utf-8')
        return f'http://127.0.0.1:{self.server.server_address[1]}/{self.token}'


def describe(command: str, result: Optional[dict], desk: Desk) -> str:
    """A result in one or more plain lines. The invite code itself is never in it."""
    if result is None:
        return 'NO ANSWER after two tries. It may still have run: read list or roster before trying again.'
    if not result.get('ok'):
        return f"REFUSED: {result.get('code')}"
    if command == 'group.list':
        if not desk.groups:
            return 'OK: the board holds no groups'
        return '\n'.join(['OK'] + [
            f"  {i}. {g.get('name', '(left)')}: {g.get('state')}, sharing {g.get('rule', '-')}, "
            f"{'administrator' if g.get('admin') else 'not administrator'}, version {g.get('version', '-')}, "
            f"{g.get('members', '-')} members, id {g.get('group')}" for i, g in enumerate(desk.groups, 1)])
    if command == 'group.roster':
        lines = [f"OK: {result.get('name')}, {result.get('state')}, sharing {result.get('rule')}, "
                 f"version {result.get('version')}"]
        for m in result.get('members') or []:
            connected = {True: 'connected', False: 'not connected yet', None: 'this gateway'}[m.get('connected')]
            heard = f", heard {m['heardAgo']} s ago" if 'heardAgo' in m else ''
            if 'rssi' in m:
                snr = f", SNR {m['snr']} dB" if 'snr' in m else ''
                heard += f", signal {m['rssi']} dBm{snr} ({m.get('signalAgo')} s ago)"
            if 'direct' in m:
                heard += f", private texts: {m['direct']}"
            lines.append(f"  {m.get('name')} ({m['member'][:8]}): {m.get('role')}, {connected}{heard}")
        return '\n'.join(lines)
    if command == 'group.send':
        return f"OK: number {result.get('number')}, to {result.get('sentTo')}, not connected yet {result.get('noPair')}"
    if command == 'group.delivery':
        return (f"OK: delivered to {result.get('delivered')} of {result.get('total')}, failed {result.get('failed')}, "
                f"not connected yet {result.get('noPair')}")
    if command.startswith('direct.'):
        return 'OK: ' + ', '.join(f'{k} {result[k]}' for k in ('direct', 'chat', 'number', 'state', 'reason', 'lastSent', 'waiting')
                                  if k in result)
    if command == 'group.invite':
        return f"OK: invite for {desk.group_name(result.get('group'))}, {result.get('expiresIn')} s left"
    return f"OK: version {result['version']}" if 'version' in result else 'OK'


def split_words(text: str) -> list[str]:
    """Words, with double quotes around a name with spaces. An apostrophe or a # is an ordinary character."""
    lexer = shlex.shlex(text, posix=True)
    lexer.whitespace_split, lexer.quotes, lexer.escape, lexer.commenters = True, '"', '', ''
    return list(lexer)


class Terminal:
    def __init__(self, desk: Desk, say: Callable[[str], None], open_page: Callable[[str], Any] = webbrowser.open):
        self.desk, self.say, self.open_page = desk, say, open_page
        self.page: Optional[InvitePage] = None

    def line(self, text: str) -> bool:
        """Runs one typed line. False to stop."""
        try:
            words = split_words(text)
            if not words:
                return True
            verb, args = words[0].lower(), words[1:]
            if verb in ('quit', 'exit'):
                return False
            self._do(verb, args)
        except (LinkError, ValueError) as error:
            self.say(f'not sent: {error}')
        return True

    def _do(self, verb: str, args: list[str]) -> None:
        desk = self.desk
        if verb == 'help':
            self.say(HELP)
        elif verb == 'drop':
            desk.drop()
        elif verb == 'code':
            self.say(desk.invite or 'no invite yet')
        elif verb == 'again':
            result = desk.run('', again=True)
            self.say(describe(desk.last['command'], result, desk))
        elif verb == 'raw' and args:
            self._run(args[0], dict(part.split('=', 1) for part in args[1:]))
        elif verb == 'list' and not args:
            self._run('group.list', {})
        elif verb == 'create' and len(args) == 2 and args[1] in RULES:
            self._run('group.create', {'name': args[0], 'rule': args[1]})
        elif verb in ('invite', 'roster', 'end', 'forget', 'send', 'delivery', 'remove') and args:
            group, rest = desk.group_id(args[0]), args[1:]
            fields = {'group': group}
            if verb == 'send' and rest:
                fields['text'] = ' '.join(rest)
            elif verb == 'delivery' and len(rest) < 2:
                fields['number'] = rest[0] if rest else desk.last_number.get(group, '0')
            elif verb == 'remove' and len(rest) == 1:
                fields['member'] = desk.member_key(group, rest[0])
            elif verb == 'invite' and rest:
                fields['label'] = ' '.join(rest)
            elif verb in ('send', 'remove', 'delivery') or rest:
                raise LinkError(f'{verb} does not look like that; type help')
            self._run(f'group.{verb}', fields)
        elif verb in ('dsend', 'ddelivery', 'dcancel', 'dstatus', 'dcheck') and len(args) > 1:
            self._direct(verb[1:], desk.group_id(args[0]), args[1], args[2:])
        else:
            raise LinkError('unknown or incomplete; type help')

    def _direct(self, verb: str, group: str, member: str, rest: list[str]) -> None:
        desk = self.desk
        fields = {'group': group, 'member': desk.member_key(group, member)}
        if verb in ('status', 'check'):
            if rest:
                raise LinkError(f'd{verb} does not look like that; type help')
        else:
            chat = desk.chats.get((group, fields['member']))
            if not chat:
                raise LinkError('no chat with that member known; type dstatus first')
            fields['chat'] = chat
            if verb == 'send' and rest:
                fields['text'] = ' '.join(rest)
            elif verb != 'send' and len(rest) < 2:
                fields['number'] = rest[0] if rest else desk.last_number.get(f"{group} {fields['member']}", '1')
            else:
                raise LinkError(f'd{verb} does not look like that; type help')
        self._run(f'direct.{verb}', fields)

    def _run(self, command: str, fields: dict) -> None:
        result = self.desk.run(command, **fields)
        self.say(describe(command, result, self.desk))
        if command == 'group.invite' and result and result.get('ok'):
            self._show_invite(result)

    def _show_invite(self, result: dict) -> None:
        try:
            import segno  # noqa: PLC0415 - optional
        except ImportError:
            self.say('For a QR code install segno (pip install segno). Type code for the text to paste in the app.')
            return
        import io
        out = io.BytesIO()
        segno.make(result['code'], error='m', micro=False).save(out, kind='svg', scale=6, border=4, xmldecl=False)
        self.page = self.page or InvitePage()
        name = self.desk.group_name(result.get('group')).strip('"')
        self.open_page(self.page.show(out.getvalue().decode('utf-8'), name, int(result.get('expiresIn') or 0)))
        self.say('The QR code is open in the browser. Type code for the text to paste instead.')


def listen(desk: Desk, listener: socket.socket) -> None:
    """Takes gateway links one after another; a new one replaces the old (a board that lost power reconnects)."""
    def one(sock: socket.socket) -> None:
        link = None
        try:
            sock.settimeout(10.0)
            link = accept_link(sock)
            desk.drop()
            desk.serve(link)
        except (OSError, LinkError, ValueError) as error:
            desk.say(f'link closed: {error}')
        finally:
            link.close() if link else sock.close()

    while True:
        try:
            sock, _ = listener.accept()
        except OSError:
            return
        threading.Thread(target=one, args=(sock,), daemon=True).start()


def main(argv: Optional[list[str]] = None) -> int:
    parser = argparse.ArgumentParser(description='Run a MeshTrail gateway board from this PC (bench only).')
    parser.add_argument('--port', type=int, default=8090, help='where the board connects (its server_port)')
    parser.add_argument('--bind', default='0.0.0.0', help='the PC address to listen on')
    parser.add_argument('--server', help='pass positions and texts on to this MeshTrail Server, host or host:port')
    parser.add_argument('--direct', action='store_true',
                        help='offer private texts, for a bench image that takes them on this unprotected link')
    args = parser.parse_args(argv)
    lock = threading.Lock()

    def say(text: str) -> None:
        with lock:
            print(f"{_dt.datetime.now().strftime('%H:%M:%S')} {text}", flush=True)

    desk = Desk(say)
    desk.direct = args.direct
    if args.server:
        host, _, port = args.server.partition(':')
        desk.relay = Relay(host, int(port or 80), desk.answer, say)
    listener = socket.create_server((args.bind, args.port))
    threading.Thread(target=listen, args=(desk, listener), daemon=True).start()
    say(f'waiting for the gateway board on port {args.port}. Type help for the commands.')
    terminal = Terminal(desk, say)
    try:
        for text in sys.stdin:
            if not terminal.line(text):
                break
    except KeyboardInterrupt:
        pass
    listener.close()
    if desk.relay:
        desk.relay.close()
    desk.drop()
    return 0


if __name__ == '__main__':
    sys.exit(main())
