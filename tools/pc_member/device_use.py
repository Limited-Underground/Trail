"""The workspace device register (D-380): before connecting, ask Device-Use.ps1 whether someone else holds the
board, and warn. A warning only: the tool never blocks on it, and a clone without the register skips it."""
from __future__ import annotations

import asyncio
import os
import shutil
import subprocess
from pathlib import Path
from typing import Optional

DEFAULT_SCRIPT = Path(r'C:\Projects\LimitedUnderground\Portfolio\tools\Device-Use.ps1')
CHECK_TIMEOUT_S = 20.0


def script_path() -> Optional[Path]:
    path = Path(os.environ.get('LU_DEVICE_USE', DEFAULT_SCRIPT))
    return path if path.is_file() else None


def _run_check(script: Path, device: str) -> Optional[str]:
    shell = shutil.which('pwsh') or shutil.which('powershell')
    if shell is None:
        return None
    try:
        done = subprocess.run([shell, '-NoProfile', '-NonInteractive', '-File', str(script), '-Check', device],
                              capture_output=True, text=True, encoding='utf-8', errors='replace',
                              timeout=CHECK_TIMEOUT_S)
    except (OSError, subprocess.TimeoutExpired):
        return None
    return done.stdout.strip()


def holder_text(output: Optional[str], me: Optional[str] = None) -> Optional[str]:
    """The register's line when someone other than `me` holds the device; None when it is free, unknown to the
    register, held by `me`, or the check could not run."""
    line = (output or '').strip().splitlines()[0] if (output or '').strip() else ''
    if not line.startswith('IN USE by '):
        return None
    if me and line[len('IN USE by '):].startswith(f'{me} for '):
        return None
    return line


async def check(device: str, me: Optional[str] = None, runner=None) -> Optional[str]:
    """A warning to show, or None. `runner(script, device)` returns the script's output (host tests)."""
    script = script_path()
    if script is None:
        return None
    output = await asyncio.to_thread(runner or _run_check, script, device)
    text = holder_text(output, me)
    if text is None:
        return None
    return f'{device} is in use by {text[len("IN USE by "):]} (D-380 device register)'
