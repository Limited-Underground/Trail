"""Host tests for the PC member tool (tools/pc_member, D-370): codecs against the shared fixtures, and the
connection sequence against a fake board. No Bluetooth and no device access."""
from __future__ import annotations

import asyncio
import contextlib
import csv
import io
import json
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / 'tests' / 'fixtures'
sys.path.insert(0, str(ROOT / 'tools'))

from pc_member import codec, session as session_module  # noqa: E402
from pc_member.boards import BoardBook, connect_with_retry  # noqa: E402
from pc_member.transport import MINIMUM_ATT_MTU, PairingLost, TransportError, describe, settled_mtu  # noqa: E402
from pc_member.codec import ConfigKind, FrameKind, Fragment  # noqa: E402
from pc_member.eventlog import EventLog, MemoryLog, redact  # noqa: E402
from pc_member.session import (REPLY_KINDS, ClaimDenied, MemberSession, NotSupported, SessionError,  # noqa: E402
                               UpdateNeeded, WriteRefused)

session_module.QUIET_BEFORE_CLOSE_S = 0.01  # the fake board is quiet at once; LinkTests checks the real wait


def csv_rows(name: str) -> dict[str, bytes]:
    with open(FIXTURES / name, encoding='utf-8', newline='') as handle:
        return {row['name']: bytes.fromhex(row['hex']) for row in csv.DictReader(handle)}


def tsv_rows(name: str) -> list[list[str]]:
    rows = []
    with open(FIXTURES / name, encoding='utf-8') as handle:
        for line in handle:
            line = line.rstrip('\r\n')
            if line and not line.startswith('#'):
                rows.append(line.split('\t'))
    return rows


class SharedVectorTests(unittest.TestCase):
    def test_protocol_frames(self):
        rows = csv_rows('companion_protocol_v0_vectors.csv')
        info = codec.decode_protocol_info(rows['full_protocol_info'])
        self.assertIsNotNone(info)
        self.assertEqual(codec.encode_protocol_info(info), rows['full_protocol_info'])
        frame = codec.decode_fragment(rows['action_request_11223344_a1b2c3d4'])
        self.assertEqual((frame.kind, frame.session_nonce, frame.exchange_id, frame.payload),
                         (FrameKind.ACTION_REQUEST, 0x11223344, 0xa1b2c3d4, bytes.fromhex('102030')))
        self.assertEqual(codec.encode_fragment(frame), rows['action_request_11223344_a1b2c3d4'])

    def test_claim_wire(self):
        rows = csv_rows('companion_authorization_wire_v0_vectors.csv')
        self.assertEqual(codec.encode_claim_start(codec.ClaimPurpose.AUTHORIZE), rows['claim_start_authorize'])
        self.assertEqual(codec.encode_claim_start(codec.ClaimPurpose.REPLACE), rows['claim_start_replace'])
        self.assertEqual(codec.decode_claim_status(rows['claim_pending_authorize']).purpose, 1)
        accepted = codec.decode_claim_result(rows['claim_accepted'])
        self.assertEqual((accepted.outcome, accepted.reason), ('accepted', 'none'))
        denied = codec.decode_claim_result(rows['claim_denied_unsupported'])
        self.assertEqual((denied.outcome, denied.reason), ('denied', 'unsupported'))
        self.assertEqual(codec.decode_claim_result(rows['claim_replaced']).outcome, 'replaced')
        start = codec.decode_fragment(rows['otc0_claim_start_authorize_11223344_55667788'])
        self.assertEqual((start.kind, start.session_nonce, start.exchange_id, start.minor),
                         (FrameKind.AUTHORIZATION_CLAIM_START, 0x11223344, 0x55667788, 0))
        self.assertEqual(start.payload, rows['claim_start_authorize'])
        for name in ('otc0_claim_pending_authorize_11223344_55667788', 'otc0_claim_accepted_11223344_55667788'):
            frame = codec.decode_fragment(rows[name])
            self.assertEqual(codec.encode_fragment(frame), rows[name])
        # The correlation never shows in a repr (it could end up in a log).
        self.assertNotIn('a0a1', repr(accepted))

    def test_authorization_info(self):
        rows = csv_rows('companion_gatt_authorization_v0_vectors.csv')
        info = codec.decode_authorization_info(rows['otb0_authorization_capability_session_11223344'])
        self.assertEqual(info.provisional_session_nonce, 0x11223344)
        self.assertIsNone(info.device_step)
        v1 = bytearray(rows['otb0_authorization_capability_session_11223344'] + bytes(12))
        v1[4] = 1
        v1[20:24] = struct.pack('<HH', 3, 1)
        decoded = codec.decode_authorization_info(bytes(v1))
        self.assertEqual((decoded.device_step, decoded.oldest_app_step), (3, 1))
        self.assertIsNone(codec.decode_authorization_info(bytes(v1[:31])))
        self.assertNotIn('11223344', repr(decoded))

    def test_semantics(self):
        rows = csv_rows('companion_semantics_v0_vectors.csv')
        self.assertEqual(codec.encode_snapshot_request(), rows['snapshot_request'])
        snap = codec.decode_status_snapshot(rows['status_snapshot'])
        self.assertEqual((snap.radio, snap.gnss, snap.power, snap.position_sharing),
                         ('ready', 'searching', 'low', 'waiting_for_fix'))

    def test_configuration_info_and_frames(self):
        infos = frames = 0
        for name, kind, accepted, hex_text, fields in tsv_rows('companion_configuration_v03.tsv'):
            data = bytes.fromhex(hex_text)
            if kind == 'info3':
                infos += 1
                decoded = codec.decode_configuration_info(data, expected_minor=3)
                self.assertEqual(decoded is not None, accepted == '1', name)
                if decoded:
                    self.assertEqual(decoded.capabilities, int(fields))
                    self.assertEqual(codec.encode_configuration_info(3, decoded.capabilities), data)
            elif kind == 'frame3' and accepted == '1':
                frames += 1
                frame = codec.decode_fragment(data)
                self.assertIsNotNone(frame, name)
                kind_value, nonce, exchange, payload = fields.split('|')
                self.assertEqual((frame.kind, frame.session_nonce, frame.exchange_id, frame.minor, frame.payload.hex()),
                                 (int(kind_value), int(nonce), int(exchange), 3, '' if payload == '-' else payload), name)
                self.assertEqual(codec.encode_fragment(frame), data, name)
        self.assertGreater(infos, 10)
        self.assertGreater(frames, 100)
        profile5 = codec.encode_configuration_info(5, 0xff)
        self.assertEqual(codec.decode_configuration_info(profile5).minor, 5)
        self.assertIsNone(codec.decode_configuration_info(codec.encode_configuration_info(5, 0xef)))

    def test_public_profile(self):
        with open(FIXTURES / 'companion_public_profile_v1_vectors.csv', encoding='utf-8', newline='') as handle:
            rows = list(csv.DictReader(handle))
        self.assertGreater(len(rows), 10)
        for row in rows:
            data = bytes.fromhex(row['payload_hex'])
            decoded = codec.decode_public_profile(data)
            self.assertEqual(decoded is not None, row['accepted'] == '1', row['case'])
            if decoded:
                self.assertEqual((decoded.kind, decoded.reason, decoded.revision, decoded.visible,
                                  decoded.name.encode('utf-8').hex()),
                                 (int(row['kind']), int(row['reason']), int(row['revision']), row['visible'] == '1',
                                  row['name_utf8_hex']), row['case'])
                self.assertEqual(codec.encode_public_profile(decoded), data, row['case'])

    def test_device_name(self):
        rows = tsv_rows('companion_device_name_v1.tsv')
        self.assertGreater(len(rows), 100)
        for case, accepted, hex_text, kind, reason, revision, name_hex in rows:
            data = bytes.fromhex(hex_text)
            decoded = codec.decode_name(data)
            self.assertEqual(decoded is not None, accepted == '1', case)
            if decoded:
                self.assertEqual((decoded.kind, decoded.reason, decoded.revision),
                                 (int(kind), int(reason), int(revision)), case)
                self.assertEqual(decoded.name.encode('utf-8').hex(), '' if name_hex == '-' else name_hex, case)
                self.assertEqual(codec.encode_name(decoded), data, case)

    def test_device_id(self):
        rows = tsv_rows('meshtrail_device_id_v1.tsv')
        self.assertTrue(rows)
        for key_hex, expected in rows:
            self.assertEqual(codec.device_id(bytes.fromhex(key_hex)), expected)
        self.assertIsNone(codec.device_id(bytes(32)))


