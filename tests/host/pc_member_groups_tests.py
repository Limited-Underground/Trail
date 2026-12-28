"""Host tests for the PC member tool's groups (tools/pc_member/groups.py): the OTGC message vectors, invite code
text, and the app's group flow against a fake board. No Bluetooth and no device access."""
from __future__ import annotations

import asyncio
import json
import os
import struct
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pc_member_tests as base  # noqa: E402  (shared fake board; also puts tools/ on the path)

from pc_member import codec, codec_group as g, codec_location as loc, groups as groups_module  # noqa: E402
from pc_member.codec import ConfigKind  # noqa: E402
from pc_member.eventlog import MemoryLog  # noqa: E402
from pc_member.groups import (GroupClient, SentGroupText, decode_invite_text, delivery_text,  # noqa: E402
                              encode_invite_text, invite_text_problem)
from pc_member.session import MemberSession, SessionError  # noqa: E402

groups_module.LISTED_POLL_S = 0.001
STATUS = {name: i for i, name in enumerate(g.STATUSES)}
ADMIN_KEY = bytes(range(1, 33))
OWN_KEY = bytes(range(101, 133))
OTHER_KEY = bytes(range(201, 233))
H = g.HEADER


def header(op: int, status: str = 'ok') -> bytes:
    return b'OTGC' + bytes([1, op, STATUS[status], 0])


def roster_wire(group_id: int, version: int, rule: int, members: list, label: str = '', ended: bool = False) -> bytes:
    """OTGR format 2. The signature bytes are not checked by the app (the board verifies them)."""
    name = label.encode('utf-8')
    body = b'OTGR' + bytes([2]) + group_id.to_bytes(8, 'big') + version.to_bytes(4, 'big') + \
        (bytes(32) if version == 1 else bytes([7]) * 32) + bytes([rule, 1 if ended else 0, len(name)]) + name + \
        bytes([len(members)])
    for index, (alias, key, added) in enumerate(members):
        raw = alias.encode('utf-8')
        body += bytes([1 if index == 0 else 2]) + added.to_bytes(4, 'big') + key + bytes([len(raw)]) + raw
    return body + bytes([9]) * 64


def invite_bytes(admin: bytes, group_id: int, version: int, rule: int, label: str, invite_id: bytes) -> bytes:
    raw = label.encode('utf-8')
    out = bytearray(g.MIN_INVITE_BYTES + len(raw))
    out[0:8] = b'OTGQ' + bytes([1, 1, 2, 0])
    out[8:40] = admin
    out[40:48] = group_id.to_bytes(8, 'big')
    out[48:52] = version.to_bytes(4, 'big')
    out[84:100] = invite_id
    out[100], out[101], out[102] = rule, 1, len(raw)
    out[103:103 + len(raw)] = raw
    out[103 + len(raw):] = bytes([5]) * (len(out) - 103 - len(raw))
    return bytes(out)


def app_accepts(text: str):
    """The app's own rules, written out from the Kotlin and not from the tool's codec: V1InviteCodeText.decode
    (prefix, base64url without padding, at most 400 characters and 287 bytes, encodes back exactly) and then
    CompanionGroupConfigurationCodec.decodeInvite (167..287 bytes, OTGQ 1 1 2 0, exactly 167 + label bytes, rule
    0..2, byte 101 = 1, a group and version that are not zero, a valid UTF-8 label, an invite id not all zero).
    Returns (size, label) or None."""
    import base64
    import re
    trimmed = text.strip()
    if not trimmed.startswith('MESHTRAIL-INVITE-1:'):
        return None
    body = trimmed[len('MESHTRAIL-INVITE-1:'):]
    if not body or len(body) > 400 or not re.fullmatch(r'[A-Za-z0-9_-]+', body) or len(body) % 4 == 1:
        return None
    raw = base64.urlsafe_b64decode(body + '=' * (-len(body) % 4))
    if len(raw) > 287 or 'MESHTRAIL-INVITE-1:' + base64.urlsafe_b64encode(raw).decode().rstrip('=') != trimmed:
        return None
    if not 167 <= len(raw) <= 287 or raw[:8] != b'OTGQ\x01\x01\x02\x00':
        return None
    label_bytes, rule = raw[102], raw[100]
    if len(raw) != 167 + label_bytes or rule > 2 or raw[101] != 1:
        return None
    if int.from_bytes(raw[40:48], 'big') == 0 or int.from_bytes(raw[48:52], 'big') == 0 or not any(raw[84:100]):
        return None
    try:
        label = raw[103:103 + label_bytes].decode('utf-8')
    except UnicodeDecodeError:
        return None
    if not label or label[0] == ' ' or label[-1] == ' ':
        return None
    return len(raw), label


