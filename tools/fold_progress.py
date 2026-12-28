"""Move task records from docs/progress/ into docs/PROGRESS_LOG.md and delete the moved files.

Each record goes under its `## YYYY-MM-DD` heading (taken from the file name), newest
date first and, within a day, highest task number first, above the entries already there.
Relative links are rewritten for the log's folder, and links elsewhere that point to a
moved file are pointed at the log instead. Run it rarely, in a pull request of its own:
    python tools/fold_progress.py --older-than 14
    python tools/fold_progress.py --all
"""
from __future__ import annotations
import argparse
from datetime import date, timedelta
from pathlib import Path
import posixpath
import re
import subprocess
import sys
from urllib.parse import urlsplit

sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_repository_docs import PROGRESS, PROGRESS_DIR, headings, load_fragments  # noqa: E402

_INLINE = re.compile(r"(!?\[[^]\n]*\]\(\s*<?)([^)\s>]+)")
_REFERENCE = re.compile(r"^(\s{0,3}\[[^]\n]+\]:\s*<?)(\S+?)(?=>|\s|$)", re.MULTILINE)


def _rewrite(text: str, change) -> str:
    def replace(match):
        new = change(match[2])
        return match[1] + (match[2] if new is None else new)
    return _REFERENCE.sub(replace, _INLINE.sub(replace, text))


def _local(target: str):
    parsed = urlsplit(target)
    if parsed.scheme or parsed.netloc or target.startswith(("/", "\\")):
        return None
    return parsed


def move_links(text: str, source_dir: str, target_dir: str) -> str:
    """Rewrite relative links in text written in source_dir to work from target_dir."""
    def change(target):
        parsed = _local(target)
        if parsed is None or not parsed.path:
            return None
        resolved = posixpath.normpath(posixpath.join(source_dir, parsed.path))
        new = posixpath.relpath(resolved, target_dir)
        return new + (f"#{parsed.fragment}" if parsed.fragment else "")
    return _rewrite(text, change)


def retarget_links(text: str, document: str, moved: set[str]) -> str:
    """Point links in document that reach a moved record at the progress log."""
    folder = posixpath.dirname(document)
    log = posixpath.relpath(PROGRESS, folder)

    def change(target):
        parsed = _local(target)
        if parsed is None or not parsed.path:
            return None
        if posixpath.normpath(posixpath.join(folder, parsed.path)) not in moved:
            return None
        return log + (f"#{parsed.fragment}" if parsed.fragment else "")
    return _rewrite(text, change)


def _task_number(relative: str) -> tuple[int, str]:
    task = re.match(r"\d{4}-\d{2}-\d{2}-OT-(\d+)([A-Za-z]*)", relative.rsplit("/", 1)[1])
    return int(task[1]), task[2]


def fold(root: Path, cutoff: date | None) -> list[str]:
    """Fold records dated before cutoff (all when None). Returns the moved paths."""
    fragments, problems = load_fragments(root)
    if problems:
        raise SystemExit("\n".join(problems))
    chosen = [item for item in fragments if cutoff is None or item[1] < cutoff]
    if not chosen:
        return []
    log_path = root / PROGRESS
    lines = log_path.read_text(encoding="utf-8-sig").splitlines()
    by_day: dict[date, list[str]] = {}
    for relative, day, text in sorted(chosen, key=lambda item: _task_number(item[0]), reverse=True):
        entry = move_links(text, PROGRESS_DIR, posixpath.dirname(PROGRESS)).strip("\n")
        by_day.setdefault(day, []).append(entry)
    for day in sorted(by_day):  # oldest first, so each insert keeps newest-first order
        block = "\n\n".join(by_day[day]).splitlines() + [""]
        days = [(number, level, title) for number, level, title in headings("\n".join(lines)) if level == 2]
        existing = next((number for number, _, title in days if title == day.isoformat()), None)
        if existing is not None:
            at = existing  # just below the date heading and its blank line
            while at < len(lines) and not lines[at].strip():
                at += 1
            lines[at:at] = block
            continue
        later = next((number for number, _, title in days
                      if re.fullmatch(r"\d{4}-\d{2}-\d{2}", title) and date.fromisoformat(title) < day), None)
        section = [f"## {day.isoformat()}", ""] + block
        if later is None:
            if lines and lines[-1].strip():
                lines.append("")
            lines.extend(section[:-1])
        else:
            lines[later - 1:later - 1] = section
    log_path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    moved = {relative for relative, _, _ in chosen}
    for document in _markdown_files(root):
        if document in moved:  # deleted below; the log and the records that stay may link to it
            continue
        path = root / document
        try:
            text = path.read_text(encoding="utf-8")
        except (OSError, UnicodeError):
            continue
        if not any(name.rsplit("/", 1)[1] in text for name in moved):
            continue
        new = retarget_links(text, document, moved)
        if new != text:
            path.write_text(new, encoding="utf-8", newline="\n")
    for relative in moved:
        (root / relative).unlink()
    return sorted(moved)


def _markdown_files(root: Path) -> list[str]:
    try:
        listed = subprocess.run(["git", "ls-files", "*.md"], cwd=root, check=True,
                                capture_output=True, text=True).stdout.splitlines()
        if listed:
            return listed
    except (OSError, subprocess.CalledProcessError):
        pass
    return [path.relative_to(root).as_posix() for path in root.rglob("*.md") if ".git" not in path.parts]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--older-than", type=int, metavar="DAYS", help="fold records dated more than DAYS days ago")
    group.add_argument("--all", action="store_true", help="fold every record")
    parser.add_argument("--today", type=date.fromisoformat, default=date.today(), help=argparse.SUPPRESS)
    args = parser.parse_args()
    cutoff = None if args.all else args.today - timedelta(days=args.older_than)
    moved = fold(args.root.resolve(), cutoff)
    print(f"Folded {len(moved)} progress record(s) into {PROGRESS}.")
    for relative in moved:
        print(f"  {relative}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