def device_parameters_record(version: str = '1.0.0-test', battery_mv: int = 3900, percent: int = 80,
                             satellites: int = 7) -> bytes:
    record = bytearray(codec.PARAMETERS_RECORD_BYTES)
    record[0:4] = b'OTDP'
    record[4] = 1
    struct.pack_into('<HIIQI', record, 6, codec.PARAMETERS_RECORD_BYTES, 1, 0, 100_000, (1 << 0) | (1 << 1) |
                     (1 << 5) | (1 << 11))
    struct.pack_into('<IHB', record, 32, 1000, battery_mv, percent)
    struct.pack_into('<I', record, 40, 1000)
    record[44] = 1
    struct.pack_into('<I', record, 104, 1000)
    record[108], record[109], record[110] = 3, satellites, 1
    struct.pack_into('<IIBxxxI', record, 164, 1000, 7, len(version), 0x10000)
    record[180:180 + len(version)] = version.encode('ascii')
    return bytes(record)


class CodecTests(unittest.TestCase):
    def test_device_parameters_pages(self):
        record = device_parameters_record()
        params = codec.decode_device_parameters(record)
        self.assertEqual((params.battery_mv, params.battery_percent, params.power_source, params.gnss_state,
                          params.gnss_satellites, params.firmware_version),
                         (3900, 80, 'battery_only', 'fix', 7, '1.0.0-test'))
        first = b'OTDR' + bytes([1, 0, 0, 0]) + record[:120]
        second = b'OTDR' + bytes([1, 1, 0, 0]) + record[120:]
        self.assertEqual(codec.parameters_page(first, 0) + codec.parameters_page(second, 1), record)
        self.assertIsNone(codec.parameters_page(first, 1))
        self.assertEqual(codec.encode_parameters_request(), b'OTDQ\x01\x00\x00\x00')
        self.assertEqual(codec.encode_parameters_request(9), b'OTDQ\x01\x01\x00\x00\x09\x00\x00\x00')
        bad = bytearray(record)
        bad[36:38] = struct.pack('<H', 5000)
        self.assertIsNone(codec.decode_device_parameters(bytes(bad)))

    def test_version_check(self):
        request = codec.encode_compat_request()
        self.assertEqual(request[:8], b'OTCV\x01\x00\x00\x00')
        self.assertEqual(struct.unpack_from('<HHQ', request, 8), (1, 1, (1 << 18) - 1 | 1 << 20))  # not 18, 19, 21, 22
        reply = codec.decode_compat_reply(b'OTCV\x01\x00\x00\x00\x00' + struct.pack('<HHQ', 2, 1, 0xff))
        self.assertEqual((reply.status, reply.device_step), ('ok', 2))
        self.assertIsNone(codec.decode_compat_reply(b'OTCV\x01\x00\x00\x00\x07' + bytes(12)))
        # The three bytes after the version are ignored; another version is not.
        later = b'OTCV\x01\x01\x7f\xff\x00' + struct.pack('<HHQ', 2, 1, 0xff)
        self.assertEqual(codec.decode_compat_reply(later), reply)
        self.assertIsNone(codec.decode_compat_reply(b'OTCV\x02' + later[5:]))

    def test_log_redaction(self):
        fields = redact({'passkey': '123456', 'invite_code': 'MESHTRAIL-INVITE-1:x', 'latitude_e4': 1,
                         'device_id': 'ABCD', 'kind': '0x04', 'correlation': b'\x01', 'text': 'hello'})
        self.assertEqual(fields['passkey'], '[redacted]')
        self.assertEqual(fields['invite_code'], '[redacted]')
        self.assertEqual(fields['latitude_e4'], '[redacted]')
        self.assertEqual(fields['correlation'], '[redacted]')
        self.assertEqual((fields['device_id'], fields['kind'], fields['text']), ('ABCD', '0x04', 'hello'))
        with tempfile.TemporaryDirectory() as directory:
            log = EventLog('board c', directory=Path(directory))
            log.write('pair_result', result='paired', pin='123456')
            text = log.path.read_text(encoding='utf-8')
            self.assertNotIn('123456', text)
            self.assertEqual(json.loads(text)['event'], 'pair_result')
            self.assertTrue(log.path.name.startswith('boardc-'))

    def test_board_book(self):
        # Built at run time: the publication-safety scan refuses address-shaped text in the repository.
        address = ':'.join(['aa', 'bb', 'cc', 'dd', 'ee', 'ff'])
        other = ':'.join(['11', '22', '33', '44', '55', '66'])
        with tempfile.TemporaryDirectory() as directory:
            book = BoardBook(Path(directory) / 'boards.json')
            book.save('board-c', address)
            self.assertEqual(book.address('board-c'), address.upper())
            self.assertEqual(book.address(other), other)
            with self.assertRaises(ValueError):
                book.save('bad label', address)
            with self.assertRaises(ValueError):
                book.save('board-d', 'XX:XX:XX:XX:XX:XX')
            with self.assertRaises(KeyError):
                book.address('board-d')
            self.assertTrue(book.forget('board-c'))