# The firmware-made invite from android/protocol/src/test/.../CompanionGroupInviteTest.kt (177 bytes).
FIRMWARE_ADMIN = bytes([0x11]) * 32
FIRMWARE_INVITE_ID = bytes(range(0xa0, 0xb0))
FIRMWARE_INVITE = bytes.fromhex(
    '4f54475101010200' + '11' * 32 + '0807060504030201' + '00000003' + '22' * 32 +
    'a0a1a2a3a4a5a6a7a8a9aaabacadaeaf' + '01010a' + '547261696c2063726577' + '5c' * 64)


class FakeGroups:
    """The board's group owner, reduced to what the app sees over the wire."""

    def __init__(self):
        self.slots: dict[int, dict] = {}
        self.boot = 0x51
        self.inbox: list[tuple] = []  # (serial, group_id, sender_key, number, text)
        self.sent_number = 0
        self.join: dict = {}
        self.join_steps: list[str] = []
        self.pending_join_group = None
        self.location: list[bytes] = []
        self.invites: dict[bytes, bytes] = {}
        self.list_after = 3  # the joined group shows only some reads later, as on a real board (I-550)
        self.joining: dict = {}
        self.sharing: set = set()
        self.phone_fix = False
        self.share_status = 1
        self.settled = {}  # number -> (delivered, failed), or None once the board follows it no more
        self.coming: list = [(OTHER_KEY, 3)]
        self.asked: list = []

    def add(self, slot: int, group_id: int, version: int, rule: int, members: list, label: str, state: int = 1):
        wire = roster_wire(group_id, version, rule, members, label, ended=state == 3)
        scope = g.Scope(members[0][1], group_id, g.roster_digest(wire))
        self.slots[slot] = {'wire': wire, 'scope': scope, 'state': state, 'rule': rule, 'members': members,
                            'version': version, 'label': label}
        return scope

    def handle(self, p: bytes) -> bytes:
        assert g.valid_command(p), p.hex()
        op = p[5]
        if op == g.Op.DISCOVER:
            return header(op)
        if op == g.Op.READ_ROSTER:
            slot, offset = p[H], struct.unpack_from('<H', p, H + 2)[0]
            if self.joining and slot == 0 and offset == 0:
                self.list_after -= 1
                if self.list_after <= 0:
                    self.add(next(i for i in range(4) if i not in self.slots), **self.joining)
                    self.joining = {}
            entry = self.slots.get(slot)
            if entry is None:
                return header(op, 'missing')
            if offset:
                assert g.read_scope(p, H + 4) == entry['scope'] and p[H + 1] == entry['state']
            wire = entry['wire']
            chunk = wire[offset:offset + g.MAX_CHUNK_BYTES]
            return header(op) + bytes([slot, entry['state']]) + struct.pack('<HH', offset, len(wire)) + \
                entry['scope'].encode() + chunk
        if op == g.Op.CREATE:
            slot = next(i for i in range(4) if i not in self.slots)
            name = p[H + 2:].decode('utf-8') if len(p) > H + 1 else ''
            scope = self.add(slot, 0x1000 + slot, 1, p[H], [('PC member', ADMIN_KEY, 1)], name)
            return header(op) + scope.encode()
        if op == g.Op.INVITE:
            scope = g.read_scope(p, H)
            entry = next(e for e in self.slots.values() if e['scope'] == scope)
            iid = bytes([0x33]) * 16
            label = p[H + 73:].decode('utf-8')
            self.invites[iid] = invite_bytes(scope.admin, scope.group_id, entry['version'], entry['rule'], label, iid)
            return header(op) + scope.encode() + iid + struct.pack('<H', len(self.invites[iid]))
        if op == g.Op.READ_INVITE:
            iid = p[H:H + 16]
            offset = struct.unpack_from('<H', p, H + 16)[0]
            data = self.invites[iid]
            return header(op) + iid + struct.pack('<HH', offset, len(data)) + data[offset:offset + 96]
        if op == g.Op.JOIN:
            offset, total = struct.unpack_from('<HH', p, H)
            buf = self.join.setdefault('bytes', bytearray(total))
            page = p[H + 4:]
            buf[offset:offset + len(page)] = page
            out = header(op) + struct.pack('<HH', offset, total)
            if offset + len(page) < total:
                return out
            invite = g.decode_invite(bytes(buf))
            self.pending_join_group = invite
            self.join_steps = ['waiting', 'review_code', 'saving', 'joined']
            scope = g.Scope(invite.admin, invite.group_id, bytes([0x44]) * 32)
            return out + scope.encode() + invite.invite_id
        if op == g.Op.JOIN_PROGRESS:
            if not self.join_steps:
                return header(op) + bytes(12)
            step = self.join_steps.pop(0) if len(self.join_steps) > 1 else self.join_steps[0]
            invite = self.pending_join_group
            if step == 'joined' and not any(e['scope'].group_id == invite.group_id for e in self.slots.values()):
                self.joining = {'group_id': invite.group_id, 'version': 2,
                                'rule': g.LOCATION_RULES.index(invite.location_rule),
                                'members': [('Phone A', invite.admin, 1), ('PC member', OWN_KEY, 2)],
                                'label': invite.label}
            return header(op) + bytes([g.JOIN_STEPS.index(step), 1, 0, 0]) + struct.pack('<Q', invite.group_id)
        if op == g.Op.SEND_GROUP_TEXT:
            group_id = struct.unpack_from('<Q', p, H)[0]
            self.sent_number += 1
            return header(op) + struct.pack('<QIBB', group_id, self.sent_number, 2, 1)
        if op == g.Op.GROUP_DELIVERY:
            group_id, number = struct.unpack_from('<QI', p, H)
            delivered = self.settled.get(number, (1, 0))
            if delivered is None:
                return header(op, 'missing')
            return header(op) + struct.pack('<QIBBBB', group_id, number, 2, 1, *delivered)
        if op == g.Op.READ_GROUP_MESSAGES:
            after = struct.unpack_from('<I', p, H)[0]
            for serial, group_id, sender, number, text in self.inbox:
                if serial > after:
                    raw = text.encode('utf-8')
                    return header(op) + struct.pack('<IIQ', self.boot, serial, group_id) + sender[:8] + \
                        struct.pack('<I', number) + bytes([0, 0, len(raw)]) + raw
            return header(op, 'missing')
        if op in (g.Op.LEAVE_GROUP, g.Op.END_GROUP, g.Op.STOP_TRUST, g.Op.FORGET_GROUP):
            scope = g.read_scope(p, H)
            slot = next(s for s, e in self.slots.items() if e['scope'] == scope)
            if op == g.Op.FORGET_GROUP:
                del self.slots[slot]
            elif op == g.Op.STOP_TRUST:
                self.slots[slot]['state'] = 2
            elif op == g.Op.END_GROUP:
                e = self.slots[slot]
                self.add(slot, scope.group_id, e['version'] + 1, e['rule'], e['members'], e['label'], 3)
            return header(op) + scope.encode()
        if op == g.Op.GROUP_PAIRS:
            group_id = struct.unpack_from('<Q', p, H)[0]
            return header(op) + struct.pack('<QB', group_id, 1) + OTHER_KEY[:8] + bytes([2])
        if op == g.Op.GROUP_COMING:
            self.asked.append(op)
            return header(op) + p[H:H + 8] + bytes([len(self.coming)]) + \
                b''.join(key[:8] + bytes([count]) for key, count in self.coming)
        if op == g.Op.GROUP_ADMIN:
            self.asked.append(op)
            group_id = struct.unpack_from('<Q', p, H)[0]
            entry = next(e for e in self.slots.values() if e['scope'].group_id == group_id)
            return header(op) + p[H:H + 8] + bytes([1 if entry['scope'].admin == OWN_KEY else 0])
        raise AssertionError(f'unexpected op {op}')

    def handle_location(self, p: bytes) -> bytes:
        assert loc.valid_location_command(p), p.hex()
        self.location.append(p)
        _, op, kind, slot, sid, gen = struct.unpack_from('>BBBBQQ', p)
        if op == loc.LocOp.PHONE_POSITION:
            self.phone_fix = True
        if op in (loc.LocOp.SHARE_ON, loc.LocOp.SHARE_OFF) and self.share_status != 1:
            return struct.pack('>BBBBQQQ', 2, op, self.share_status, 0, sid, gen, 0)
        if op == loc.LocOp.SHARE_ON:
            self.sharing.add(sid)
        if op == loc.LocOp.SHARE_OFF:
            self.sharing.discard(sid)
        flags = (loc.FLAG_SHARING if sid in self.sharing else 0) | (loc.FLAG_PHONE_FIX if self.phone_fix else 0)
        return struct.pack('>BBBBQQQ', 2, op, 1, flags, sid, gen, 0)


