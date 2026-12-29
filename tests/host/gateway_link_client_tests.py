"""Host tests for the gateway link test client (tools/gateway_link_client.py): a fake board and a fake server over
loopback sockets. No device, no browser, no network beyond 127.0.0.1."""
from __future__ import annotations

import json
import socket
import sys
import threading
import time
import unittest
import urllib.error
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'tools'))
import gateway_link_client as client  # noqa: E402

KEY = 'ab' * 32
GROUP = '8123456789012345678'
CODE = 'MESHTRAIL-INVITE-1:' + 'A' * 383


def until(check, seconds=5.0):
    end = time.monotonic() + seconds
    while not check():
        if time.monotonic() > end:
            raise AssertionError('timed out')
        time.sleep(0.005)


class Board:
    """The gateway's end of the link."""

    def __init__(self, port, boot='00000001', protocol=True):
        self.link = client.dial_link('127.0.0.1', port)
        hello = {'type': 'hello', 'gateway': 'Bench', 'firmware': 'test'}
        if protocol:
            hello.update(protocol='dev-1', boot=boot)
        self.link.send_json(hello)
        self.welcome = self.read()

    def read(self):
        return json.loads(self.link.receive())


class Rig(unittest.TestCase):
    def setUp(self):
        self.said, self.pages = [], []
        self.desk = client.Desk(self.said.append, wait_s=0.3)
        self.terminal = client.Terminal(self.desk, self.said.append, self.pages.append)
        self.listener = socket.create_server(('127.0.0.1', 0))
        self.port = self.listener.getsockname()[1]
        threading.Thread(target=client.listen, args=(self.desk, self.listener), daemon=True).start()
        self.addCleanup(self.listener.close)
        self.addCleanup(self.desk.drop)

    def board(self, **kw):
        """A board whose link the desk holds. The welcome comes before that, and an earlier board's link may still be there."""
        greeted = self.greeted()
        board = Board(self.port, **kw)
        self.addCleanup(board.link.close)
        until(lambda: self.holds(board) and self.greeted() > greeted)
        return board

    def holds(self, board):
        link = self.desk.link
        try:
            return link is not None and link.sock.getpeername() == board.link.sock.getsockname()
        except OSError:  # closed: an earlier link that is ending
            return False

    def greeted(self):
        return sum(line.startswith('gateway "') and ' connected (' in line for line in self.said)

    def type(self, board, text, **answer):
        """Types one line and answers the command it sends; returns that command."""
        worker = threading.Thread(target=self.terminal.line, args=(text,))
        worker.start()
        command = board.read()
        board.link.send_json({'type': 'result', 'id': command['id'], **answer})
        worker.join(5)
        self.assertFalse(worker.is_alive())
        return command