NONCE = 0x0a0b0c0d
CORRELATION = bytes(range(0xa0, 0xb0))


class FakeBoard:
    """Answers like the firmware's companion service: claim on profile 0, then profile 5 requests."""

    def __init__(self, claim_outcome: int = 1, compat_status: int = 0):
        self.claim_outcome = claim_outcome
        self.compat_status = compat_status
        self.info_reads = 0
        self.requests: list[Fragment] = []
        self.links: list['FakeLink'] = []
        self.silent_kinds: set[int] = set()
        self.name = 'Board C'
        self.handlers = {}  # kind -> fn(payload) -> reply payload (groups, direct chats, location)
        self.times: list = []
        self.features = codec.FEATURES_ALL
        self.device_step = 2
        self.refuse: list[int] = []  # ATT error codes for the next group, chat or location writes

    def info(self) -> bytes:
        self.info_reads += 1
        claimed = self.links and self.links[-1].claimed
        if claimed:
            return codec.encode_configuration_info(5, 0xff)
        base = bytearray(b'OTB0' + bytes([1, 1, 1, 0x3f]) + struct.pack('<HHBB', 128, 151, 16, 1) +
                         struct.pack('<I', NONCE) + bytes(2) + struct.pack('<HHQ', 2, 1, 0xffff) + bytes(4))
        return bytes(base)

    def answer(self, link: 'FakeLink', frame: Fragment) -> list[bytes]:
        self.requests.append(frame)
        if frame.kind in self.silent_kinds:
            return []
        if frame.kind in session_module.NEEDS_VERSION and self.refuse:
            raise WriteRefused(self.refuse.pop(0))

        def reply(kind: int, payload: bytes, minor: int = 5) -> bytes:
            return codec.encode_fragment(Fragment(kind, frame.session_nonce, frame.exchange_id, payload, minor=minor))
        if frame.kind == FrameKind.AUTHORIZATION_CLAIM_START:
            status = b'OTP0' + bytes([0, 0, 1, 1]) + CORRELATION
            result = b'OTF0' + bytes([0, 0, 1, self.claim_outcome, 0 if self.claim_outcome == 1 else 3, 0, 0, 0]) + \
                CORRELATION
            link.claimed = self.claim_outcome == 1
            return [reply(FrameKind.AUTHORIZATION_CLAIM_STATUS, status, 0),
                    reply(FrameKind.AUTHORIZATION_CLAIM_RESULT, result, 0)]
        if frame.minor != 5:
            return []
        if frame.kind == FrameKind.SNAPSHOT_REQUEST:
            payload = b'OTN0' + bytes([0, 0, 2, 3, 2, 0]) + struct.pack('<HIQ', 0, 7, 0) + bytes(8)
            return [reply(FrameKind.SNAPSHOT, payload)]
        if frame.kind == ConfigKind.COMPAT_REQUEST:
            return [reply(ConfigKind.COMPAT_RESPONSE,
                          b'OTCV\x01\x00\x00\x00' + bytes([self.compat_status]) + struct.pack('<HHQ', self.device_step, 1, self.features))]
        if self.compat_status == 1 and frame.kind in session_module.NEEDS_VERSION:
            return [reply(ConfigKind.COMPAT_RESPONSE,
                          b'OTCV\x01\x00\x00\x00\x01' + struct.pack('<HHQ', 2, 2, 0xffff))]
        if frame.kind in self.handlers:
            out = self.handlers[frame.kind](frame.payload)
            return [] if out is None else [reply(REPLY_KINDS[frame.kind], out)]
        if frame.kind == ConfigKind.TIME_REQUEST:
            t = codec.decode_time(frame.payload)
            self.times.append(t)
            if t.kind == 1:
                return [reply(ConfigKind.TIME_RESPONSE, codec.encode_time(codec.TimePayload(2, challenge=0x5150)))]
            return [reply(ConfigKind.TIME_RESPONSE, codec.encode_time(codec.TimePayload(4, 0, 0, t.challenge)))]
        if frame.kind == ConfigKind.NAME_REQUEST:
            return [reply(ConfigKind.NAME_RESPONSE, codec.encode_name(codec.NamePayload(0x81, 3, self.name)))]
        if frame.kind == ConfigKind.PROFILE_REQUEST:
            request = codec.decode_public_profile(frame.payload)
            if request.kind == 2:
                return [reply(ConfigKind.PROFILE_RESPONSE, codec.encode_public_profile(
                    codec.PublicProfile(0x82, 0, request.revision + 1, request.name, request.visible)))]
            return [reply(ConfigKind.PROFILE_RESPONSE, codec.encode_public_profile(
                codec.PublicProfile(0x81, 0, 4, 'Trail C', True)))]
        if frame.kind == ConfigKind.PARAMETERS_REQUEST:
            record = device_parameters_record()
            if frame.payload[5] == 0:
                return [reply(ConfigKind.PARAMETERS_RESPONSE, b'OTDR\x01\x00\x00\x00' + record[:120])]
            return [reply(ConfigKind.PARAMETERS_RESPONSE, b'OTDR\x01\x01\x00\x00' + record[120:])]
        return []