def tsv(name: str) -> list:
    return base.tsv_rows(name)


class FirmwareInviteGroups(FakeGroups):
    """Hands out the firmware's own invite bytes, in its 96-byte pages."""

    def handle(self, p: bytes) -> bytes:
        if p[5] == g.Op.INVITE:
            scope = g.read_scope(p, H)
            self.invites[FIRMWARE_INVITE_ID] = FIRMWARE_INVITE
            return header(p[5]) + scope.encode() + FIRMWARE_INVITE_ID + struct.pack('<H', len(FIRMWARE_INVITE))
        return super().handle(p)


class GroupVectorTests(unittest.TestCase):
    def test_group_message_vectors(self):
        rows = tsv('companion_group_messages_v1.tsv')
        commands = results = 0
        for case, kind, accepted, hex_text in rows:
            data = bytes.fromhex(hex_text)
            if kind == 'command':
                commands += 1
                self.assertEqual(g.valid_command(data), accepted == '1', case)
                if accepted == '1' and data[5] == g.Op.SEND_GROUP_TEXT:
                    rebuilt = g.send_group_text(struct.unpack_from('<Q', data, H)[0], data[H + 9:].decode('utf-8'))
                    self.assertEqual(rebuilt, data, case)
                if accepted == '1' and data[5] == g.Op.READ_GROUP_MESSAGES:
                    self.assertEqual(g.read_group_messages(struct.unpack_from('<I', data, H)[0]), data, case)
            else:
                results += 1
                self.assertEqual(g.decode_result(data) is not None, accepted == '1', case)
        self.assertEqual((commands, results), (16, 24))

    def test_coming_and_administrator(self):
        group = struct.pack('<Q', 7)
        for build, op in ((g.group_coming, 18), (g.group_admin, 19)):
            self.assertEqual(build(7), b'OTGC' + bytes([1, op, 0, 0]) + group)
            self.assertTrue(g.valid_command(build(7)))
            self.assertIsNone(build(0))
            self.assertFalse(g.valid_command(build(7) + b'\0'))
        two = bytes([2]) + OWN_KEY[:8] + bytes([0]) + OTHER_KEY[:8] + bytes([200])
        self.assertEqual(g.decode_result(header(18) + group + two).coming, ((OWN_KEY[:8], 0), (OTHER_KEY[:8], 200)))
        self.assertIsNone(g.decode_result(header(18) + group + two + b'\0'))
        self.assertIsNone(g.decode_result(header(18) + group + bytes([1]) + bytes(8) + b'\1'))
        self.assertTrue(g.decode_result(header(19) + group + b'\1').administrator)
        self.assertFalse(g.decode_result(header(19) + group + b'\0').administrator)
        self.assertIsNone(g.decode_result(header(19) + group + b'\2'))
        self.assertFalse(g.valid_command(b'OTGC' + bytes([1, 14, 0, 0]) + bytes([1]) * 16))  # retired (D-375)

    def test_delivery_words_are_the_apps(self):
        def words(total, delivered, failed, no_pair=0, **how):
            return delivery_text(g.Delivery(7, 1, total, no_pair, delivered, failed), **how)
        self.assertEqual(delivery_text(None), 'Sending')
        self.assertEqual(words(0, 0, 0), "Not sent: there's no one else in this group")
        self.assertEqual(words(0, 0, 0, 2), 'Not sent: no member is connected with your device yet')
        self.assertEqual(words(2, 0, 0), 'Sending to 2')
        self.assertEqual(words(2, 1, 0, 1), 'Delivered to 1 of 2, still sending \u00b7 1 member not connected yet')
        self.assertEqual(words(3, 3, 0), 'Delivered to all 3')
        self.assertEqual(words(1, 1, 0), 'Delivered')
        self.assertEqual(words(3, 2, 1), 'Delivered to 2 of 3 \u00b7 1 not delivered')
        self.assertEqual(words(3, 0, 3), 'Not delivered')
        self.assertEqual(words(3, 1, 0, waiting=True), 'Delivered to 1 of 3 \u00b7 2 waiting')
        self.assertEqual(words(3, 0, 1, waiting=True), 'Not delivered yet \u00b7 1 not delivered \u00b7 2 waiting')

    def test_invite_code_text(self):
        raw = invite_bytes(ADMIN_KEY, 77, 3, 2, 'Ridge walk', bytes([1]) * 16)
        text = encode_invite_text(raw)
        self.assertTrue(text.startswith('MESHTRAIL-INVITE-1:'))
        self.assertNotIn('=', text)
        self.assertEqual(decode_invite_text('  ' + text + '\n'), raw)
        self.assertIsNone(decode_invite_text(text[len('MESHTRAIL-INVITE-1:'):]))
        self.assertIsNone(decode_invite_text('MESHTRAIL-INVITE-1:'))
        self.assertIsNone(decode_invite_text(text + '='))
        self.assertIsNone(g.decode_invite(decode_invite_text(text[:-8])))
        invite = GroupClient.review(text)
        self.assertEqual((invite.label, invite.location_rule, invite.group_id), ('Ridge walk', 'required', 77))
        self.assertNotIn('Ridge', repr(invite))

    def test_roster_digest_binding(self):
        wire = roster_wire(5, 2, 1, [('A', ADMIN_KEY, 1), ('B', OWN_KEY, 2)], 'Hike')
        scope = g.Scope(ADMIN_KEY, 5, g.roster_digest(wire))
        roster = g.decode_roster(wire, scope)
        self.assertEqual(([m.alias for m in roster.members], roster.name, roster.location_rule),
                         (['A', 'B'], 'Hike', 'preferred'))
        self.assertIsNone(g.decode_roster(wire, g.Scope(ADMIN_KEY, 5, bytes([1]) * 32)))
        self.assertIsNone(g.decode_roster(wire, g.Scope(OWN_KEY, 5, g.roster_digest(wire))))