class Commands(Rig):
    def test_welcome_and_every_command(self):
        board = self.board()
        self.assertEqual((board.welcome['type'], board.welcome['protocol']), ('welcome', 'dev-1'))
        sent = self.type(board, 'create "Ridge team" optional', ok=True, group=GROUP, version=1)
        self.assertEqual({k: sent[k] for k in ('type', 'command', 'name', 'rule')},
                         {'type': 'command', 'command': 'group.create', 'name': 'Ridge team', 'rule': 'optional'})
        listed = [{'group': GROUP, 'name': 'Ridge team', 'rule': 'optional', 'state': 'active', 'admin': True,
                   'version': 2, 'members': 2}]
        self.assertEqual(self.type(board, 'list', ok=True, groups=listed)['command'], 'group.list')
        roster = [{'member': 'cd' * 32, 'name': 'Gate', 'role': 'admin'},
                  {'member': KEY, 'name': 'Ana', 'role': 'member', 'connected': True, 'heardAgo': 4, 'rssi': -97, 'snr': -9.25,
                   'signalAgo': 5}]
        self.type(board, 'roster 1', ok=True, group=GROUP, name='Ridge team', rule='optional', state='active',
                  version=2, members=roster)
        self.assertIn('Ana (abababab): member, connected, heard 4 s ago, signal -97 dBm, SNR -9.25 dB (5 s ago)', self.said[-1])
        self.assertIn('Gate (cdcdcdcd): admin, this gateway', self.said[-1])
        sent = self.type(board, 'send "Ridge team" Don\'t wait at gate #2', ok=True, group=GROUP, number='17', sentTo=1,
                         noPair=0)
        self.assertEqual((sent['group'], sent['text']), (GROUP, "Don't wait at gate #2"))
        sent = self.type(board, 'delivery 1', ok=True, group=GROUP, number='17', delivered=1, total=1, failed=0,
                         noPair=0)
        self.assertEqual(sent['number'], '17')
        self.assertEqual(self.type(board, 'remove 1 Ana', ok=True, group=GROUP, version=3)['member'], KEY)
        self.assertEqual(self.type(board, 'end 1', ok=True, group=GROUP, version=4)['command'], 'group.end')
        self.assertEqual(self.type(board, 'forget 1', ok=True, group=GROUP)['command'], 'group.forget')
        ids = [self.type(board, 'raw group.nope x=1', ok=False, code='unsupported')['id'] for _ in range(2)]
        self.assertNotEqual(*ids)
        self.assertEqual(self.said[-1], 'REFUSED: unsupported')

    def test_private_texts(self):
        self.assertNotIn('directMessages', self.board().welcome, 'not offered unless asked')
        self.desk.direct = True
        board = self.board()
        self.assertIs(board.welcome['directMessages'], True)
        self.terminal.line(f'dsend {GROUP} {KEY} hi')
        self.assertIn('dstatus first', self.said[-1])
        who = {'group': GROUP, 'member': KEY}
        sent = self.type(board, f'dstatus {GROUP} {KEY}', ok=True, **who, direct='ready', chat='1a2b3c4d', lastSent='0', waiting=0)
        self.assertEqual({k: sent[k] for k in ('command', *who)}, {'command': 'direct.status', **who})
        self.assertIn('direct ready, chat 1a2b3c4d', self.said[-1])
        sent = self.type(board, f'dsend {GROUP} {KEY} only for Ana', ok=True, **who, chat='1a2b3c4d', number='7')
        self.assertEqual((sent['command'], sent['chat'], sent['text']), ('direct.send', '1a2b3c4d', 'only for Ana'))
        for verb in ('delivery', 'cancel'):
            sent = self.type(board, f'd{verb} {GROUP} {KEY}', ok=True, **who, chat='1a2b3c4d', number='7', state='waiting')
            self.assertEqual((sent['command'], sent['number']), (f'direct.{verb}', '7'))
        self.assertEqual(self.type(board, f'dcheck {GROUP} {KEY}', ok=True, **who, direct='ready')['command'], 'direct.check')
        # A text and an event: acknowledged each time, shown once.
        text = {'type': 'direct_text', 'id': 'd-1a2b3c4d-5', **who, 'name': 'Ana', 'chat': '1a2b3c4d', 'number': '5',
                'missing': 0, 'text': 'hello server'}
        event = {'type': 'event', 'id': 'de-1', 'event': 'direct.delivery', **who, 'chat': '1a2b3c4d', 'number': '7',
                 'state': 'failed', 'reason': 'expired'}
        for message, words in ((text, 'hello server'), (event, 'state failed, reason expired')):
            for _ in range(2):
                board.link.send_json(message)
                self.assertEqual(board.read(), {'type': 'ack', 'id': message['id']})
            self.assertEqual(sum(words in line for line in self.said), 1)

    def test_invite_page_and_code(self):
        board = self.board()
        sent = self.type(board, f'invite {GROUP} Main gate', ok=True, group=GROUP, code=CODE, expiresIn=170)
        self.assertEqual(sent['label'], 'Main gate')
        self.assertFalse(any(CODE in line for line in self.said), 'the code is not printed unasked')
        self.terminal.line('code')
        self.assertEqual(self.said[-1], CODE)
        if not self.pages:
            self.skipTest('segno is not installed: no QR page')
        self.assertTrue(self.pages[0].startswith('http://127.0.0.1:'))
        with urllib.request.urlopen(self.pages[0], timeout=5) as page:
            self.assertIn(b'<svg', page.read())
            self.assertEqual(page.headers['Cache-Control'], 'no-store')
        with self.assertRaises(urllib.error.HTTPError) as refused:
            urllib.request.urlopen(self.pages[0][:-3] + 'xyz', timeout=5)
        refused.exception.close()

    def test_lost_result_is_asked_again_with_the_same_id(self):
        board = self.board()
        worker = threading.Thread(target=self.terminal.line, args=(f'send {GROUP} hi',))
        worker.start()
        first, second = board.read(), board.read()
        self.assertEqual(first, second)
        worker.join(5)
        self.assertTrue(self.said[-1].startswith('NO ANSWER'))
        self.assertEqual(self.type(board, 'again', ok=True, group=GROUP, number='1', sentTo=1, noPair=0), first)

    def test_typing_mistakes_send_nothing(self):
        self.terminal.line('list')
        self.assertEqual(self.said[-1], 'not sent: no gateway is connected')
        board = self.board()
        for text in ('send', 'send Nobody hi', 'create x maybe', 'remove 1', f'remove {GROUP} Ana', 'bogus',
                     f'send {GROUP}', f'end {GROUP} now', 'raw group.send bad', 'send "open', f'send {GROUP} ' + 'x' * 1000):
            self.terminal.line(text)
            self.assertTrue(self.said[-1].startswith('not sent: '), text)
        self.assertEqual(self.type(board, 'list', ok=True, groups=[])['command'], 'group.list')
        self.assertFalse(self.terminal.line('quit'))


