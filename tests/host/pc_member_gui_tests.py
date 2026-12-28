"""Host tests for the PC member tool's test page (tools/pc_member/gui.py, D-373): the local web API (address,
key, page rules) and the page's actions against a fake board. No Bluetooth, no browser, no device access."""
from __future__ import annotations

import asyncio
import json
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import pc_member_tests as base  # noqa: E402  (shared fake board; also puts tools/ on the path)
import pc_member_direct_tests as direct_tests  # noqa: E402
import pc_member_groups_tests as group_tests  # noqa: E402

from pc_member import gui  # noqa: E402
from pc_member import codec  # noqa: E402
from pc_member.codec import ConfigKind  # noqa: E402
from pc_member.eventlog import MemoryLog  # noqa: E402
from pc_member.groups import encode_invite_text  # noqa: E402
from pc_member.session import MemberSession  # noqa: E402


class Book:
    def __init__(self):
        self.boards = {'board-c': 'saved'}

    def load(self):
        return dict(self.boards)

    def save(self, label, address):
        self.boards[label] = address

    def address(self, label):
        return self.boards[label]

    def forget(self, label):
        return self.boards.pop(label, None) is not None


class Rig:
    """A GuiApp whose board is the shared fake board with groups, direct chats and location behind it."""

    def __init__(self):
        self.board = base.FakeBoard()
        self.groups = group_tests.FakeGroups()
        self.direct = direct_tests.FakeDirect()
        self.board.handlers[ConfigKind.GROUP_REQUEST] = self.groups.handle
        self.board.handlers[ConfigKind.DIRECT_REQUEST] = self.direct.handle
        self.board.handlers[ConfigKind.LOCATION_REQUEST] = self.groups.handle_location
        self.region = {'revision': 0, 'selection': 0}
        self.name = {'revision': 3, 'name': 'Board C'}
        self.board.handlers[ConfigKind.REGION_REQUEST] = self._region
        self.board.handlers[ConfigKind.NAME_REQUEST] = self._name
        self.logs: list[MemoryLog] = []

        def log_factory(_label):
            log = MemoryLog()
            self.logs.append(log)
            return log

        async def open_board(_label, log, auto_reconnect=True, **_options):
            member = MemberSession(lambda f, dc: base.FakeLink(self.board, f, dc), log, auto_reconnect)
            await member.connect()
            return member
        self.app = gui.GuiApp(book=Book(), open_board=open_board, log_factory=log_factory)

    def _region(self, payload):
        p = codec.decode_region(payload)
        if p.kind == 1:
            return codec.encode_region(codec.RegionPayload(0x81, 0, self.region['revision'], self.region['selection']))
        if p.revision != self.region['revision']:
            return codec.encode_region(codec.RegionPayload(0x83, 2))
        self.region = {'revision': p.revision + 1, 'selection': p.selection_id}
        return codec.encode_region(codec.RegionPayload(0x82, 0, p.revision + 1, p.selection_id))

    def _name(self, payload):
        p = codec.decode_name(payload)
        if p.kind == 1:
            return codec.encode_name(codec.NamePayload(0x81, self.name['revision'], self.name['name']))
        self.name = {'revision': p.revision + 1, 'name': p.name}
        return codec.encode_name(codec.NamePayload(0x82, p.revision + 1, p.name))

    def text(self) -> str:
        return json.dumps([r for log in self.logs for r in log.records])

    async def act(self, action, **args):
        result = await self.app.act(action, args)
        if result.get('pending'):
            await self.app._task
            result = self.app._task.result()
        return result


def run(scenario):
    async def go():
        rig = Rig()
        try:
            return await scenario(rig), rig
        finally:
            await rig.app.close()
    return asyncio.run(go())


