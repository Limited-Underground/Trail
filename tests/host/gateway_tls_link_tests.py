#!/usr/bin/env python3
"""The board's end of the secure gateway link (D-465) against a stand-in for the server, over loopback.

The board's own code (gateway_tls.cpp, gateway_secure_link.hpp) runs in a small program with the Mbed TLS version of
the board's ESP-IDF; Python's ssl module is the server. Every certificate and key is made when the test runs and is
gone after it. No device, no other computer; the pinned Mbed TLS source is downloaded once (mbedtls_host.py)."""
from __future__ import annotations

import datetime
import hashlib
import json
from pathlib import Path
import secrets
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import unittest

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID

import mbedtls_host

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools'))
import gateway_link_client as wire  # noqa: E402

GATEWAY = ROOT / 'firmware/components/gateway'
EXAMPLE_KEY = '000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f'
EXAMPLE_HASH = '630dcd2966c4336691125448bbb25b4ff412a49c732db2c8abc1b8581bd710dd'
UTC = datetime.timezone.utc


class Identity:
    """A server certificate and its private key, made now."""

    def __init__(self, folder: Path, name: str = 'MeshTrail Server', signer: 'Identity | None' = None,
                 authority: bool = False, years: tuple[int, int] = (2026, 2046), usage: str | None = None,
                 server_use: bool | None = None):
        self.key = ec.generate_private_key(ec.SECP256R1())
        self.name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, name)])
        builder = (x509.CertificateBuilder().subject_name(self.name)
                   .issuer_name(signer.name if signer else self.name)
                   .public_key(self.key.public_key()).serial_number(x509.random_serial_number())
                   .not_valid_before(datetime.datetime(years[0], 1, 1, tzinfo=UTC))
                   .not_valid_after(datetime.datetime(years[1], 1, 1, tzinfo=UTC)))
        if authority:
            builder = builder.add_extension(x509.BasicConstraints(ca=True, path_length=None), critical=True)
        if usage:
            fields = dict.fromkeys(('digital_signature', 'content_commitment', 'key_encipherment', 'data_encipherment',
                                    'key_agreement', 'key_cert_sign', 'crl_sign', 'encipher_only', 'decipher_only'),
                                   False)
            builder = builder.add_extension(x509.KeyUsage(**{**fields, usage: True}), critical=True)
        if server_use is not None:
            use = ExtendedKeyUsageOID.SERVER_AUTH if server_use else ExtendedKeyUsageOID.CLIENT_AUTH
            builder = builder.add_extension(x509.ExtendedKeyUsage([use]), critical=False)
        self.certificate = builder.sign(signer.key if signer else self.key, hashes.SHA256())
        self.pem = self.certificate.public_bytes(serialization.Encoding.PEM).decode('ascii')
        self.chain = folder / f'{secrets.token_hex(8)}.pem'
        # Python's ssl loads files only; the folder goes with the test.
        self.chain.write_bytes(self.key.private_bytes(serialization.Encoding.PEM,
                                                      serialization.PrivateFormat.PKCS8,
                                                      serialization.NoEncryption())
                               + self.pem.encode('ascii') + (signer.pem.encode('ascii') if signer else b''))


class Server:
    """One step of `steps` per connection: welcome, drop, cut, mute or plain. Keeps what the board sent."""

    def __init__(self, identity: Identity | None, keys: tuple[str, ...] = (), steps: tuple[str, ...] = ('welcome',),
                 newest=ssl.TLSVersion.TLSv1_2, oldest=ssl.TLSVersion.TLSv1_2):
        self.keys = {hashlib.sha256(bytes.fromhex(key)).hexdigest() for key in keys}
        self.steps = steps
        self.names: list[str | None] = []
        self.versions: list[str | None] = []
        self.hellos: list[dict] = []
        self.raw = b''
        self.problems: list[str] = []
        self.context = None
        if identity:
            self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            self.context.minimum_version, self.context.maximum_version = oldest, newest
            self.context.load_cert_chain(identity.chain)
            self.context.sni_callback = lambda _s, name, _c: self.names.append(name)
        self.listener = socket.create_server(('127.0.0.1', 0))
        self.listener.settimeout(20)
        self.port = self.listener.getsockname()[1]
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self) -> None:
        for step in self.steps:
            try:
                sock, _ = self.listener.accept()
            except OSError:
                return
            sock.settimeout(10)
            try:
                self.one(sock, step)
            except (OSError, wire.LinkError) as problem:
                self.problems.append(type(problem).__name__)
            finally:
                sock.close()

    def one(self, sock: socket.socket, step: str) -> None:
        if step == 'cut':  # the link is lost during the handshake
            sock.recv(1)
            return reset(sock)
        if step == 'mute':
            sock.recv(1)
            sock.settimeout(5)
            while sock.recv(4096):
                pass
            return None
        if step == 'plain':  # the plain port: it keeps every byte the board says
            sock.settimeout(1)
            try:
                while data := sock.recv(4096):
                    self.raw += data
                    sock.sendall(b'HTTP/1.1 400 Bad Request\r\n\r\n')
            except OSError:
                pass
            return None
        if self.context:
            sock = self.context.wrap_socket(sock, server_side=True)
            self.versions.append(sock.version())
        try:
            self.talk(sock, step)
        finally:
            sock.close()

    def talk(self, sock: socket.socket, step: str) -> None:
        head = b''
        while b'\r\n\r\n' not in head:
            data = sock.recv(4096)
            if not data:
                return
            head += data
        asked = dict(line.split(': ', 1) for line in head.decode('ascii').split('\r\n')[1:] if ': ' in line)
        sock.sendall(('HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n'
                      f'Sec-WebSocket-Accept: {wire.ws_accept(asked["Sec-WebSocket-Key"])}\r\n\r\n').encode('ascii'))
        link = wire.WebSocket(sock, client=False, rest=head.split(b'\r\n\r\n', 1)[1])
        hello = json.loads(link.receive())
        self.hellos.append(hello)
        command = {'type': 'command', 'id': 'c-1', 'name': 'group.list'}
        if step == 'early command':
            link.send_json(command)
        elif self.context:
            key = hello.get('key', '')
            if len(key) != 64 or hashlib.sha256(bytes.fromhex(key)).hexdigest() not in self.keys:
                link.send_json({'type': 'error', 'id': None, 'code': 'key_refused'})
                return
        # In small pieces, so one message is spread over many TLS records.
        message = json.dumps({'type': 'welcome', 'server': 'TS', 'protocol': 'dev-1'}).encode('ascii')
        for byte in struct.pack('!BB', 0x81, len(message)) + message:
            sock.sendall(bytes([byte]))
        link.send_json(command)
        if step == 'withdrawn':
            link.send_json({'type': 'error', 'id': None, 'code': 'key_refused'})
        if step == 'drop':  # the link is lost, without a goodbye
            return reset(sock)
        if step == 'withdrawn':
            sock.recv(4096)


