"""This tool's version, from versions.json at the top of the repository: the only place it is set."""
from __future__ import annotations

import json
from pathlib import Path


def version() -> str:
    try:
        return json.loads((Path(__file__).resolve().parents[2] / 'versions.json').read_text('utf-8'))['pc_tool']
    except (OSError, ValueError, KeyError):  # a copy outside the repository still works
        return 'unknown'
