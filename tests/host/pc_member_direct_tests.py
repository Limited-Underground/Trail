"""Host tests for the PC member tool's direct chats and location (tools/pc_member/direct.py, location.py): the OTDC
vectors, the location codec, and the app's direct chat flow against a fake board. No Bluetooth, no device access."""
from __future__ import annotations

import asyncio
import json
import struct
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pc_member_tests as base  # noqa: E402  (shared fake board; also puts tools/ on the path)

from pc_member import codec_direct as d, codec_location as loc  # noqa: E402
from pc_member.codec import ConfigKind  # noqa: E402
from pc_member.direct import DirectClient  # noqa: E402
from pc_member.eventlog import MemoryLog  # noqa: E402
from pc_member.location import LocationClient, parse_degrees  # noqa: E402
from pc_member.session import MemberSession, SessionError  # noqa: E402

H = d.HEADER
STATUS = {name: i for i, name in enumerate(d.STATUSES)}
PEER = bytes(range(40, 72))
SCOPE = bytes(range(80, 112))


class DirectVectorTests(unittest.TestCase):
    def test_direct_configuration_vectors(self):
        commands = results = 0
        for case, kind, accepted, hex_text in base.tsv_rows('companion_direct_configuration_v1.tsv'):
            data = bytes.fromhex(hex_text)
            if kind == 'command':
                commands += 1
                self.assertEqual(d.decode_command(data) == data, accepted == '1', case)
            else:
                results += 1
                self.assertEqual(d.decode_result(data) is not None, accepted == '1', case)
        self.assertEqual((commands, results), (130, 166))

    def test_command_builders_match_the_vectors(self):
        rows = {case: bytes.fromhex(h) for case, kind, ok, h in base.tsv_rows('companion_direct_configuration_v1.tsv')
                if kind == 'command' and ok == '1'}
        self.assertEqual(d.begin(d.ROLE_START, 123456), rows['begin-start'])
        self.assertEqual(d.begin(d.ROLE_JOIN, 999999), rows['begin-join'])
        self.assertEqual(d.review(), d.decode_command(d.review()))
        self.assertIsNone(d.begin(d.ROLE_START, 0))
        self.assertIsNone(d.send(0, 1, 1, ''))
        self.assertIsNone(d.collected(0, 1, 0x8000_0000))

    def test_location_codec(self):
        position = loc.encode_location(loc.phone_position(1_700_000_000_000, 0, 459_000, 191_000))
        self.assertEqual(len(position), loc.LOCATION_REQUEST_BYTES)
        self.assertEqual(position[:4], bytes([2, loc.LocOp.PHONE_POSITION, 0, 0]))
        self.assertTrue(loc.valid_location_command(position))
        self.assertEqual(struct.unpack_from('>Qiii', position, 28), (1_700_000_000_000, 0, 459_000, 191_000))
        self.assertIsNone(loc.encode_location(loc.phone_position(1, 15_000, 0, 0)))  # too old
        self.assertIsNone(loc.encode_location(loc.phone_position(1, 0, 900_001, 0)))
        share = loc.LocationRequest(loc.LocOp.SHARE_ON, kind=loc.DIRECT_KIND, slot=loc.DIRECT_SLOT, scope_id=5,
                                    generation=3)
        self.assertTrue(loc.valid_location_command(loc.encode_location(share)))
        self.assertIsNone(loc.encode_location(loc.LocationRequest(loc.LocOp.SHARE_ON, kind=loc.DIRECT_KIND,
                                                                  slot=loc.DIRECT_SLOT, scope_id=5, generation=0)))
        reply = struct.pack('>BBBBQQQ', 2, loc.LocOp.PHONE_POSITION, 1, loc.FLAG_SHARING | loc.FLAG_PHONE_FIX, 0, 0, 0)
        self.assertEqual(loc.decode_location_reply(reply).status, 'ok')
        self.assertIsNone(loc.decode_location_reply(reply[:-1]))
        self.assertNotIn('459000', repr(loc.phone_position(1, 0, 459_000, 191_000)))


def head(op: int, status: str = 'ok') -> bytes:
    return b'OTDC' + bytes([1, op, STATUS[status], 0])