class ServerTests(unittest.TestCase):
    def call(self, method, target, headers=None, body=b''):
        async def go():
            server = gui.GuiServer(gui.GuiApp(book=Book(), log_factory=lambda _l: MemoryLog()))
            await server.start()
            try:
                host = server._server.sockets[0].getsockname()[0]
                reader, writer = await asyncio.open_connection('127.0.0.1', server.port)
                h = {'Host': f'127.0.0.1:{server.port}', 'Content-Length': str(len(body))}
                h.update({k: v.replace('{token}', server.token).replace('{port}', str(server.port))
                          for k, v in (headers or {}).items()})
                target_text = target.replace('{token}', server.token)
                writer.write((f'{method} {target_text} HTTP/1.1\r\n' + ''.join(f'{k}: {v}\r\n' for k, v in h.items())
                              + '\r\n').encode() + body)
                await writer.drain()
                raw = await reader.read()
                writer.close()
                return host, server.token, raw
            finally:
                await server.stop()
        host, token, raw = asyncio.run(go())
        head, _, payload = raw.partition(b'\r\n\r\n')
        lines = head.decode().split('\r\n')
        status = int(lines[0].split(' ')[1])
        headers = {k.lower(): v for k, _, v in (x.partition(': ') for x in lines[1:])}
        return host, token, status, headers, payload

    def test_listens_on_localhost_only(self):
        host, *_ = self.call('GET', '/?t={token}')
        self.assertEqual(host, '127.0.0.1')

    def test_page_needs_the_run_key(self):
        _, _, status, _, body = self.call('GET', '/')
        self.assertEqual(status, 403)
        self.assertNotIn(b'Traceback', body)
        _, _, status, _, _ = self.call('GET', '/?t=wrong')
        self.assertEqual(status, 403)

    def test_page_carries_key_and_strict_rules(self):
        _, token, status, headers, body = self.call('GET', '/?t={token}')
        self.assertEqual(status, 200)
        self.assertIn(token.encode(), body)
        self.assertNotIn(b'__TOKEN__', body)
        self.assertNotIn(b'__NONCE__', body)
        csp = headers['content-security-policy']
        self.assertIn("default-src 'none'", csp)
        self.assertIn("connect-src 'self'", csp)
        self.assertNotIn('unsafe-eval', csp)
        self.assertEqual(headers['x-frame-options'], 'DENY')
        for tab in (b'Messages', b'Group', b'Device'):
            self.assertIn(tab, body)

    def test_other_host_names_are_refused(self):
        _, _, status, _, _ = self.call('GET', '/?t={token}', {'Host': 'example.test:{port}'})
        self.assertEqual(status, 403)

    def test_api_needs_the_key_header(self):
        _, _, status, _, _ = self.call('GET', '/api/state')
        self.assertEqual(status, 403)
        _, _, status, _, body = self.call('GET', '/api/state', {'X-Token': '{token}'})
        self.assertEqual(status, 200)
        state = json.loads(body)
        self.assertEqual((state['connection'], state['boards']), ('not connected', ['board-c']))

    def test_actions_are_json_only(self):
        _, _, status, _, _ = self.call('POST', '/api/action', {'X-Token': '{token}', 'Content-Type': 'text/plain'},
                                       b'name=scan')
        self.assertEqual(status, 415)

    def test_unknown_action_answers_in_words(self):
        body = json.dumps({'name': 'format_disk', 'args': {}}).encode()
        _, _, status, _, payload = self.call('POST', '/api/action',
                                             {'X-Token': '{token}', 'Content-Type': 'application/json'}, body)
        self.assertEqual(status, 200)
        self.assertEqual(json.loads(payload), {'ok': False,
                                               'error': 'The page asked for something this tool does not know.'})

    def test_large_bodies_are_refused(self):
        _, _, status, _, _ = self.call('POST', '/api/action', {'X-Token': '{token}', 'Content-Type':
                                                               'application/json'}, b'x' * (gui.MAX_BODY + 1))
        self.assertEqual(status, 413)