class Link(Rig):
    def test_events_texts_and_positions(self):
        board = self.board()
        event = {'type': 'event', 'id': 'e-1', 'event': 'member.joined', 'group': GROUP, 'version': 2, 'member': KEY,
                 'name': 'Ana'}
        for _ in range(2):  # a resend is acknowledged again and shown once
            board.link.send_json(event)
            self.assertEqual(board.read(), {'type': 'ack', 'id': 'e-1'})
        self.assertEqual(sum('member.joined' in line for line in self.said), 1)
        board.link.send_json({'type': 'position', 'id': 'p-1', 'member': KEY, 'name': 'Ana', 'lat': 1.5, 'lon': 2.5})
        self.assertEqual(board.read(), {'type': 'ack', 'id': 'p-1'})
        self.assertEqual(self.said[-1], 'position: Ana at 1.5, 2.5')  # an image before positions had a group
        board.link.send_json({'type': 'position', 'id': 'p-2', 'member': KEY, 'name': 'Ana', 'lat': 1.5, 'lon': 2.5,
                              'group': GROUP, 'heardAgo': 35})
        self.assertEqual(board.read(), {'type': 'ack', 'id': 'p-2'})
        self.assertTrue(self.said[-1].startswith('position: Ana at 1.5, 2.5 in '), self.said[-1])
        self.assertTrue(self.said[-1].endswith(', heard 35 s ago'), self.said[-1])
        board.link.send_json({'type': 'position_gone', 'id': 'p-3', 'member': KEY, 'group': GROUP, 'heardAgo': 2})
        self.assertEqual(board.read(), {'type': 'ack', 'id': 'p-3'})
        self.assertTrue(self.said[-1].startswith(f'stopped sharing: {KEY[:8]} in '), self.said[-1])
        board.link.send_json({'type': 'ping'})
        self.assertEqual(board.read(), {'type': 'pong'})

    def test_reconnect_restart_and_old_image(self):
        self.board()
        self.desk.drop()
        until(lambda: self.desk.link is None)
        self.board()
        self.assertFalse(any('restarted' in line for line in self.said))
        self.board(boot='00000002')
        until(lambda: any('restarted' in line for line in self.said))
        self.board(protocol=False)
        until(lambda: any('takes no commands' in line for line in self.said))

    def test_a_replaced_link_that_ends_late_leaves_the_new_one(self):
        old, ended = self.board(), threading.Event()
        first, go = self.desk.link, threading.Event()
        serving, receive = [], first.receive

        def ends_late():
            try:
                return receive()
            except (OSError, client.LinkError):
                serving.append(threading.current_thread())
                ended.set()
                go.wait(5)
                raise

        first.receive = ends_late
        old.link.send_json({'type': 'ping'})  # the present wait ends, the next one is the slow one
        self.assertEqual(old.read(), {'type': 'pong'})
        board = self.board()
        self.assertTrue(ended.wait(5))
        go.set()
        serving[0].join(5)
        self.assertFalse(serving[0].is_alive())
        self.assertTrue(self.holds(board))
        self.assertEqual(self.type(board, 'list', ok=True, groups=[])['command'], 'group.list')

    def test_only_a_gateway_link_is_taken(self):
        with self.assertRaises(urllib.error.HTTPError) as refused:
            urllib.request.urlopen(f'http://127.0.0.1:{self.port}/', timeout=5)
        self.assertEqual(refused.exception.code, 404)
        refused.exception.close()
        link = client.dial_link('127.0.0.1', self.port)
        self.addCleanup(link.close)
        link.send_json({'type': 'position'})
        with self.assertRaises((client.LinkError, OSError)):
            link.receive()
        self.assertIsNone(self.desk.link)

    def test_long_frames_both_ways(self):
        board = self.board()
        sent = self.type(board, f'raw group.send group={GROUP} text={"y" * 500}', ok=False, code='invalid',
                         filler='z' * 2000)
        self.assertEqual(len(sent['text']), 500)
        self.assertEqual(self.said[-1], 'REFUSED: invalid')