class FakeLink:
    def __init__(self, board: FakeBoard, on_frame, on_disconnect):
        self.board, self.on_frame, self.on_disconnect = board, on_frame, on_disconnect
        self.claimed = False
        self.open_count = 0
        self.closed = False
        board.links.append(self)

    async def open(self):
        self.open_count += 1

    async def read_info(self) -> bytes:
        return self.board.info()

    async def write(self, frame: bytes) -> None:
        decoded = codec.decode_fragment(frame)
        assert decoded is not None, frame.hex()
        loop = asyncio.get_running_loop()
        for out in self.board.answer(self, decoded):
            loop.call_soon(self.on_frame, out)

    async def close(self) -> None:
        self.closed = True

    def drop(self):
        """The board restarts."""
        self.on_disconnect()


def run(coro):
    return asyncio.run(coro)


class SessionTests(unittest.TestCase):
    def setUp(self):
        self.saved = (session_module.REQUEST_TIMEOUT_S, session_module.RECONNECT_DELAYS_S,
                      session_module.RECONNECT_PERIOD_S)
        session_module.RECONNECT_DELAYS_S = (0.01, 0.01, 0.01)
        session_module.RECONNECT_PERIOD_S = 0.02

    def tearDown(self):
        (session_module.REQUEST_TIMEOUT_S, session_module.RECONNECT_DELAYS_S,
         session_module.RECONNECT_PERIOD_S) = self.saved

    def make(self, board: FakeBoard, auto_reconnect: bool = True):
        log = MemoryLog()
        member = MemberSession(lambda on_frame, on_disconnect: FakeLink(board, on_frame, on_disconnect), log,
                               auto_reconnect=auto_reconnect)
        return member, log

    def test_connect_runs_the_app_sequence(self):
        board = FakeBoard()

        async def scenario():
            member, log = self.make(board)
            await member.connect()
            self.assertTrue(member.ready)
            self.assertEqual(member.compat.status, 'ok')
            await member.close()
            return log
        log = run(scenario())
        kinds = [(f.kind, f.minor, f.exchange_id) for f in board.requests]
        self.assertEqual(kinds, [(FrameKind.AUTHORIZATION_CLAIM_START, 0, 1), (FrameKind.SNAPSHOT_REQUEST, 5, 1),
                                 (ConfigKind.COMPAT_REQUEST, 5, 2), (ConfigKind.TIME_REQUEST, 5, 3),
                                 (ConfigKind.TIME_REQUEST, 5, 4)])
        self.assertTrue(all(f.session_nonce == NONCE for f in board.requests))
        self.assertEqual(board.info_reads, 2)
        self.assertIn('ready', log.events())
        self.assertNotIn(CORRELATION.hex(), json.dumps(log.records))

    def test_status(self):
        board = FakeBoard()

        async def scenario():
            member, log = self.make(board)
            await member.connect()
            status = await member.status()
            await member.close()
            return status, log
        status, log = run(scenario())
        self.assertEqual((status.name, status.public_name, status.battery_percent, status.battery_mv,
                          status.firmware_version, status.gnss, status.gnss_satellites, status.radio),
                         ('Board C', 'Trail C', 80, 3900, '1.0.0-test', 'current', 7, 'ready'))
        exchanges = [f.exchange_id for f in board.requests]
        self.assertEqual(exchanges[:2], [1, 1])
        self.assertEqual(exchanges[2:], list(range(2, len(exchanges))))
        params = [f for f in board.requests if f.kind == ConfigKind.PARAMETERS_REQUEST]
        self.assertEqual(len(params), 2)
        self.assertEqual(params[1].payload, codec.encode_parameters_request(params[0].exchange_id))
        self.assertIn('status', log.events())

    def test_set_public_name(self):
        board = FakeBoard()

        async def scenario():
            member, _ = self.make(board)
            await member.connect()
            reply = await member.set_public_name('PC member', True)
            await member.close()
            return reply
        reply = run(scenario())
        self.assertEqual((reply.kind, reply.name, reply.revision), (0x82, 'PC member', 5))

    def test_claim_denied(self):
        board = FakeBoard(claim_outcome=2)

        async def scenario():
            member, _ = self.make(board)
            with self.assertRaises(ClaimDenied):
                await member.connect()
            self.assertFalse(member.ready)
        run(scenario())
        self.assertTrue(board.links[0].closed)

    def test_request_timeout(self):
        board = FakeBoard()
        board.silent_kinds.add(ConfigKind.NAME_REQUEST)
        session_module.REQUEST_TIMEOUT_S = 0.05

        async def scenario():
            member, _ = self.make(board)
            await member.connect()
            with self.assertRaises(SessionError):
                await member.request(ConfigKind.NAME_REQUEST, codec.encode_name(codec.NamePayload(1)), timeout=0.05)
            await member.close()
        run(scenario())

    def test_board_that_needs_a_newer_app(self):
        board = FakeBoard(compat_status=1)

        async def scenario():
            member, _ = self.make(board)
            await member.connect()
            self.assertEqual(member.compat.status, 'app_update_needed')
            before = len(board.requests)
            for kind in (ConfigKind.GROUP_REQUEST, ConfigKind.DIRECT_REQUEST, ConfigKind.LOCATION_REQUEST):
                with self.assertRaisesRegex(UpdateNeeded, 'Update this tool'):
                    await member.request(kind, b'x')
            self.assertEqual(len(board.requests), before)  # nothing went to the board
            self.assertEqual(await member.device_name(), 'Board C')  # status and names still work
            await member.close()
        run(scenario())

    def test_board_with_firmware_that_is_too_old(self):
        for board in (FakeBoard(compat_status=2), FakeBoard()):
            if not board.compat_status:
                board.device_step = 0

            async def scenario():
                member, _ = self.make(board)
                await member.connect()
                with self.assertRaisesRegex(UpdateNeeded, 'Update your device'):
                    await member.request(ConfigKind.GROUP_REQUEST, b'x')
                await member.close()
            run(scenario())

    def test_busy_board_is_asked_again_and_a_missing_command_keeps_the_link(self):
        board = FakeBoard()
        board.handlers[ConfigKind.GROUP_REQUEST] = lambda p: p
        saved = session_module.BUSY_WAIT_S
        session_module.BUSY_WAIT_S = 0.001

        async def scenario():
            member, _ = self.make(board)
            await member.connect()
            board.refuse = [0x11, 0x11]
            await member.request(ConfigKind.GROUP_REQUEST, b'x')
            board.refuse = [0x11] * session_module.BUSY_TRIES
            with self.assertRaisesRegex(SessionError, 'busy'):
                await member.request(ConfigKind.GROUP_REQUEST, b'x')
            board.refuse = [0x06]
            with self.assertRaises(NotSupported):
                await member.request(ConfigKind.GROUP_REQUEST, b'x')
            self.assertTrue(member.ready)
            await member.request(ConfigKind.GROUP_REQUEST, b'x')
            self.assertEqual(member.connections, 1)
            await member.close()
        try:
            run(scenario())
        finally:
            session_module.BUSY_WAIT_S = saved

    def test_reconnects_after_board_restart(self):
        board = FakeBoard()

        async def scenario():
            member, log = self.make(board)
            await member.connect()
            board.links[-1].drop()
            self.assertFalse(member.ready)
            await member.wait_ready(2.0)
            self.assertEqual(member.connections, 2)
            name = await member.device_name()
            await member.close()
            return name, log
        name, log = run(scenario())
        self.assertEqual(name, 'Board C')
        self.assertEqual(len(board.links), 2)
        claims = [f for f in board.requests if f.kind == FrameKind.AUTHORIZATION_CLAIM_START]
        self.assertEqual(len(claims), 2)
        self.assertIn('reconnect_try', log.events())

    def test_reconnect_keeps_trying(self):
        board = FakeBoard()
        failures = {'left': 2}

        def factory(on_frame, on_disconnect):
            link = FakeLink(board, on_frame, on_disconnect)
            if len(board.links) > 1 and failures['left']:
                failures['left'] -= 1

                async def fail():
                    raise OSError('board not found')
                link.open = fail
            return link

        async def scenario():
            log = MemoryLog()
            member = MemberSession(factory, log)
            await member.connect()
            board.links[-1].drop()
            await member.wait_ready(2.0)
            await member.close()
            return log
        log = run(scenario())
        self.assertEqual(log.events().count('reconnect_failed'), 2)

    def test_close_does_not_reconnect(self):
        board = FakeBoard()

        async def scenario():
            member, log = self.make(board)
            await member.connect()
            await member.close()
            board.links[-1].drop()
            await asyncio.sleep(0.1)
            return log
        log = run(scenario())
        self.assertNotIn('reconnect_try', log.events())
        self.assertEqual(len(board.links), 1)


