"""Saved boards: label -> BLE address, kept outside the repository with the logs.

A BLE address is not secret, but it is this bench's data, so it stays in D:\\LimitedUnderground\\Build\\pc-member.
"""
from __future__ import annotations

import asyncio

import json
import re
import sys
from pathlib import Path
from typing import Optional

from .eventlog import DEFAULT_DIR, EventLog
from .session import MemberSession

_ADDRESS = re.compile(r'^[0-9A-Fa-f]{2}(:[0-9A-Fa-f]{2}){5}$')
_LABEL = re.compile(r'^[A-Za-z0-9_-]{1,32}$')

NOT_PAIRED = ('Windows has no pairing with this board any more. Pair it again (Device, Pair a new board). A board that '
              'still has an owner shows no setup code: it needs a factory reset first')


class BoardBook:
    def __init__(self, path: Optional[Path] = None):
        self.path = Path(path) if path is not None else DEFAULT_DIR / 'boards.json'

    def load(self) -> dict[str, str]:
        if not self.path.exists():
            return {}
        data = json.loads(self.path.read_text(encoding='utf-8'))
        return {k: v for k, v in data.items() if _LABEL.match(k) and _ADDRESS.match(v)}

    def save(self, label: str, address: str) -> None:
        if not _LABEL.match(label):
            raise ValueError('label: 1-32 letters, digits, - or _')
        if not _ADDRESS.match(address):
            raise ValueError('address must look like XX:XX:XX:XX:XX:XX')
        boards = self.load()
        boards[label] = address.upper()
        self.path.parent.mkdir(parents=True, exist_ok=True)
        self.path.write_text(json.dumps(boards, indent=2, sort_keys=True) + '\n', encoding='utf-8')

    def forget(self, label: str) -> bool:
        boards = self.load()
        if boards.pop(label, None) is None:
            return False
        self.path.write_text(json.dumps(boards, indent=2, sort_keys=True) + '\n', encoding='utf-8')
        return True

    def address(self, label_or_address: str) -> str:
        if _ADDRESS.match(label_or_address):
            return label_or_address.upper()
        boards = self.load()
        if label_or_address not in boards:
            raise KeyError(f'no saved board "{label_or_address}"; run `pair` first or give the address')
        return boards[label_or_address]


async def open_board(label_or_address: str, log=None, echo: bool = False, auto_reconnect: bool = True,
                     book: Optional[BoardBook] = None, device: Optional[str] = None, me: Optional[str] = None,
                     warn=None) -> MemberSession:
    """Connect to a bonded board and run the app's claim and negotiation. The caller closes the session.

    First the D-380 device register is checked for `device` (default: the label): if someone else holds the
    board, `warn` gets one line (default: printed to stderr). It never blocks the connect."""
    from . import device_use
    from .transport import BleLink, link_state
    address = (book or BoardBook()).address(label_or_address)
    log = log or EventLog(label_or_address.replace(':', ''), echo=echo)
    warning = await device_use.check(device or label_or_address, me)
    if warning:
        log.write('device_in_use', device=device or label_or_address)
        (warn or (lambda text: print(f'warning: {text}', file=sys.stderr)))(warning)
    windows = await link_state(address)
    log.write('windows_link', **windows)
    if windows.get('windows_paired') is False:
        from .transport import PairingLost
        raise PairingLost(NOT_PAIRED)
    session = MemberSession(lambda on_frame, on_disconnect: BleLink(address, on_frame, on_disconnect), log,
                            auto_reconnect=auto_reconnect)
    await connect_with_retry(session, log)
    return session


CONNECT_RETRY_DELAYS_S = (3.0, 6.0)


async def connect_with_retry(session, log, delays=None) -> None:
    """The first connect, tried again after 3 and 6 seconds if the link fails before the claim. A refused claim
    or a version mismatch is not tried again."""
    from .session import ClaimDenied, SessionError
    from .transport import PairingLost, TransportError
    delays = CONNECT_RETRY_DELAYS_S if delays is None else delays
    for attempt in range(len(delays) + 1):
        try:
            await session.connect()
            return
        except (ClaimDenied, PairingLost):
            raise
        except (TransportError, SessionError, asyncio.TimeoutError) as error:
            if attempt == len(delays):
                raise
            log.write('connect_retry', try_number=attempt + 1, wait_s=delays[attempt], error=type(error).__name__)
            await asyncio.sleep(delays[attempt])
