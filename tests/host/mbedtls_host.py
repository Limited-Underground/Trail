"""Mbed TLS for the host tests: the official 4.1.0 release, the version in ESP-IDF 6.0.2, built as a static library.

The archive is used only when its size and SHA-256 equal the pin. OPENTRAIL_MBEDTLS_CACHE names an optional folder
that keeps it (and nothing else) between runs. Like the board's build it has TLS 1.2 and not TLS 1.3. Unlike there,
certificate dates are checked by default, so the tests show that the board's code ignores them itself."""
from __future__ import annotations

import concurrent.futures
import hashlib
import io
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import urllib.request

VERSION = '4.1.0'
URL = f'https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-{VERSION}/mbedtls-{VERSION}.tar.bz2'
SIZE = 7009629
SHA256 = '377a09cf8eb81b5fb2707045e5522d5489d3309fed5006c9874e60558fc81d10'
CACHE_ENV = 'OPENTRAIL_MBEDTLS_CACHE'
CRYPTO = 'tf-psa-crypto/'
SOURCES = ('library', CRYPTO + 'core', CRYPTO + 'dispatch', CRYPTO + 'extras', CRYPTO + 'platform',
           CRYPTO + 'utilities', CRYPTO + 'drivers/builtin/src', CRYPTO + 'drivers/p256-m',
           CRYPTO + 'drivers/p256-m/p256-m')
INCLUDES = ('include', 'library', CRYPTO + 'include', CRYPTO + 'core', CRYPTO + 'dispatch', CRYPTO + 'extras',
            CRYPTO + 'platform', CRYPTO + 'utilities', CRYPTO + 'drivers/builtin/include',
            CRYPTO + 'drivers/builtin/src', CRYPTO + 'drivers/everest/include', CRYPTO + 'drivers/p256-m',
            CRYPTO + 'drivers/p256-m/p256-m', CRYPTO + 'drivers/pqcp/include')
LIKE_THE_BOARD = '#undef MBEDTLS_SSL_PROTO_TLS1_3\n#undef MBEDTLS_SSL_EARLY_DATA\n'


def pinned(raw: bytes) -> bool:
    return len(raw) == SIZE and hashlib.sha256(raw).hexdigest() == SHA256


def archive() -> bytes:
    cache = os.environ.get(CACHE_ENV)
    kept = Path(cache) / URL.rsplit('/', 1)[1] if cache else None
    if kept and kept.is_file() and pinned(raw := kept.read_bytes()):
        return raw
    with urllib.request.urlopen(URL, timeout=60) as response:
        raw = response.read(SIZE + 1)
    if not pinned(raw):
        raise RuntimeError('the Mbed TLS archive does not equal its pin')
    if kept:
        kept.parent.mkdir(parents=True, exist_ok=True)
        part = kept.with_name(f'{kept.name}.{os.getpid()}.part')
        part.write_bytes(raw)
        os.replace(part, kept)
    return raw


def tool(name: str) -> str:
    root = os.environ.get('OPENTRAIL_MSYS2_ROOT', 'C:/msys64')
    installed = Path(root) / 'ucrt64/bin' / f'{name}.exe'
    if installed.is_file():
        return str(installed)
    found = shutil.which(name)
    if not found:
        raise RuntimeError(f'{name} is required')
    return found


def run(command: list[str]) -> None:
    environment = dict(os.environ)
    environment['PATH'] = str(Path(command[0]).parent) + os.pathsep + environment.get('PATH', '')
    done = subprocess.run(command, capture_output=True, text=True, env=environment)
    if done.returncode:
        raise RuntimeError(f'{Path(command[0]).name} failed:\n{done.stderr[-3000:]}')


class Library:
    """The unpacked source and its library in `folder`, which must not exist yet."""

    def __init__(self, folder: Path):
        folder.mkdir(parents=True)
        root = f'mbedtls-{VERSION}/'
        with tarfile.open(fileobj=io.BytesIO(archive()), mode='r:bz2') as packed:
            wanted = [entry for entry in packed if entry.isfile() and entry.name.endswith(('.c', '.h'))
                      and entry.name.startswith((root + 'library/', root + 'include/', root + CRYPTO))
                      and '/tests/' not in entry.name and '/programs/' not in entry.name
                      and '/mldsa-native/' not in entry.name]
            packed.extractall(folder, wanted, filter='data')
        source = folder / root
        config = folder / 'like_the_board.h'
        config.write_text(LIKE_THE_BOARD, encoding='utf-8')
        self.flags = [f'-DMBEDTLS_USER_CONFIG_FILE="{config.as_posix()}"',
                      *(f'-I{(source / name).as_posix()}' for name in INCLUDES)]
        objects = folder / 'objects'
        objects.mkdir()
        files = [path for name in SOURCES for path in sorted((source / name).glob('*.c'))]
        compiler = tool('gcc')

        def build(numbered: tuple[int, Path]) -> str:
            number, path = numbered
            out = objects / f'{number}-{path.stem}.o'
            run([compiler, '-std=c11', '-O1', '-w', *self.flags, '-c', str(path), '-o', str(out)])
            return out.as_posix()

        with concurrent.futures.ThreadPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
            built = list(pool.map(build, enumerate(files)))
        self.path = folder / 'libmbedtls_host.a'
        listed = folder / 'objects.txt'
        listed.write_text('\n'.join(built), encoding='utf-8')
        run([tool('ar'), 'rcs', str(self.path), f'@{listed.as_posix()}'])
        self.link = [str(self.path)] + (['-lws2_32', '-lbcrypt'] if os.name == 'nt' else [])