class FakeDirect:
    """The board's direct conversation owner, reduced to what the app sees."""

    def __init__(self):
        self.slots = {}
        self.begun = None
        self.review_busy = 2
        self.finish_busy = 1
        self.inbox = []  # (serial, sender_id, text)
        self.collected = []
        self.sent = []
        self.requests = []
        self.start = None
        self.location = []

    def handle(self, p: bytes) -> bytes:
        assert d.decode_command(p) == p, p.hex()
        op = p[5]
        if op == d.Op.BEGIN:
            self.begun = (p[H], int.from_bytes(p[H + 1:H + 5], 'little'))
            return head(op)
        if op == d.Op.REVIEW:
            if self.review_busy:
                self.review_busy -= 1
                return head(op, 'busy')
            return head(op) + PEER + SCOPE
        if op == d.Op.ACCEPT:
            assert p[H:] == PEER + SCOPE
            return head(op)
        if op == d.Op.FINISH:
            if self.finish_busy:
                self.finish_busy -= 1
                return head(op, 'busy')
            self.slots[3] = ('ready', 9, 'Ana')
            return head(op)
        if op == d.Op.READ:
            slot = p[H]
            if slot not in self.slots:
                return head(op) + bytes([slot, 0, 0, 0]) + bytes(8 + 64)
            state, gen, name = self.slots[slot]
            raw = name.encode()
            return head(op) + bytes([slot, d.STATES.index(state), len(raw), 0]) + struct.pack('<Q', gen) + PEER + \
                SCOPE + raw
        if op == d.Op.SEND:
            slot, gen, mid = p[H], struct.unpack_from('<Q', p, H + 4)[0], struct.unpack_from('<I', p, H + 12)[0]
            self.sent.append((slot, gen, mid, p[H + 16:].decode()))
            return head(op)
        if op == d.Op.DELIVERY:
            slot, gen, mid = p[H], struct.unpack_from('<Q', p, H + 4)[0], struct.unpack_from('<I', p, H + 12)[0]
            return head(op) + bytes([slot, 2, 0, 0]) + struct.pack('<QI', gen, mid)
        if op == d.Op.RECEIVED:
            slot, gen, after = p[H], struct.unpack_from('<Q', p, H + 4)[0], struct.unpack_from('<I', p, H + 12)[0]
            for serial, sender, text in self.inbox:
                if serial > after:
                    return head(op) + bytes([slot, 0, 0, 0]) + struct.pack('<QII', gen, serial, sender) + text.encode()
            return head(op, 'busy')
        if op == d.Op.COLLECTED:
            self.collected.append(struct.unpack_from('<I', p, H + 12)[0])
            return head(op)
        if op in (d.Op.END, d.Op.BLOCK):
            self.slots.pop(3, None)
            return head(op)
        if op == d.Op.REQUESTS:
            index = p[H]
            if index >= len(self.requests):
                return head(op, 'busy')
            rid, name = self.requests[index]
            raw = name.encode()
            return head(op) + bytes([index, len(raw), 0, 0]) + struct.pack('<II', rid, 60_000) + \
                raw.ljust(13, b'\0') + bytes(3)
        if op == d.Op.ANSWER:
            assert struct.unpack_from('<I', p, H)[0] == self.requests[0][0] and p[H + 4] == d.ANSWER_ACCEPT
            self.start = (d.ROLE_JOIN, 424242, 'Ana')
            return head(op)
        if op == d.Op.START:
            if self.start is None:
                return head(op, 'busy')
            role, code, name = self.start
            raw = name.encode()
            return head(op) + bytes([role, len(raw), 0, 0]) + struct.pack('<iI', code, 90_000) + raw.ljust(20, b'\0')
        if op == d.Op.LOCATION:
            return head(op) + bytes([p[H], 1, 0, 0]) + struct.pack('<QIii', 9, 30, 459_000, 191_000)
        raise AssertionError(f'unexpected op {op}')

    def handle_location(self, p: bytes) -> bytes:
        assert loc.valid_location_command(p), p.hex()
        self.location.append(p)
        _, op, kind, slot, sid, gen = struct.unpack_from('>BBBBQQ', p)
        return struct.pack('>BBBBQQQ', 2, op, 1, loc.FLAG_SHARING if op == loc.LocOp.SHARE_ON else 0, sid, gen, 0)


