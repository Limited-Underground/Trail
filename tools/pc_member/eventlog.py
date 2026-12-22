"""Timestamped JSON-lines log of every command and event (D-370 tool rule 6).

Never logged: keys, bond material, claim correlations, invite codes, chat codes, passkeys, positions. Callers pass
only the fields below; `redact()` is a last guard that drops any field whose name says it is secret.
"""
from __future__ import annotations

import datetime as _dt
import json
import os
import threading
from pathlib import Path
from typing import Any, Optional

DEFAULT_DIR = Path(os.environ.get('MESHTRAIL_PC_MEMBER_LOG_DIR', r'D:\LimitedUnderground\Build\pc-member'))
_SECRET_WORDS = ('key', 'pin', 'passkey', 'code', 'invite', 'correlation', 'secret', 'token', 'salt', 'probe',
                 'latitude', 'longitude', 'position', 'peer', 'scope', 'digest', 'admin', 'attempt', 'value')
_ALLOWED = {'device_id', 'peer_device_id', 'kind', 'exchange', 'operation', 'status', 'state'}


def redact(fields: dict) -> dict:
    out = {}
    for name, value in fields.items():
        lowered = name.lower()
        if lowered not in _ALLOWED and any(word in lowered for word in _SECRET_WORDS):
            out[name] = '[redacted]'
        elif isinstance(value, (bytes, bytearray)):
            out[name] = f'[{len(value)} bytes]'
        elif isinstance(value, (str, int, float, bool)) or value is None:
            out[name] = value
        elif isinstance(value, (list, tuple)):
            out[name] = [v if isinstance(v, (str, int, float, bool)) or v is None else repr(v) for v in value]
        else:
            out[name] = repr(value)
    return out


class EventLog:
    def __init__(self, label: str, directory: Optional[Path] = None, echo: bool = False):
        directory = Path(directory) if directory is not None else DEFAULT_DIR
        directory.mkdir(parents=True, exist_ok=True)
        stamp = _dt.datetime.now().strftime('%Y%m%d-%H%M%S')
        safe = ''.join(c for c in label if c.isalnum() or c in '-_') or 'board'
        self.path = directory / f'{safe}-{stamp}.jsonl'
        self._lock = threading.Lock()
        self._echo = echo

    def write(self, event: str, **fields: Any) -> None:
        record = {'ts': _dt.datetime.now(_dt.timezone.utc).isoformat(timespec='milliseconds'), 'event': event}
        record.update(redact(fields))
        line = json.dumps(record, ensure_ascii=False)
        with self._lock, open(self.path, 'a', encoding='utf-8', newline='\n') as handle:
            handle.write(line + '\n')
        if self._echo:
            print(line, flush=True)


class MemoryLog:
    """The same interface, kept in memory (host tests)."""

    def __init__(self):
        self.records: list[dict] = []

    def write(self, event: str, **fields: Any) -> None:
        record = {'event': event}
        record.update(redact(fields))
        self.records.append(record)

    def events(self) -> list[str]:
        return [r['event'] for r in self.records]