class AppTests(unittest.TestCase):
    def test_actions_need_a_board(self):
        async def scenario(rig):
            return await rig.act('group_send', slot='0', text='hi')
        result, rig = run(scenario)
        self.assertEqual(result, {'ok': False, 'error': 'Connect to a board first.'})
        self.assertEqual(rig.app.notices[0]['level'], 'error')

    def test_connect_reads_status_groups_and_chats(self):
        async def scenario(rig):
            rig.groups.add(1, 77, 2, 1, [('Admin person', group_tests.ADMIN_KEY, 1)], 'Ridge')
            rig.direct.slots[3] = ('ready', 9, 'Ana')
            await rig.act('connect', label='board-c')
            return rig.app.state()
        state, _ = run(scenario)
        self.assertEqual((state['board'], state['connection']), ('board-c', 'connected'))
        self.assertEqual(state['status']['name'], 'Board C')
        self.assertEqual(state['status']['firmware'], '1.0.0-test')
        self.assertEqual([g['name'] for g in state['groups']], ['Ridge'])
        self.assertEqual([(c['name'], c['ready']) for c in state['chats']], [('Ana', True)])
        json.dumps(state)  # the page reads it as JSON

    def test_set_up_a_new_board(self):
        async def scenario(rig):
            await rig.act('connect', label='board-c')
            before = rig.app.state()['status']['region']
            refused = await rig.act('region', region='EU868')
            saved = await rig.act('region', region='US915')
            named = await rig.act('device_name', name='Trail Bench 3')
            nearby = await rig.act('public_name', name='Trail Bench 3')
            return before, refused, saved, named, nearby, rig.app.state()['status']
        (before, refused, saved, named, nearby, status), rig = run(scenario)
        self.assertEqual(before, 'none saved (the board does not transmit)')
        self.assertEqual(refused, {'ok': False, 'error': 'V1 uses US915 only.'})
        self.assertEqual(saved['message'], 'Radio region saved: US915. The board may transmit now.')
        self.assertEqual((status['region'], status['name']), ('US915', 'Trail Bench 3'))
        self.assertEqual(rig.region, {'revision': 1, 'selection': 1})
        self.assertTrue(named['ok'] and nearby['ok'])

    def test_create_invite_shows_code_but_logs_none(self):
        async def scenario(rig):
            await rig.act('connect', label='board-c')
            refused = await rig.act('group_create', name='Valley', rule='required', agree=False)
            await rig.act('group_create', name='Valley', rule='required', agree=True)
            slot = rig.app.state()['groups'][0]['slot']
            await rig.act('invite', slot=str(slot), label='For Ben')
            return refused, rig.app.state()
        (refused, state), rig = run(scenario)
        self.assertFalse(refused['ok'])
        self.assertIn('agree', refused['error'].lower())
        code = state['invite']['code']
        self.assertTrue(code.startswith('MESHTRAIL-INVITE-1:'))
        self.assertNotIn(code[20:60], rig.text())

    def test_join_checks_rule_and_agreement(self):
        code = encode_invite_text(group_tests.invite_bytes(group_tests.ADMIN_KEY, 4242, 1, 2, 'Lake loop',
                                                           bytes([2]) * 16))

        async def scenario(rig):
            await rig.act('connect', label='board-c')
            check = await rig.act('invite_check', code=code)
            refused = await rig.act('join', code=code, agree=False)
            bad = await rig.act('invite_check', code='hello')
            return check, refused, bad
        (check, refused, bad), rig = run(scenario)
        self.assertEqual((check['label'], check['rule']), ('Lake loop', 'required'))
        self.assertFalse(refused['ok'])
        self.assertEqual(bad, {'ok': False, 'error': 'That is not a MeshTrail invite code (it must start with MESHTRAIL-INVITE-1:)'})
        self.assertNotIn(code[25:70], rig.text())

    def test_group_texts_and_delivery(self):
        async def scenario(rig):
            rig.groups.add(0, 7, 2, 0, [('Admin person', group_tests.ADMIN_KEY, 1),
                                        ('Ben', group_tests.OTHER_KEY, 2)], 'Ridge')
            await rig.act('connect', label='board-c')
            sent = await rig.act('group_send', slot='0', text='on my way')
            rig.groups.inbox = [(1, 7, group_tests.OTHER_KEY, 1, 'see you')]
            await rig.app.poll_once()
            return sent, rig.app.state()
        (sent, state), _ = run(scenario)
        self.assertTrue(sent['ok'])
        key = state['groups'][0]['key']
        messages = state['conversations'][key]['messages']
        self.assertEqual([(m['mine'], m['text']) for m in messages], [(True, 'on my way'), (False, 'see you')])
        self.assertEqual(messages[0]['state'], 'Delivered to 1 of 2, still sending \u00b7 1 member not connected yet')
        self.assertEqual(messages[1]['from'], 'Ben')

    def test_direct_chat_by_code_opens_and_sends(self):
        async def scenario(rig):
            await rig.act('connect', label='board-c')
            joined = await rig.act('chat_join', code='123 456')
            opened = rig.app.state()['open']
            chat = rig.app.state()['chats'][0]
            sent = await rig.act('chat_send', slot=str(chat['slot']), text='hello')
            rig.direct.inbox = [(1, 500, 'hi back')]
            await rig.app.poll_once()
            return joined, opened, sent, rig.app.state()
        old = direct_tests.d
        import pc_member.direct as direct_module
        saved = direct_module.POLL_S
        direct_module.POLL_S = 0.01
        try:
            (joined, opened, sent, state), rig = run(scenario)
        finally:
            direct_module.POLL_S = saved
        self.assertTrue(joined['ok'])
        self.assertEqual(rig.direct.begun, (old.ROLE_JOIN, 123456))
        self.assertTrue(sent['ok'], sent)
        self.assertEqual(opened, {'key': state['chats'][0]['key'], 'n': 1})
        key = state['chats'][0]['key']
        self.assertEqual([(m['mine'], m['text']) for m in state['conversations'][key]['messages']],
                         [(True, 'hello'), (False, 'hi back')])
        self.assertNotIn('123456', rig.text())

    def test_chat_request_answer_opens_the_chat(self):
        async def scenario(rig):
            await rig.act('connect', label='board-c')
            rig.direct.requests = [(77, 'Ana')]
            await rig.app.poll_once()
            requests = rig.app.state()['requests']
            answered = await rig.act('chat_answer', id=77)
            return requests, answered, rig.app.state()
        import pc_member.direct as direct_module
        saved = direct_module.POLL_S
        direct_module.POLL_S = 0.01
        try:
            (requests, answered, state), _ = run(scenario)
        finally:
            direct_module.POLL_S = saved
        self.assertEqual([(r['id'], r['name']) for r in requests], [(77, 'Ana')])
        self.assertTrue(answered['ok'], answered)
        self.assertEqual(state['open']['key'], state['chats'][0]['key'])
        self.assertEqual(state['chats'][0]['state'], 'Connected')
        self.assertEqual(state['requests'], [])

    def test_test_position_kept_in_memory_not_logged(self):
        async def scenario(rig):
            await rig.act('connect', label='board-c')
            bad = await rig.act('position', lat='91', lon='0')
            typo = await rig.act('position', lat='45.2671x', lon='19.8335')
            self.assertEqual(typo['error'], 'Type the latitude and longitude as numbers in degrees, with a dot for decimals.')
            good = await rig.act('position', lat='45.2671', lon='19.8335')
            on = rig.app.state()['position']
            await rig.act('position', off=True)
            return bad, good, on, rig.app.state()['position']
        (bad, good, on, off), rig = run(scenario)
        self.assertFalse(bad['ok'])
        self.assertTrue(good['ok'])
        self.assertEqual(on, {'lat': 45.2671, 'lon': 19.8335})
        self.assertIsNone(off)
        self.assertNotIn('45.2671', rig.text())
        self.assertNotIn('452671', rig.text())

    def test_join_opens_the_chat_and_shares_the_test_position(self):
        code = encode_invite_text(group_tests.invite_bytes(group_tests.ADMIN_KEY, 4242, 1, 2, 'Lake loop',
                                                           bytes([2]) * 16))
        words = []

        async def scenario(rig):
            await rig.act('connect', label='board-c')
            joined = await rig.act('join', code=code, agree=True)
            state = rig.app.state()
            group = state['groups'][0]
            words.append(group['sharing']['words'])
            stop = await rig.act('group_share', slot=str(group['slot']), on=False)
            await rig.act('position')
            words.append(rig.app.state()['groups'][0]['sharing']['words'])
            return joined, state, group, stop, rig.app.state()['position']
        (joined, state, group, stop, position), rig = run(scenario)
        self.assertEqual(joined['message'], 'Joined "Lake loop".')
        self.assertEqual(state['open'], {'key': group['key'], 'n': 1})
        self.assertEqual((group['admin'], group['sharing']['on'], group['sharing']['fix']), (False, True, False))
        self.assertEqual(words, ['Your location: sharing is on, waiting for a GPS fix',
                                 'Your location: shared every 5 minutes from the test position'])
        self.assertEqual(stop['error'], 'This group requires sharing. To stop, leave the group.')
        self.assertEqual(position, {'lat': 40.0, 'lon': -100.0})

    def test_sharing_the_board_refuses(self):
        async def scenario(rig):
            rig.groups.add(0, 7, 2, 1, [('Admin person', group_tests.ADMIN_KEY, 1)], 'Ridge')
            rig.groups.share_status = 3
            await rig.act('connect', label='board-c')
            return await rig.act('group_share', slot='0', on=True)
        result, _ = run(scenario)
        self.assertEqual(result['error'], "Your device can't share your location here right now.")

    def test_an_update_needed_stops_groups_and_chats_only(self):
        async def scenario(rig):
            rig.board.compat_status = 1
            connected = await rig.act('connect', label='board-c')
            refused = [await rig.act(name, code='123456') for name in ('groups', 'chat_start', 'join')]
            renamed = await rig.act('device_name', name='Bench 3')
            await rig.app.poll_once()
            return connected, refused, renamed, rig.app.state()
        (connected, refused, renamed, state), rig = run(scenario)
        self.assertFalse(connected['ok'])
        self.assertEqual({r['error'] for r in refused}, {state['update_needed']})
        self.assertIn('Update this tool', state['update_needed'])
        self.assertTrue(renamed['ok'])
        self.assertEqual((state['connection'], state['status']['name']), ('connected', 'Bench 3'))
        self.assertFalse(rig.direct.begun)

    def test_the_same_board_goes_on_with_its_messages(self):
        async def scenario(rig):
            rig.groups.add(0, 7, 2, 0, [('Admin person', group_tests.ADMIN_KEY, 1),
                                        ('Ben', group_tests.OTHER_KEY, 2)], 'Ridge')
            rig.groups.inbox = [(1, 7, group_tests.OTHER_KEY, 1, 'see you')]
            await rig.act('connect', label='board-c')
            await rig.app.poll_once()
            await rig.act('disconnect')
            await rig.act('connect', label='board-c')
            await rig.app.poll_once()
            return rig.app.state()
        state, _ = run(scenario)
        messages = state['conversations'][state['groups'][0]['key']]['messages']
        self.assertEqual([m['text'] for m in messages], ['see you'])

    def test_forget_a_pairing(self):
        class Transport:
            removed = []

            async def unpair(self, address):
                self.removed.append(address)
                return '0'

        async def scenario(rig):
            rig.app._transport = Transport()
            await rig.act('connect', label='board-c')
            result = await rig.act('forget', label='board-c')
            return result, rig.app.state()
        (result, state), _ = run(scenario)
        self.assertTrue(result['ok'], result)
        self.assertEqual((state['boards'], state['board'], Transport.removed), ([], None, ['saved']))

    def test_page_has_no_terminal_steps_and_no_fixed_colours(self):
        page = gui.PAGE.read_text(encoding='utf-8')
        style, rest = page.split('</style>', 1)
        rules = style.split('* { box-sizing', 1)[1].replace('background:#fff; }  /* a QR', '')
        self.assertNotRegex(rules, r'#[0-9a-f]{3,6}\b')
        self.assertIn('prefers-color-scheme:dark', style)
        self.assertNotIn('pip install', rest)
        import re
        ids = set(re.findall(r'id="(\w+)"', page))
        self.assertEqual(set(re.findall(r"\$\('(\w+)'\)", page)) - ids, set())

    def test_errors_are_words_not_traces(self):
        async def scenario(rig):
            await rig.act('connect', label='board-c')

            async def broken(_args):
                raise RuntimeError('internal detail')
            rig.app._do_status = broken
            return await rig.act('status')
        result, rig = run(scenario)
        self.assertFalse(result['ok'])
        self.assertEqual(result['error'], 'Something went wrong (RuntimeError). The log has the details.')
        self.assertNotIn('internal detail', rig.text())

    def test_one_action_at_a_time(self):
        async def scenario(rig):
            gate = asyncio.Event()

            async def slow(_args):
                rig.app.activity = 'Looking for boards'
                await gate.wait()
                return 'done'
            rig.app._do_scan = slow
            first = await rig.app.act('scan', {})
            second = await rig.app.act('scan', {})
            stopped = await rig.app.act('cancel', {})
            await asyncio.sleep(0)
            return first, second, stopped
        saved = gui.QUICK_S
        gui.QUICK_S = 0.05
        try:
            (first, second, stopped), _ = run(scenario)
        finally:
            gui.QUICK_S = saved
        self.assertEqual(first, {'ok': True, 'pending': True})
        self.assertEqual(second, {'ok': False, 'error': 'Still busy: Looking for boards. Wait for it to finish.'})
        self.assertTrue(stopped['ok'])


if __name__ == '__main__':
    unittest.main()