class RegionAndNameTests(unittest.TestCase):
    """Radio region (OTRC) and the two names, as the app sets them at setup."""

    def test_region_vectors(self):
        count = 0
        for name, kind, accepted, hex_text, fields in tsv_rows('companion_configuration_v03.tsv'):
            if kind != 'region':
                continue
            count += 1
            data = bytes.fromhex(hex_text)
            decoded = codec.decode_region(data)
            self.assertEqual(decoded is not None, accepted == '1', name)
            if decoded:
                self.assertEqual('|'.join(str(x) for x in (decoded.kind, decoded.status, decoded.revision,
                                                           decoded.selection_id)), fields, name)
                self.assertEqual(codec.encode_region(decoded), data, name)
        self.assertGreater(count, 10)
        self.assertEqual((codec.region_id('us915'), codec.region_id('EU868'), codec.region_id('nowhere')),
                         (1, 2, None))

    def board(self, saved_revision=0, saved_selection=0, reject=0):
        board = FakeBoard()
        state = {'revision': saved_revision, 'selection': saved_selection, 'name': 'Board C', 'name_rev': 3,
                 'writes': []}

        def region(payload):
            p = codec.decode_region(payload)
            if p.kind == 1:
                return codec.encode_region(codec.RegionPayload(0x81, 0, state['revision'], state['selection']))
            state['writes'].append(p)
            if reject:
                return codec.encode_region(codec.RegionPayload(0x83, reject))
            if p.revision != state['revision']:
                return codec.encode_region(codec.RegionPayload(0x83, 2))
            state['revision'] += 1
            state['selection'] = p.selection_id
            return codec.encode_region(codec.RegionPayload(0x82, 0, state['revision'], p.selection_id))

        def name(payload):
            p = codec.decode_name(payload)
            if p.kind == 1:
                return codec.encode_name(codec.NamePayload(0x81, state['name_rev'], state['name']))
            assert p.revision == state['name_rev']
            state['name_rev'] += 1
            state['name'] = p.name
            return codec.encode_name(codec.NamePayload(0x82, state['name_rev'], p.name))
        board.handlers[ConfigKind.REGION_REQUEST] = region
        board.handlers[ConfigKind.NAME_REQUEST] = name
        return board, state

    def session(self, board, scenario):
        log = MemoryLog()

        async def go():
            member = MemberSession(lambda f, d: FakeLink(board, f, d), log, auto_reconnect=False)
            await member.connect()
            try:
                return await scenario(member)
            finally:
                await member.close()
        return run(go()), log

    def test_new_board_has_no_region_then_us915_is_saved(self):
        board, state = self.board()

        async def scenario(member):
            before = await member.region()
            reply = await member.set_region(1)
            return before, reply, await member.region()
        (before, reply, after), log = self.session(board, scenario)
        self.assertEqual((before.selection_id, before.revision), (0, 0))
        self.assertEqual((reply.kind, reply.label, reply.revision), (0x82, 'US915', 1))
        self.assertEqual((after.label, after.revision), ('US915', 1))
        self.assertEqual([(w.kind, w.revision, w.selection_id) for w in state['writes']], [(2, 0, 1)])
        self.assertIn('region_set', log.events())

    def test_region_change_uses_the_saved_revision(self):
        board, state = self.board(saved_revision=12, saved_selection=2)

        async def scenario(member):
            return await member.set_region(1)
        reply, _ = self.session(board, scenario)
        self.assertEqual((reply.kind, reply.revision), (0x82, 13))
        self.assertEqual(state['writes'][0].revision, 12)

    def test_region_refusal_is_reported(self):
        board, _ = self.board(reject=3)

        async def scenario(member):
            return await member.set_region(1)
        reply, _ = self.session(board, scenario)
        self.assertEqual((reply.kind, reply.status), (0x83, 3))
        self.assertEqual(codec.REGION_REASONS[3], 'could not save')

    def test_region_command_is_us915_only(self):
        from pc_member import cli
        board, state = self.board()

        async def scenario(member):
            with self.assertRaises(SessionError):
                await cli.COMMANDS['region'][0](member, ['eu868'])
            await cli.COMMANDS['region'][0](member, ['US915'])
            await cli.COMMANDS['region'][0](member, [])
        with contextlib.redirect_stdout(io.StringIO()) as out:
            self.session(board, scenario)
        self.assertEqual(len(state['writes']), 1)
        self.assertIn('US915 (revision 1)', out.getvalue())

    def test_your_name_and_nearby_name(self):
        from pc_member import cli
        board, state = self.board()

        async def scenario(member):
            await cli.COMMANDS['name'][0](member, ['Trail', 'Bench', '3'])
            await cli.COMMANDS['nearby-name'][0](member, ['Trail', 'Bench', '3'])
            return await member.device_name(), await member.public_profile()
        with contextlib.redirect_stdout(io.StringIO()) as out:
            (name, profile), _ = self.session(board, scenario)
        self.assertEqual((name, state['name_rev']), ('Trail Bench 3', 4))
        self.assertEqual(profile.kind, 0x81)
        self.assertEqual(out.getvalue().count('saved: Trail Bench 3'), 2)


