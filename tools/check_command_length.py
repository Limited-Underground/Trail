#!/usr/bin/env python3
"""Stop a firmware build before a compile command gets too long for Windows (I-536).

Windows starts no program with a command line over 32,767 characters. Two
commands count per source file: the one Ninja starts, and the one the GCC driver
starts for the compiler itself. The driver hands over the include folders in a
file, so they do not count in the second.

    check_command_length.py --ninja <ninja> --build <build folder> [--stamp <file>]
"""

from __future__ import annotations

import argparse
import json
from pathlib import Path
import re
import subprocess
import sys

WINDOWS_LIMIT = 32_767
LIMIT = 30_000  # the difference is for the few paths the GCC driver adds
INCLUDE = re.compile(r'(?:^|\s)-I\s*(?:"[^"]*"|\S+)')


def lengths(started: list[dict], expanded: list[dict]) -> list[tuple[int, str, str]]:
    """(length, which command, source file), longest first, of every compile command."""
    found = [(len(entry["command"]), "Ninja's command", entry["file"]) for entry in started]
    found += [(len(INCLUDE.sub("", entry["command"])), "the compiler's own command", entry["file"])
              for entry in expanded if re.search(r"\s-c\s", entry["command"])]
    return sorted(found, reverse=True)


def problem(found: list[tuple[int, str, str]], limit: int = LIMIT) -> str | None:
    long = [entry for entry in found if entry[0] > limit]
    if not long:
        return None
    length, which, source = long[0]
    return (f"Command too long for Windows: {which} for {source} has {length:,} characters. This build allows "
            f"{limit:,}; Windows starts nothing over {WINDOWS_LIMIT:,}. {len(long)} command(s) are over. "
            "Use a shorter checkout folder, or fewer components and compiler options (I-536).")


def database(ninja: str, build: Path, *options: str) -> list[dict]:
    done = subprocess.run([ninja, "-C", str(build), "-t", "compdb", *options], check=True, capture_output=True)
    text = done.stdout.decode("utf-8", errors="replace")
    return json.loads(text[text.index("["):])


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--ninja", required=True)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--stamp", type=Path)
    args = parser.parse_args()
    found = lengths(database(args.ninja, args.build), database(args.ninja, args.build, "-x"))
    if not found:
        print("No commands found in this build folder", file=sys.stderr)
        return 1
    failure = problem(found)
    if failure:
        print(failure, file=sys.stderr)
        return 1
    print(f"Longest command: {found[0][0]:,} of {LIMIT:,} characters ({found[0][1]}, {Path(found[0][2]).name})")
    if args.stamp:
        args.stamp.write_text("ok\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