class DirectFlowTests(unittest.TestCase):
    def setUp(self):
        import pc_member.direct as direct_module
        self.saved = direct_module.POLL_S
        direct_module.POLL_S = 0.01

    def tearDown(self):
        import pc_member.direct as direct_module
        direct_module.POLL_S = self.saved

    def run_with(self, fake: FakeDirect, scenario):
        board = base.FakeBoard()
        board.handlers[ConfigKind.DIRECT_REQUEST] = fake.handle
        board.handlers[ConfigKind.LOCATION_REQUEST] = fake.handle_location
        log = MemoryLog()

        async def go():
            member = MemberSession(lambda f, dc: base.FakeLink(board, f, dc), log)
            await member.connect()
            try:
                return await scenario(member)
            finally:
                await member.close()
        return asyncio.run(go()), log

    def test_start_by_code_review_accept_finish(self):
        fake = FakeDirect()

        async def scenario(member):
            chats = DirectClient(member)
            code = chats.new_code()
            await chats.begin(d.ROLE_START, code)
            binding = await chats.wait_review(5)
            chat = await chats.accept(binding, 5)
            return code, chat
        (code, chat), log = self.run_with(fake, scenario)
        self.assertEqual(fake.begun, (d.ROLE_START, code))
        self.assertTrue(100_000 <= code <= 999_999)
        self.assertEqual((chat.slot, chat.state, chat.generation, chat.peer_name), (3, 'ready', 9, 'Ana'))
        self.assertEqual(chat.device_id, d.Binding(PEER, SCOPE).peer_device_id())
        text = json.dumps(log.records)
        self.assertNotIn(str(code), text)
        self.assertNotIn(PEER.hex(), text)
        self.assertIn('chat_connected', [r['event'] for r in log.records])

    def test_join_by_code(self):
        fake = FakeDirect()

        async def scenario(member):
            from pc_member import cli
            await cli.run_line(member, 'chat-join 123 456')
            return None
        _, log = self.run_with(fake, scenario)
        self.assertEqual(fake.begun, (d.ROLE_JOIN, 123456))
        self.assertIn('chat_connected', [r['event'] for r in log.records])
        self.assertNotIn('123', json.dumps([r for r in log.records if r['event'].startswith('command')]))

    def test_accept_a_request_from_someone_nearby(self):
        fake = FakeDirect()
        fake.requests = [(77, 'Ana')]

        async def scenario(member):
            chats = DirectClient(member)
            found = await chats.requests()
            binding = await chats.answer_request(found[0][0], 5)
            return found, await chats.accept(binding, 5)
        (found, chat), _ = self.run_with(fake, scenario)
        self.assertEqual(found, [(77, 'Ana', 60_000)])
        self.assertEqual(fake.begun, (d.ROLE_JOIN + 2, 424242))
        self.assertTrue(chat.ready)

    def test_texts_delivery_collected_end_block(self):
        fake = FakeDirect()
        fake.slots[3] = ('ready', 9, 'Ana')
        fake.inbox = [(1, 500, 'hi'), (2, 500, 'hi'), (3, 501, 'there')]

        async def scenario(member):
            chats = DirectClient(member)
            await chats.refresh()
            chat = chats.find('ana')
            sent = await chats.send(chat, 'hello')
            second = await chats.send(chat, 'again')
            phase = await chats.delivery(sent)
            got = await chats.receive(chat)
            again = await chats.receive(chat)
            with self.assertRaises(SessionError):
                await chats.send(chat, 'x' * 87)
            await chats.end(chat)
            return sent, second, phase, got, again, chats.chats
        (sent, second, phase, got, again, left), log = self.run_with(fake, scenario)
        self.assertEqual(second.message_id, sent.message_id % (d.TEXT_ID_LIMIT - 1) + 1)
        self.assertTrue(0 < sent.message_id < d.TEXT_ID_LIMIT)
        self.assertEqual([x[3] for x in fake.sent], ['hello', 'again'])
        self.assertEqual(phase, 'delivered')
        self.assertEqual(got, ['hi', 'there'])  # the repeat (same sender id) is dropped
        self.assertEqual(again, [])
        self.assertEqual(sorted(set(fake.collected)), [500, 501])
        self.assertEqual(left, [])
        events = [r['event'] for r in log.records]
        for event in ('direct_text_sent', 'direct_delivery', 'direct_text_received', 'chat_ended'):
            self.assertIn(event, events)

    def test_share_position_and_peer_location_stay_out_of_the_log(self):
        fake = FakeDirect()
        fake.slots[3] = ('ready', 9, 'Ana')

        async def scenario(member):
            chats = DirectClient(member)
            await chats.refresh()
            chat = chats.find('3')
            where = LocationClient(member)
            share = await where.direct_share(chat.binding.scope, chat.generation, True)
            where.position = parse_degrees('45.9', '19.1')
            fix = await where.send_position()
            peer = await chats.peer_location(chat)
            return share, fix, peer
        (share, fix, peer), log = self.run_with(fake, scenario)
        self.assertEqual(share.status, 'ok')
        on, position = fake.location
        self.assertEqual(struct.unpack_from('>BBBBQQ', on), (2, loc.LocOp.SHARE_ON, loc.DIRECT_KIND, loc.DIRECT_SLOT,
                                                             int.from_bytes(SCOPE[:8], 'little'), 9))
        self.assertEqual(struct.unpack_from('>ii', position, 40), (459_000, 191_000))
        self.assertEqual((peer['lat'], peer['lon'], peer['current']), (45.9, 19.1, True))
        text = json.dumps(log.records)
        for secret in ('459', '191', '45.9', '19.1'):
            self.assertNotIn(secret, text)
        with self.assertRaises(SessionError):
            parse_degrees('91', '0')


if __name__ == '__main__':
    unittest.main(verbosity=1)