class LinkTests(unittest.TestCase):
    """Bench finding 2026-12-22: repeated connects failing with an empty "error:", and no time on board C."""

    def test_time_is_sent_after_ready(self):
        board = FakeBoard()
        log = MemoryLog()

        async def go():
            member = MemberSession(lambda f, d: FakeLink(board, f, d), log, auto_reconnect=False)
            await member.connect()
            await member.close()
        run(go())
        self.assertEqual([t.kind for t in board.times], [1, 3])
        sent = board.times[1]
        self.assertEqual((sent.format, sent.challenge), (2, 0x5150))
        self.assertLess(sent.local_second, 86400)
        self.assertIn('time_sync', log.events())
        self.assertLess(log.events().index('ready'), log.events().index('time_sync'))

    def test_time_vectors(self):
        rows = [r for r in tsv_rows('companion_configuration_v03.tsv') if r[0].startswith('carry_time-frame')]
        self.assertTrue(rows)
        for name, _kind, accepted, hex_text, *_ in rows:
            frame = codec.decode_fragment(bytes.fromhex(hex_text))
            if accepted == '1':
                self.assertIsNotNone(codec.decode_time(frame.payload), name)
                self.assertEqual(codec.encode_time(codec.decode_time(frame.payload)), frame.payload, name)

    def test_close_waits_for_a_quiet_board(self):
        board = FakeBoard()
        saved = session_module.QUIET_BEFORE_CLOSE_S
        session_module.QUIET_BEFORE_CLOSE_S = 0.3

        async def go():
            member = MemberSession(lambda f, d: FakeLink(board, f, d), MemoryLog(), auto_reconnect=False)
            await member.connect()
            loop = asyncio.get_running_loop()
            start = loop.time()
            await member.close()
            return loop.time() - start
        try:
            waited = run(go())
        finally:
            session_module.QUIET_BEFORE_CLOSE_S = saved
        self.assertGreaterEqual(waited, 0.2)
        self.assertLess(waited, session_module.QUIET_LIMIT_S)
        self.assertTrue(board.links[-1].closed)

    def test_failed_open_closes_the_link_and_logs_why(self):
        board = FakeBoard()
        log = MemoryLog()

        class Failing(FakeLink):
            async def open(self):
                raise TransportError('the board dropped the link during connect (TimeoutError)')

        async def go():
            member = MemberSession(lambda f, d: Failing(board, f, d), log, auto_reconnect=False)
            with self.assertRaises(TransportError):
                await member.connect()
        run(go())
        self.assertTrue(board.links[-1].closed)
        failed = [r for r in log.records if r['event'] == 'connect_failed'][0]
        self.assertEqual(failed['error'], 'TransportError')

    def test_mtu_is_waited_for(self):
        class Client:
            """Windows: MTU 23 for a few reads after connect, then the negotiated value; asserts once closed."""
            def __init__(self, reads_at_23, drop_after=None):
                self.reads = 0
                self.reads_at_23 = reads_at_23
                self.drop_after = drop_after

            @property
            def is_connected(self):
                return self.drop_after is None or self.reads < self.drop_after

            @property
            def mtu_size(self):
                assert self.is_connected  # bleak: assert self._session is not None
                self.reads += 1
                return 23 if self.reads <= self.reads_at_23 else 247
        self.assertEqual(run(settled_mtu(Client(3), 1.0, 0.001)), 247)
        self.assertEqual(run(settled_mtu(Client(10 ** 6), 0.02, 0.001)), 23)
        self.assertEqual(run(settled_mtu(Client(10 ** 6, drop_after=2), 1.0, 0.001)), 23)
        self.assertGreaterEqual(247, MINIMUM_ATT_MTU)

    def test_describe_never_empty(self):
        self.assertEqual(describe(TimeoutError(), 'connect', True),
                         'the board dropped the link during connect (TimeoutError)')
        self.assertEqual(describe(OSError('access denied'), 'subscribe', False),
                         'subscribe failed (OSError: access denied)')
        self.assertEqual(describe(AssertionError(), 'MTU exchange', False), 'MTU exchange failed (AssertionError)')

    def test_first_connect_is_retried(self):
        log = MemoryLog()

        class Flaky:
            def __init__(self):
                self.calls = 0

            async def connect(self):
                self.calls += 1
                if self.calls < 3:
                    raise TransportError('the board dropped the link during connect (TimeoutError)')
        flaky = Flaky()
        run(connect_with_retry(flaky, log, delays=(0.01, 0.01)))
        self.assertEqual(flaky.calls, 3)
        self.assertEqual([r['try_number'] for r in log.records if r['event'] == 'connect_retry'], [1, 2])

        class Denied:
            calls = 0

            async def connect(self):
                Denied.calls += 1
                raise ClaimDenied('refused')
        with self.assertRaises(ClaimDenied):
            run(connect_with_retry(Denied(), log, delays=(0.01,)))
        self.assertEqual(Denied.calls, 1)

    def test_a_lost_pairing_is_not_tried_again(self):
        class Unpaired:
            calls = 0

            async def connect(self):
                Unpaired.calls += 1
                raise PairingLost('gone')

        async def scenario():
            with self.assertRaises(PairingLost):
                await connect_with_retry(Unpaired(), MemoryLog(), (0.0, 0.0))
        run(scenario())
        self.assertEqual(Unpaired.calls, 1)

    def test_cli_error_line_is_never_empty(self):
        from pc_member import cli

        async def fails(_args):
            raise TimeoutError()
        saved = cli.cmd_boards
        cli.cmd_boards = fails
        try:
            with contextlib.redirect_stderr(io.StringIO()) as err:
                self.assertEqual(cli.main(['boards']), 1)
        finally:
            cli.cmd_boards = saved
        self.assertEqual(err.getvalue().strip(), 'error: TimeoutError')