class GroupFlowTests(unittest.TestCase):
    def run_with(self, groups: FakeGroups, scenario, features=codec.FEATURES_ALL):
        board = base.FakeBoard()
        board.features = features
        board.handlers[ConfigKind.GROUP_REQUEST] = groups.handle
        board.handlers[ConfigKind.LOCATION_REQUEST] = groups.handle_location
        log = MemoryLog()

        async def go():
            member = MemberSession(lambda f, d: base.FakeLink(board, f, d), log)
            await member.connect()
            try:
                return await scenario(GroupClient(member))
            finally:
                await member.close()
        return asyncio.run(go()), log

    def test_tool_made_invite_is_one_the_app_takes(self):
        """A code the tool made must pass the app's rules: size, magic and label."""
        groups = FakeGroups()

        async def scenario(client):
            group = await client.create('Bench_C', 'preferred', share=True)
            return await client.invite(group, 'note20')
        code, log = self.run_with(groups, scenario)
        self.assertEqual(app_accepts(code), (173, 'note20'))
        self.assertEqual(len(code), 250)
        made = [r for r in log.records if r['event'] == 'invite_made']
        self.assertEqual((made[0]['length'], made[0]['characters']), (173, 250))

        groups = FirmwareInviteGroups()
        groups.add(0, 0x0807060504030201, 3, 1, [('Admin', FIRMWARE_ADMIN, 1)], 'Trail crew')

        async def from_firmware(client):
            found = await client.refresh()
            return await client.invite(found[0], 'Trail crew')
        code, _log = self.run_with(groups, from_firmware)
        self.assertEqual(decode_invite_text(code), FIRMWARE_INVITE)
        self.assertEqual(app_accepts(code), (177, 'Trail crew'))

    def test_cut_short_code_is_named(self):
        groups = FakeGroups()

        async def scenario(client):
            group = await client.create('Bench_C', 'preferred', share=True)
            return await client.invite(group, 'note20')
        code, _log = self.run_with(groups, scenario)
        cut = code[:19 + 170]  # what reached the app at the bench: 127 bytes
        self.assertIsNone(app_accepts(cut))
        self.assertEqual(invite_text_problem(cut),
                         'that invite code is cut short: 127 of 173 bytes (189 of 250 characters); copy all of it')
        with self.assertRaisesRegex(SessionError, 'cut short: 127 of 173'):
            GroupClient.review(cut)
        self.assertIn('cut short', invite_text_problem(code[:19 + 40]))
        self.assertIn('line break', invite_text_problem(code[:120] + '\n' + code[120:]))
        self.assertIn('must start with', invite_text_problem(code[3:]))
        self.assertIsNone(invite_text_problem(code))
        self.assertIsNone(invite_text_problem('  ' + code + '\r\n'))

    def test_list_reads_every_slot_and_long_rosters(self):
        groups = FakeGroups()
        members = [('Admin person', ADMIN_KEY, 1)] + [(f'Member {i}', bytes([i]) * 32, i) for i in range(2, 7)]
        groups.add(2, 99, 6, 2, members, 'Long ridge')

        async def scenario(client):
            return await client.refresh()
        found, log = self.run_with(groups, scenario)
        self.assertEqual(len(found), 1)
        x = found[0]
        self.assertEqual((x.slot, x.name, x.version, x.location_rule, x.state, len(x.members)),
                         (2, 'Long ridge', 6, 'required', 'active', 6))
        self.assertTrue(x.members[0].administrator)
        self.assertEqual(len(x.members[0].device_id), 19)
        self.assertNotIn(ADMIN_KEY.hex(), json.dumps(log.records))

    def test_create_invite_and_required_agreement(self):
        groups = FakeGroups()

        async def scenario(client):
            with self.assertRaises(SessionError):
                await client.create('Valley', 'required', share=False)
            group = await client.create('Valley', 'required', share=True)
            code = await client.invite(group, 'For Ben')
            return group, code
        (group, code), log = self.run_with(groups, scenario)
        self.assertEqual((group.slot, group.name, group.location_rule), (0, 'Valley', 'required'))
        invite = GroupClient.review(code)
        self.assertEqual((invite.label, invite.group_id), ('For Ben', group.group_id))
        self.assertEqual(len(groups.location), 1)
        share = groups.location[0]
        self.assertEqual(share[1], loc.LocOp.SHARE_ON)
        self.assertEqual(struct.unpack_from('>BQQ', share, 3), (0, group.group_id, 1))
        self.assertEqual(share[48:80], group.scope.admin)
        self.assertEqual(share[80:112], group.scope.digest)
        text = json.dumps(log.records)
        self.assertNotIn(code[20:60], text)
        self.assertIn('group_share', [r['event'] for r in log.records])

    def test_join_by_code_follows_progress_and_shares(self):
        groups = FakeGroups()
        code = encode_invite_text(invite_bytes(ADMIN_KEY, 4242, 1, 1, 'Lake loop', bytes([2]) * 16))

        async def scenario(client):
            return await client.join(code, share=True, wait_s=5.0)
        joined, log = self.run_with(groups, scenario)
        self.assertIsNotNone(joined)
        self.assertEqual((joined.name, joined.location_rule, [m.alias for m in joined.members]),
                         ('Lake loop', 'preferred', ['Phone A', 'PC member']))
        steps = [r.get('state') for r in log.records if r['event'] == 'join_progress']
        self.assertEqual(steps, ['waiting', 'review_code', 'saving', 'joined'])
        self.assertEqual(len(groups.location), 1)
        self.assertNotIn(code[25:70], json.dumps(log.records))

    def test_required_join_needs_agreement(self):
        groups = FakeGroups()
        code = encode_invite_text(invite_bytes(ADMIN_KEY, 4242, 1, 2, 'Lake loop', bytes([2]) * 16))

        async def scenario(client):
            with self.assertRaises(SessionError):
                await client.join(code, share=False)
            return None
        self.run_with(groups, scenario)
        self.assertNotIn('bytes', groups.join)

    def test_texts_delivery_and_receive(self):
        groups = FakeGroups()
        groups.add(0, 7, 2, 0, [('Phone A', ADMIN_KEY, 1), ('Board B', OTHER_KEY, 2)], 'Camp')
        groups.inbox = [(1, 7, OTHER_KEY, 1, 'hello from B'), (2, 7, ADMIN_KEY, 4, 'hi all')]

        async def scenario(client):
            await client.refresh()
            group = client.find('camp')
            sent = await client.send(group, 'test 1')
            at_first = sent.last
            delivery = await client.delivery(sent)
            first = await client.receive()
            again = await client.receive()
            groups.inbox.append((3, 7, OTHER_KEY, 2, 'more'))
            later = await client.receive()
            return at_first, sent.words(), delivery.last, first, again, later
        (sent, words, delivery, first, again, later), log = self.run_with(groups, scenario)
        self.assertEqual((sent.number, sent.total, sent.no_pair), (1, 2, 1))
        self.assertEqual((delivery.delivered, delivery.failed, delivery.no_pair), (1, 0, 1))
        self.assertEqual(words, 'Delivered to 1 of 2, still sending \u00b7 1 member not connected yet')
        self.assertEqual([(r.sender, r.text) for r in first], [('Board B', 'hello from B'), ('Phone A', 'hi all')])
        self.assertEqual(again, [])
        self.assertEqual([r.text for r in later], ['more'])
        events = [r['event'] for r in log.records]
        self.assertIn('group_text_sent', events)
        self.assertIn('group_delivery', events)

    def test_reconnect_reads_texts_from_the_start_without_repeats(self):
        groups = FakeGroups()
        groups.add(0, 7, 2, 0, [('Phone A', ADMIN_KEY, 1), ('Board B', OTHER_KEY, 2)], 'Camp')
        groups.inbox = [(1, 7, OTHER_KEY, 1, 'one')]

        async def scenario(client):
            await client.refresh()
            first = await client.receive()
            client.session.connections += 1  # as after a reconnect
            groups.inbox.append((2, 7, OTHER_KEY, 2, 'two'))
            second = await client.receive()
            groups.boot += 1  # the board restarted (which always drops the link): serials start again
            client.session.connections += 1
            groups.inbox = [(1, 7, OTHER_KEY, 3, 'after restart')]
            third = await client.receive()
            return first, second, third
        (first, second, third), _ = self.run_with(groups, scenario)
        self.assertEqual([r.text for r in first], ['one'])
        self.assertEqual([r.text for r in second], ['two'])
        self.assertEqual([r.text for r in third], ['after restart'])

    def test_delivery_the_board_follows_no_more(self):
        groups = FakeGroups()
        groups.add(0, 7, 2, 0, [('Phone A', ADMIN_KEY, 1), ('Board B', OTHER_KEY, 2)], 'Camp')

        async def scenario(client):
            await client.refresh()
            sent = await client.send(client.find('camp'), 'test 1')
            await client.delivery(sent)
            waiting = SentGroupText(7, 1, 'x', sent.last, sent_at=sent.sent_at - 100, asked_at=sent.asked_at)
            self.assertFalse(waiting.due())  # a waiting text is asked about every 10 s
            self.assertTrue(waiting.due(waiting.asked_at + 11))
            groups.settled[1] = None
            await client.delivery(sent)
            return sent
        sent, _ = self.run_with(groups, scenario)
        self.assertEqual(sent.words(), 'Delivered to 1 of 2 \u00b7 1 not delivered \u00b7 1 member not connected yet')
        self.assertFalse(sent.due())

    def test_kept_texts_come_once_after_a_restart(self):
        groups = FakeGroups()
        groups.add(0, 7, 2, 0, [('Phone A', ADMIN_KEY, 1), ('Board B', OTHER_KEY, 2)], 'Camp')
        groups.inbox = [(1, 7, OTHER_KEY, 1, 'one'), (2, 7, OTHER_KEY, 2, 'two')]

        async def scenario(client):
            await client.refresh()
            first = await client.receive()
            groups.boot += 1
            client.session.connections += 1
            groups.inbox = [(1, 7, OTHER_KEY, 2, 'two'), (2, 7, OTHER_KEY, 3, 'three')]
            return first, await client.receive()
        (first, second), _ = self.run_with(groups, scenario)
        self.assertEqual([r.text for r in first], ['one', 'two'])
        self.assertEqual([r.text for r in second], ['three'])

    def test_coming_and_admin_only_when_the_board_has_them(self):
        def rig():
            groups = FakeGroups()
            groups.add(0, 7, 2, 0, [('Phone A', ADMIN_KEY, 1), ('Board B', OTHER_KEY, 2)], 'Camp')
            groups.add(1, 8, 1, 0, [('PC member', OWN_KEY, 1)], 'Mine')
            return groups

        async def scenario(client):
            await client.refresh()
            return client.admins, await client.coming(client.find('camp'))
        groups = rig()
        found, _ = self.run_with(groups, scenario)
        self.assertEqual(found, ({7: False, 8: True}, [('Board B', 3)]))
        groups = rig()
        found, _ = self.run_with(groups, scenario, features=0xffff)
        self.assertEqual(found, ({7: None, 8: None}, []))
        self.assertEqual(groups.asked, [])

    def test_join_problems_are_said_in_words(self):
        code = encode_invite_text(invite_bytes(ADMIN_KEY, 4242, 1, 0, 'Lake loop', bytes([2]) * 16))

        class Refuses(FakeGroups):
            def handle(self, p):
                return header(p[5], 'refused') if p[5] == g.Op.JOIN else super().handle(p)

        async def join(client):
            return await client.join(code, wait_s=5.0)
        with self.assertRaisesRegex(SessionError, 'works once, for 3 minutes'):
            self.run_with(Refuses(), join)
        full = FakeGroups()
        for slot in range(4):
            full.add(slot, 50 + slot, 2, 0, [('A', ADMIN_KEY, 1)], f'Old {slot}', state=3 if slot else 1)
        with self.assertRaisesRegex(SessionError, 'clear it to make room'):
            self.run_with(full, join)
        self.assertNotIn('bytes', full.join)

        class Cancels(FakeGroups):
            def handle(self, p):
                out = super().handle(p)
                if p[5] == g.Op.JOIN:
                    self.join_steps = ['waiting', 'cancelled']
                return out
        with self.assertRaisesRegex(SessionError, "The join didn't happen"):
            self.run_with(Cancels(), join)

    def test_a_group_listed_late_is_picked_up_later(self):
        groups = FakeGroups()
        groups.list_after = 10 ** 6
        code = encode_invite_text(invite_bytes(ADMIN_KEY, 4242, 1, 2, 'Lake loop', bytes([2]) * 16))
        saved = groups_module.LISTED_WAIT_S
        groups_module.LISTED_WAIT_S = 0.01

        async def scenario(client):
            joined = await client.join(code, share=True, wait_s=5.0)
            self.assertIsNone(joined)
            self.assertIsNone(await client.settle_join())
            groups.list_after = 1
            return await client.settle_join(), client.pending
        try:
            (late, pending), _ = self.run_with(groups, scenario)
        finally:
            groups_module.LISTED_WAIT_S = saved
        self.assertEqual(late.name, 'Lake loop')
        self.assertIsNone(pending)
        self.assertEqual(groups.sharing, {4242})  # the agreement given at the join still counts

    def test_leave_end_remove_forget_pairs(self):
        groups = FakeGroups()
        groups.add(0, 7, 2, 0, [('Phone A', ADMIN_KEY, 1), ('Board B', OTHER_KEY, 2)], 'Camp')
        groups.add(1, 8, 1, 0, [('PC member', OWN_KEY, 1)], 'Mine')

        async def scenario(client):
            await client.refresh()
            pairs = await client.pairs(client.find('camp'))
            await client.leave(client.find('camp'))
            await client.end(client.find('mine'))
            ended = client.find('mine').state
            with self.assertRaises(SessionError):
                await client.forget(client.find('camp'))
            await client.stop_trust(client.find('camp'))
            removed = client.find('camp').state
            await client.forget(client.find('camp'))
            return pairs, ended, removed, [x.name for x in client.groups]
        (pairs, ended, removed, left), _ = self.run_with(groups, scenario)
        self.assertEqual(pairs, [('Board B', 'waiting')])
        self.assertEqual((ended, removed, left), ('ended', 'distrusted', ['Mine']))

    def test_shell_commands_log_only_the_verb(self):
        from pc_member import cli
        groups = FakeGroups()
        code = encode_invite_text(invite_bytes(ADMIN_KEY, 4242, 1, 0, 'Lake loop', bytes([2]) * 16))

        async def scenario(client):
            member = client.session
            for line in ('groups', f'join {code} 10', 'group-send lake "hello there"', 'group-delivery',
                         'group-read', 'group-send nothing x', 'quit'):
                if not await cli.run_line(member, line):
                    break
            return member
        _, log = self.run_with(groups, scenario)
        commands = [r for r in log.records if r['event'] == 'command']
        self.assertEqual([r['command'] for r in commands],
                         ['groups', 'join', 'group-send', 'group-delivery', 'group-read', 'group-send'])
        text = json.dumps(log.records)
        self.assertNotIn(code[20:60], text)
        self.assertIn('command_failed', [r['event'] for r in log.records])


if __name__ == '__main__':
    unittest.main(verbosity=1)