def reset(sock: socket.socket) -> None:
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack('hh' if sys.platform == 'win32' else 'ii', 1, 0))
    sock.close()


class SecureLink(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.temporary = tempfile.TemporaryDirectory(prefix='gateway-tls-')
        cls.addClassCleanup(cls.temporary.cleanup)
        cls.folder = Path(cls.temporary.name)
        library = mbedtls_host.Library(cls.folder / 'mbedtls')
        cls.program = cls.folder / 'gateway_tls_link_client.exe'
        mbedtls_host.run([
            mbedtls_host.tool('g++'), '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror', '-fno-exceptions',
            '-fno-rtti', '-static', f'-I{(GATEWAY / "include").as_posix()}',
            *(flag.replace('-I', '-isystem', 1) if flag.startswith('-I') else flag for flag in library.flags),
            str(ROOT / 'tests/host/gateway_tls_link_client.cpp'), str(GATEWAY / 'src/gateway_tls.cpp'),
            str(GATEWAY / 'src/gateway_link_dev0.cpp'), *library.link, '-o', str(cls.program)])
        cls.current, cls.next = Identity(cls.folder), Identity(cls.folder)
        cls.key = secrets.token_hex(32)

    def board(self, server: Server, certificates: str, key: str | None = None, tries: int = 1,
              limit: int = 5000) -> list[str]:
        self.addCleanup(server.listener.close)
        done = subprocess.run([str(self.program), str(server.port), str(tries), str(limit)],
                              input=(key or self.key) + '\n' + certificates, capture_output=True, text=True,
                              timeout=60)
        server.thread.join(10)
        self.assertEqual((done.returncode, done.stderr), (0, ''))
        self.assertNotIn(key or self.key, done.stdout)
        return done.stdout.split('\n')[:-1]

    GOOD = ['tls ok', 'certificate=1', 'welcome secure=1', 'command taken=1']

    def refused(self, server: Server, certificates: str) -> None:
        self.assertEqual(self.board(server, certificates), ['tls certificate refused', 'wait=5000'])
        self.assertEqual(server.hellos, [])

    def test_the_right_certificate(self) -> None:
        server = Server(self.current, (self.key,))
        said = self.board(server, self.current.pem)
        self.assertEqual(said[:4], self.GOOD)
        self.assertEqual(said[-1], 'wait=5000')
        self.assertEqual(server.hellos[0]['key'], self.key)
        self.assertEqual(server.names, [None], 'no server name is sent')
        self.assertEqual(server.versions, ['TLSv1.2'])

    def test_the_example_of_the_contract(self) -> None:
        self.assertEqual(hashlib.sha256(bytes.fromhex(EXAMPLE_KEY)).hexdigest(), EXAMPLE_HASH)
        server = Server(self.current, (EXAMPLE_KEY,))
        self.assertEqual(self.board(server, self.current.pem, EXAMPLE_KEY)[:4], self.GOOD)
        self.assertEqual(server.hellos[0]['key'], EXAMPLE_KEY)

    def test_a_wrong_certificate(self) -> None:
        self.refused(Server(Identity(self.folder), (self.key,)), self.current.pem)
        self.refused(Server(Identity(self.folder), (self.key,)), self.current.pem + self.next.pem)

    def test_a_certificate_signed_by_the_right_one(self) -> None:
        authority = Identity(self.folder, authority=True)
        self.refused(Server(Identity(self.folder, 'other', signer=authority), (self.key,)), authority.pem)
        self.assertEqual(self.board(Server(authority, (self.key,)), authority.pem)[:4], self.GOOD)

    def test_the_next_certificate(self) -> None:
        both = self.current.pem + self.next.pem
        said = self.board(Server(self.next, (self.key,)), both)
        self.assertEqual(said[:4], ['tls ok', 'certificate=2', *self.GOOD[2:]])
        self.assertEqual(self.board(Server(self.current, (self.key,)), both)[:4], self.GOOD)

    def test_neither_name_nor_dates_count(self) -> None:
        for name, years in (('another.example', (2026, 2046)), ('old', (2001, 2002)), ('early', (2090, 2099))):
            with self.subTest(name=name):
                identity = Identity(self.folder, name, years=years)
                self.assertEqual(self.board(Server(identity, (self.key,)), identity.pem)[:4], self.GOOD)

    def test_key_usage_fields(self) -> None:
        good = Identity(self.folder, usage='digital_signature', server_use=True)
        self.assertEqual(self.board(Server(good, (self.key,)), good.pem)[:4], self.GOOD)
        wrong = Identity(self.folder, server_use=False)
        self.refused(Server(wrong, (self.key,)), wrong.pem)
        # Here the stand-in itself finds no way to use its certificate.
        wrong = Identity(self.folder, usage='key_agreement')
        self.assertEqual(self.board(Server(wrong, (self.key,)), wrong.pem), ['tls failed', 'wait=5000'])

    def test_a_refused_key(self) -> None:
        server = Server(self.current, (), ('welcome',) * 3)
        said = self.board(server, self.current.pem, tries=3)
        self.assertEqual(said, ['tls ok', 'certificate=1', 'key refused', 'wait=60000'] * 3)

    def test_a_key_withdrawn_on_an_open_link(self) -> None:
        said = self.board(Server(self.current, (self.key,), ('withdrawn', 'welcome')), self.current.pem, tries=2)
        self.assertEqual(said[:6], [*self.GOOD, 'key refused', 'wait=60000'])
        self.assertEqual(said[6:10], self.GOOD)
        self.assertEqual(said[-1], 'wait=5000')

    def test_a_lost_link(self) -> None:
        said = self.board(Server(self.current, (self.key,), ('drop', 'cut', 'welcome')), self.current.pem, tries=3)
        first, second = said.index('wait=5000'), said.index('wait=10000')
        # A reset may overtake what was sent before it.
        self.assertEqual(said[:2], self.GOOD[:2])
        self.assertEqual(said[first + 1:second], ['tls failed'])
        self.assertEqual(said[second + 1:second + 5], self.GOOD, 'and it comes back')

    def test_a_server_that_says_nothing(self) -> None:
        said = self.board(Server(self.current, (), ('mute',)), self.current.pem, limit=600)
        self.assertEqual(said, ['tls timed out', 'wait=5000'])

    def test_no_command_before_welcome(self) -> None:
        said = self.board(Server(self.current, (self.key,), ('early command',)), self.current.pem)
        self.assertEqual(said[2:5], ['command taken=0', 'welcome secure=1', 'command taken=1'])

    def test_the_plain_port_with_a_certificate_set(self) -> None:
        server = Server(None, steps=('plain', 'plain'))
        said = self.board(server, self.current.pem, tries=2)
        self.assertEqual(said, ['tls failed', 'wait=5000', 'tls failed', 'wait=10000'])
        for secret in (self.key.encode('ascii'), b'hello', b'GET '):
            self.assertNotIn(secret, server.raw)
        self.assertEqual(server.raw[:1], b'\x16', 'only the start of a TLS handshake')

    def test_a_board_without_a_certificate(self) -> None:
        server = Server(None)
        said = self.board(server, '')
        self.assertEqual(said[:2], ['welcome secure=0', 'command taken=1'])
        self.assertNotIn('key', server.hellos[0])
        self.assertNotIn('directMessages', server.hellos[0])

    def test_tls_versions(self) -> None:
        both = Server(self.current, (self.key,), newest=ssl.TLSVersion.TLSv1_3)
        self.assertEqual(self.board(both, self.current.pem)[:4], self.GOOD)
        self.assertEqual(both.versions, ['TLSv1.2'], 'the board speaks 1.2')
        only_newest = Server(self.current, (self.key,), newest=ssl.TLSVersion.TLSv1_3, oldest=ssl.TLSVersion.TLSv1_3)
        self.assertEqual(self.board(only_newest, self.current.pem), ['tls failed', 'wait=5000'])

    def test_certificates_that_cannot_be_read(self) -> None:
        broken = self.current.pem.replace('MII', 'MIJ', 1)
        for text in ('no certificate', broken, self.current.pem + broken):
            self.assertEqual(self.board(Server(self.current, (self.key,)), text), ['tls bad settings', 'wait=5000'])


if __name__ == '__main__':
    unittest.main()
