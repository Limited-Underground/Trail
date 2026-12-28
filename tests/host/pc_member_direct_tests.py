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

from pc_member import codec, codec_direct as d, codec_location as loc  # noqa: E402
from pc_member.codec import ConfigKind  # noqa: E402
from pc_member.direct import DirectClient  # noqa: E402
from pc_member.eventlog import MemoryLog  # noqa: E402
from pc_member.location import LocationClient, parse_degrees  # noqa: E402
from pc_member.session import MemberSession, SessionError  # noqa: E402

H = d.HEADER
STATUS = {name: i for i, name in enumerate(d.STATUSES)}
PHASE = {name: number for number, name in d.DELIVERY.items()}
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
        self.assertEqual((commands, results), (137, 172))

    def test_code_proof_and_ended_chat_vectors(self):
        count = 0
        for name in ('companion_direct_code_proof_v1.tsv', 'companion_direct_ended_chat_v1.tsv'):
            for case, kind, accepted, hex_text in base.tsv_rows(name):
                data = bytes.fromhex(hex_text)
                got = d.decode_command(data) == data if kind == 'command' else d.decode_result(data) is not None
                if case == 'op-32':
                    continue  # older than operation 32 (I-563), whose own vectors are in the main file
                self.assertEqual(got, accepted == '1', case)
                count += 1
        self.assertEqual(count, 47)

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
        self.phase = 2  # delivered: on the other board, not yet on its phone
        self.review_status = 'ok'
        self.begin_status = 'ok'
        self.send_status = 'ok'
        self.declined = 0

    def handle(self, p: bytes) -> bytes:
        assert d.decode_command(p) == p, p.hex()
        op = p[5]
        if op == d.Op.BEGIN:
            self.begun = (p[H], int.from_bytes(p[H + 1:H + 5], 'little'))
            return head(op, self.begin_status)
        if op == d.Op.DECLINE:
            self.declined += 1
            return head(op)
        if op == d.Op.REVIEW:
            if self.review_busy:
                self.review_busy -= 1
                return head(op, 'busy')
            return head(op) + PEER + SCOPE if self.review_status == 'ok' else head(op, self.review_status)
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
            return head(op, self.send_status)
        if op == d.Op.DELIVERY:
            slot, gen, mid = p[H], struct.unpack_from('<Q', p, H + 4)[0], struct.unpack_from('<I', p, H + 12)[0]
            return head(op) + bytes([slot, self.phase, 0, 0]) + struct.pack('<QI', gen, mid)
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

    def run_with(self, fake: FakeDirect, scenario, features=codec.FEATURES_ALL):
        board = base.FakeBoard()
        board.features = features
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

    def test_start_by_code_needs_no_press(self):
        fake = FakeDirect()

        async def scenario(member):
            chats = DirectClient(member)
            code = chats.new_code()
            return code, await chats.by_code(d.ROLE_START, code, 5)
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
            return found, await chats.answer_request(found[0][0], 5)
        (found, chat), _ = self.run_with(fake, scenario)
        self.assertEqual(found, [(77, 'Ana', 60_000)])
        self.assertEqual(fake.begun, (d.ROLE_JOIN + 2, 424242))
        self.assertTrue(chat.ready)

    def test_how_a_start_by_code_can_end(self):
        async def join(member):
            return await DirectClient(member).by_code(d.ROLE_JOIN, 123456, 0.05)
        fake = FakeDirect()
        with self.assertRaisesRegex(SessionError, 'Your device needs an update to chat by code'):
            self.run_with(fake, join, features=0xffff)
        self.assertIsNone(fake.begun)  # a board that cannot prove the code is not asked
        for status, words in (('wrong_code', "The codes didn't match"), ('declined', 'They declined'),
                              ('other_needs_update', 'The other device needs an update'), ('refused', "couldn't connect"),
                              ('expired', 'ran out of time')):
            fake = FakeDirect()
            fake.review_status = status
            with self.assertRaisesRegex(SessionError, words):
                self.run_with(fake, join)
        fake = FakeDirect()
        fake.begin_status = 'try_later'
        with self.assertRaisesRegex(SessionError, 'again in 30 minutes'):
            self.run_with(fake, join)
        fake = FakeDirect()
        fake.review_busy = 10 ** 6
        with self.assertRaisesRegex(SessionError, 'ran out of time'):
            self.run_with(fake, join)
        self.assertEqual(fake.declined, 1)  # the board stops too

    def test_stopping_a_start_tells_the_board(self):
        fake = FakeDirect()
        fake.review_busy = 10 ** 6

        async def scenario(member):
            task = asyncio.get_running_loop().create_task(DirectClient(member).by_code(d.ROLE_START, 123456))
            await asyncio.sleep(0.05)
            task.cancel()
            with self.assertRaises(asyncio.CancelledError):
                await task
        self.run_with(fake, scenario)
        self.assertEqual(fake.declined, 1)

    def texts(self, fake: FakeDirect, scenario):
        """Run with one Ready chat and a clock the test moves."""
        fake.slots[3] = ('ready', 9, 'Ana')
        now = [1000.0]

        async def go(member):
            chats = DirectClient(member)
            chats.clock = lambda: now[0]
            await chats.refresh()
            return await scenario(chats, chats.find('ana'), now)
        return self.run_with(fake, go)

    def test_one_text_at_a_time_in_the_order_written(self):
        fake = FakeDirect()

        async def scenario(chats, chat, now):
            a, b = await chats.send(chat, 'hello'), await chats.send(chat, 'again')
            self.assertEqual((chats.words(a), chats.words(b)), ('Sending\u2026', 'Queued'))
            await chats.pump(chat)
            self.assertEqual(chats.words(a), 'Sending\u2026')  # on the other board, not on the phone yet
            self.assertEqual([x[3] for x in fake.sent], ['hello'])
            fake.phase = PHASE['collected']
            await chats.pump(chat)
            self.assertEqual((chats.words(a), chats.words(b)), ('Delivered', 'Sending\u2026'))
            await chats.pump(chat)
            self.assertEqual(chats.words(b), 'Delivered')
            self.assertEqual(b.message_id, a.message_id % (d.TEXT_ID_LIMIT - 1) + 1)
            with self.assertRaisesRegex(SessionError, 'Shorten your message'):
                await chats.send(chat, 'x' * 87)
        _, log = self.texts(fake, scenario)
        self.assertEqual([x[3] for x in fake.sent], ['hello', 'again'])
        events = [r['event'] for r in log.records]
        self.assertIn('direct_text_sent', events)
        self.assertIn('direct_delivery', events)

    def test_a_failed_text_goes_again_with_its_number(self):
        fake = FakeDirect()

        async def scenario(chats, chat, now):
            a = await chats.send(chat, 'hello')
            fake.phase = PHASE['failed']
            await chats.pump(chat)
            self.assertEqual(chats.words(a), 'Failed sending. Will retry.')
            self.assertEqual(len(fake.sent), 1)  # not before its minute
            fake.phase = PHASE['queued']
            now[0] += 61
            await chats.pump(chat)
            self.assertEqual(len(fake.sent), 2)
            self.assertEqual(chats.words(a), 'Failed sending. Retrying.')
            fake.phase = PHASE['collected']
            await chats.pump(chat)
            self.assertEqual(chats.words(a), 'Delivered')
        self.texts(fake, scenario)
        self.assertEqual(fake.sent[0], fake.sent[1])  # the same number: the other phone shows it once

    def test_a_busy_board_and_a_chat_with_new_keys(self):
        fake = FakeDirect()

        async def scenario(chats, chat, now):
            fake.send_status = 'busy'
            a = await chats.send(chat, 'hello')
            self.assertEqual(chats.words(a), 'Sending\u2026')
            fake.send_status = 'ok'
            await chats.pump(chat)
            self.assertEqual(len(fake.sent), 1)
            now[0] += 5.1
            await chats.pump(chat)
            self.assertEqual(len(fake.sent), 2)
            fake.slots[3] = ('ready', 10, 'Ana')  # the chat was started again
            await chats.refresh()
            fake.phase = PHASE['queued']
            await chats.pump(chats.find('ana'))
            self.assertEqual([(x[1], x[2]) for x in fake.sent][-1], (10, a.message_id))
        self.texts(fake, scenario)

    def test_a_full_queue(self):
        async def scenario(chats, chat, now):
            for i in range(11):
                await chats.send(chat, f'text {i}')
            with self.assertRaisesRegex(SessionError, 'Queue is full'):
                await chats.send(chat, 'one more')
        self.texts(FakeDirect(), scenario)

    def test_receive_collected_end(self):
        fake = FakeDirect()
        fake.inbox = [(1, 500, 'hi'), (2, 500, 'hi'), (3, 501, 'there')]

        async def scenario(chats, chat, now):
            got = await chats.receive(chat)
            again = await chats.receive(chat)
            await chats.end(chat)
            return got, again, chats.chats
        (got, again, left), log = self.texts(fake, scenario)
        self.assertEqual(got, ['hi', 'there'])  # the repeat (same sender id) is dropped
        self.assertEqual(again, [])
        self.assertEqual(sorted(set(fake.collected)), [500, 501])
        self.assertEqual(left, [])
        events = [r['event'] for r in log.records]
        for event in ('direct_text_received', 'chat_ended'):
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