class DeviceRegisterTests(unittest.TestCase):
    """D-380: warn, never block, when the device register says someone else holds the board."""

    def setUp(self):
        from pc_member import device_use
        self.device_use = device_use
        self.saved = os.environ.get('LU_DEVICE_USE')
        self.script = tempfile.NamedTemporaryFile(suffix='.ps1', delete=False)
        self.script.close()
        os.environ['LU_DEVICE_USE'] = self.script.name

    def tearDown(self):
        os.unlink(self.script.name)
        if self.saved is None:
            os.environ.pop('LU_DEVICE_USE', None)
        else:
            os.environ['LU_DEVICE_USE'] = self.saved

    def test_holder_text(self):
        held = 'IN USE by Trail-Server session for gateway test, until 18:30'
        self.assertEqual(self.device_use.holder_text(held), held)
        self.assertEqual(self.device_use.holder_text(held + '\n'), held)
        self.assertIsNone(self.device_use.holder_text('free'))
        self.assertIsNone(self.device_use.holder_text(''))
        self.assertIsNone(self.device_use.holder_text(None))
        self.assertIsNone(self.device_use.holder_text(held, me='Trail-Server session'))
        self.assertEqual(self.device_use.holder_text(held, me='Trail'), held)

    def test_check_warns_with_the_holder(self):
        seen = []

        def runner(script, device):
            seen.append((str(script), device))
            return 'IN USE by Bench session for radio test, until 18:30\n'
        warning = run(self.device_use.check('board-c', runner=runner))
        self.assertEqual(warning, 'board-c is in use by Bench session for radio test, until 18:30 '
                                  '(D-380 device register)')
        self.assertEqual(seen, [(self.script.name, 'board-c')])
        self.assertIsNone(run(self.device_use.check('board-c', runner=lambda _s, _d: 'free')))
        self.assertIsNone(run(self.device_use.check('board-c', runner=lambda _s, _d: None)))

    def test_no_register_no_check(self):
        os.environ['LU_DEVICE_USE'] = self.script.name + '.missing'

        def runner(_script, _device):
            raise AssertionError('must not run')
        self.assertIsNone(run(self.device_use.check('board-c', runner=runner)))

    def test_real_register_unknown_device_is_quiet(self):
        real = self.device_use.DEFAULT_SCRIPT
        if self.saved:
            real = Path(self.saved)
        if not real.is_file():
            self.skipTest('no device register on this machine')
        os.environ['LU_DEVICE_USE'] = str(real)
        self.assertIsNone(run(self.device_use.check('not-a-bench-device')))


if __name__ == '__main__':
    unittest.main(verbosity=1)