class Relaying(Rig):
    def test_positions_and_texts_reach_the_server_and_its_answers_the_board(self):
        server = socket.create_server(('127.0.0.1', 0))
        self.addCleanup(server.close)
        relay = client.Relay('127.0.0.1', server.getsockname()[1], self.desk.answer, self.said.append, retry_s=0.05)
        self.addCleanup(relay.close)
        self.desk.relay = relay
        board = self.board()
        server.settimeout(5)
        sock, _ = server.accept()
        up = client.accept_link(sock)
        self.addCleanup(up.close)
        # The server sees a dev-0 gateway, so it never sends commands of its own through this client.
        self.assertEqual(json.loads(up.receive()), {'type': 'hello', 'gateway': 'Bench', 'firmware': 'test'})
        up.send_json({'type': 'welcome', 'server': 'x', 'protocol': 'dev-0'})
        until(lambda: any('passing positions' in line for line in self.said))
        text = {'type': 'group_text', 'id': 't-1', 'group': GROUP, 'member': KEY, 'name': 'Ana', 'text': 'žž "ok"'}
        board.link.send_json({'type': 'event', 'id': 'e-1', 'event': 'group.ended', 'group': GROUP, 'version': 2})
        self.assertEqual(board.read(), {'type': 'ack', 'id': 'e-1'})
        board.link.send_json(text)
        self.assertEqual(json.loads(up.receive()), text)
        up.send_json({'type': 'ack', 'id': 't-1'})
        self.assertEqual(board.read(), {'type': 'ack', 'id': 't-1'})
        gone = {'type': 'position_gone', 'id': 'p-1', 'member': KEY, 'group': GROUP, 'heardAgo': 2}
        board.link.send_json(gone)
        self.assertEqual(json.loads(up.receive()), gone)
        up.send_json({'type': 'ack', 'id': 'p-1'})
        self.assertEqual(board.read(), {'type': 'ack', 'id': 'p-1'})
        # The server goes away: no ack is made up, and the link comes back by itself.
        up.close()
        until(lambda: any('not reachable' in line for line in self.said))
        sock, _ = server.accept()
        back = client.accept_link(sock)
        self.addCleanup(back.close)
        self.assertEqual(json.loads(back.receive())['type'], 'hello')


if __name__ == '__main__':
    unittest.main()
