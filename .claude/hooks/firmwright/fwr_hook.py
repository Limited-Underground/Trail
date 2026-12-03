"""Firmwright phase 2: Claude Code hooks that capture and enforce firmware records.

One entry point for every hook event, called from .claude/settings.json as
``python fwr_hook.py <event>`` with the hook's JSON on stdin:

  session-start      record the journal baseline and the device files' Git state
  pre-tool           flash gate (Bash/PowerShell) and go-ahead folder guard (edits)
  post-tool          build/flash evidence log; device file edits
  post-tool-failure  the same for commands that failed
  stop               no stop until each touched device's JOURNAL.md has a new W-nnn entry
  pre-compact        save notes and a transcript copy before compaction
  session-end        archive the full transcript of a session that touched a device

Every handler fails open with a warning if this script itself goes wrong,
except the flash gate, which fails closed (a crash refuses anything that looks
like a device command, and settings.json sets onFailure: block).

Standard library only, so Python starts fast. See docs/firmwright/README.md,
section "Capture and enforcement".
"""
from __future__ import annotations

import datetime as _dt
import fnmatch
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

HOOK_DIR = Path(__file__).resolve().parent
DEFAULT_REPO = HOOK_DIR.parents[1]
JOURNAL_REQUIRED_FIELDS = ("date", "stage", "author", "hardware", "go-ahead", "commits")
GO_AHEAD_REQUIRED_FIELDS = ("device", "session", "owner-words", "recorded", "expires")
GO_AHEAD_HELPER = "New-GoAhead"

# --------------------------------------------------------------------------
# Command classification
# --------------------------------------------------------------------------

# The flash gate guards against accidents: a device command run without the
# owner's go-ahead by mistake. It is not a security boundary against a command
# deliberately disguised to get past it.
#
# Classification works in three steps:
#  1. prepare(): heredoc and here-string bodies are removed; quoted strings are
#     masked; message commands (git, gh, echo, Write-Host...) lose their
#     arguments, so a commit message or PR body is never a command.
#  2. Tool rules: a known tool counts only where a command starts (beginning,
#     after a separator, after `-c "`, `-Command`, `-File`, `--`, `&`,
#     Start-Process or a prefix such as `env`, `FOO=1`, `timeout 60`).
#  3. Backstop: a flash verb anywhere outside quotes (write_flash, erase_flash,
#     a dfu transfer, an upload target, a .uf2 with a copy, a 1200-baud touch)
#     is a flash even if the tool is not recognised.
_START = (
    r"(?:^|[;&|(){}\n]|\b(?:then|do|else)\s|\s-c\s+[\"']|\s-Command\s+[\"']?|\s-File\s+|\s--\s+"
    r"|\bcmd(?:\.exe)?[\"']?\s+(?:/[A-Za-z]\S*\s+)*/[cCkK]\s+[\"']?"
    r"|Start-Process\s+(?:-FilePath\s+)?)"
    r"\s*(?:&\s*)?\(?\s*"
    r"(?:(?:sudo|call|exec|time|nohup|command|env(?:\s+-\S+)*"
    r"|timeout(?:\s+(?:-s|--signal|-k|--kill-after)(?:\s+|=)\S+|\s+-\S+)*\s+\S+|xargs(?:\s+-\S+(?:\s+\S+)?)*"
    r"|uv\s+run|pipx\s+run|\$env:[A-Za-z_]\w*\s*=\s*\S+\s*;|[A-Za-z_]\w*=\S*)\s+)*[\"']?"
)
# A path before the tool name: no spaces, or a drive path that may contain spaces (quoted Program Files).
_PATH = r"(?:[A-Za-z]:[\\/][^\"'\n;&|]*[\\/]|[^\s\"';&|(){}]*[\\/])?"
_PY = (r"(?:(?:python[\d.]*|py)(?:\.exe)?[\"']?\s+(?:-[XW]\s+\S+\s+|-(?!m\s)[\w.]+\s+)*"
       r"(?:-m\s+)?[\"']?)?")
_END = r"(?:\.exe|\.py|\.cmd|\.bat|\.ps1)?[\"']?(?=\s|$|[;&|)}])(?P<rest>[^\n;&|]*)"


def _tool(name: str) -> re.Pattern:
    return re.compile(_START + _PATH + _PY + _PATH + "(?:" + name + ")" + _END, re.IGNORECASE)


RX_PIO = _tool(r"pio|platformio")
RX_IDF = _tool(r"idf\.py|idf")
RX_ESPTOOL = _tool(r"esptool")
RX_ESPEFUSE = _tool(r"espefuse")
RX_NRFUTIL = _tool(r"nrfutil")
RX_ADA_NRFUTIL = _tool(r"adafruit-nrfutil|nordicsemi")
RX_NRFJPROG = _tool(r"nrfjprog")
RX_UF2CONV = _tool(r"uf2conv")
RX_BUILD_PS1 = _tool(r"Build-[A-Za-z0-9-]+")
RX_ARDUINO = _tool(r"arduino-cli")
RX_PICOTOOL = _tool(r"picotool")
COPY_VERBS = r"cp|copy|xcopy|robocopy|mv|move|Copy-Item|Move-Item|cpi|mi|rsync|install|dd"
# 1200-baud touch: the usual way to put an nRF52/SAMD/ESP32-S3 USB board into its bootloader.
RX_TOUCH_1200 = re.compile(
    r"(?:\bmode\s+COM\d+:?[^\n;&|]*baud=1200\b|\bstty\b[^\n;&|]*\b1200\b"
    r"|\.BaudRate\s*=\s*1200\b|--touch\s+1200\b|SerialPort\b[^\n;]*\b1200\b)",
    re.IGNORECASE,
)
# Backstop, matched against the prepared command with quoted strings masked.
RX_BACKSTOP = re.compile(
    r"\b(?:write[_-]flash|erase[_-]flash|erase[_-]region|write[_-]mem|burn[_-]efuse|burn[_-]key"
    r"|bootloader-flash|app-flash|dfu-flash|dfu-util)\b"
    r"|\bdfu\s+(?:serial|usb-serial|usb_serial|ble|program|flash|zip|thread)\b"
    r"|(?:-t|--target)(?:\s+|=)?upload\w*\b"
    r"|\b(?:" + COPY_VERBS + r")\b[^\n;|]*\.uf2\b|\.uf2\b[^\n;|]*\b(?:" + COPY_VERBS + r")\b",
    re.IGNORECASE,
)
# Rough net used only when this script crashes inside the flash gate (fail closed).
RX_FAILSAFE = re.compile(
    r"esptool|espefuse|nrfutil|nordicsemi|nrfjprog|uf2|upload|write_flash|write-flash|\bflash\b|bootloader|\bdfu\b|1200",
    re.IGNORECASE,
)

ESPTOOL_OFFLINE_BUILD = re.compile(r"(?:^|\s)(?:merge[_-]bin|elf2image|make[_-]image)\b", re.I)
ESPTOOL_OFFLINE_NONE = re.compile(r"(?:^|\s)(?:image[_-]info|version|-h|--help)(?:\s|$)", re.I)
PIO_FLASH_TARGET = re.compile(
    r"(?:-t|--target)(?:\s+|=)?(?:upload\w*|program\w*|fuses|bootloader|erase\w*)\b", re.I)
IDF_FLASH = re.compile(
    r"(?:^|\s)(?:[a-z-]*flash|erase[\w-]*|efuse-[\w-]*|secure-[\w-]*|read-otadata|dfu-flash)(?:\s|$)", re.I)
IDF_BUILD = re.compile(
    r"(?:^|\s)(?:build|all|app|bootloader|partition-table|size[\w-]*|reconfigure|set-target"
    r"|fullclean|clean|uf2[\w-]*|dfu|merge-bin)(?:\s|$)", re.I)
NRFUTIL_BUILD = re.compile(r"(?:^|\s)(?:pkg|settings)\s+(?:generate|display)\b", re.I)
NRFUTIL_FLASH = re.compile(r"(?:^|\s)(?:dfu|device|program|recover|erase|reset|nrf5sdk-tools\s+dfu)\b", re.I)
HELP_ONLY = re.compile(r"^\s*(?:-h|--help|--version|-v|version)?\s*$", re.I)

# Commands whose arguments are text, never a command to run.
MESSAGE_COMMANDS = {
    "git", "gh", "echo", "printf", "write-host", "write-output", "write-verbose", "write-warning",
    "write-information", "write-error", "out-host", "set-content", "add-content", "out-file", "tee",
    "tee-object", "rg", "grep", "select-string", "findstr", "sls",
}
# Read-only commands: the backstop is not applied to their arguments either.
_QUOTED = re.compile(r"\"(?:[^\"\\`]|\\.|`.)*\"|'[^']*'")
_HEREDOC = re.compile(r"<<-?\s*([\"']?)([A-Za-z_]\w*)\1([^\n]*)\n(.*?)^\s*\2[ \t]*$\n?", re.MULTILINE | re.DOTALL)
_HERESTRING = re.compile(r"@([\"'])[ \t]*\n(.*?)\n\1@", re.DOTALL)
_SEGMENT_SPLIT = re.compile(r"(\n|;|&&|\|\||\|)")
_LEAD = re.compile(r"^\s*(?:[({]\s*)*(?:&\s*)?(?:(?:[A-Za-z_]\w*=\S*|env|nohup|sudo)\s+)*[\"']?([^\s\"'(){}]+)")
# A heredoc or here-string body is text (and dropped) only when it feeds one of these;
# fed to anything else (bash, sh, python, pwsh -Command, Invoke-Expression, node, ssh...)
# the body is kept and checked as commands.
_TEXT_SINKS = {"git", "gh", "cat", "tee", "tee-object", "echo", "printf", "set-content", "add-content",
               "out-file", "write-host", "write-output", "new-item"}
_PIPE_TO_INTERPRETER = re.compile(
    r"\|\s*(?:&\s*)?(?:[^\s|;]*[\\/])?(?:bash|sh|zsh|dash|python[\d.]*|py|pwsh|powershell|cmd|node|perl|ruby"
    r"|iex|Invoke-Expression|xargs)\b", re.IGNORECASE)


def _lead_word(segment: str) -> str:
    m = _LEAD.match(segment)
    if not m:
        return ""
    word = re.split(r"[\\/]", m.group(1))[-1].lower()
    return re.sub(r"\.(exe|cmd|bat)$", "", word)


def _segment_before(text: str, pos: int) -> str:
    """The command segment that ends at pos (back to the last separator, `$(` or `(`)."""
    head = text[:pos]
    cut = max(head.rfind(c) for c in ("\n", ";", "|", "&&", "$(", "("))
    return head[cut + 1:] if cut >= 0 else head


def expand_bodies(command: str) -> str:
    """Drop heredoc and here-string bodies that are only text; inline the others as command lines."""
    def heredoc(m: re.Match) -> str:
        before = _segment_before(m.string, m.start())
        word = _lead_word(before.lstrip("$( "))
        if word in _TEXT_SINKS and not _PIPE_TO_INTERPRETER.search(m.group(3)):
            return "<<heredoc" + m.group(3) + "\n"
        return m.group(3) + "\n" + m.group(4) + "\n"

    def herestring(m: re.Match) -> str:
        before = _segment_before(m.string, m.start())
        after = m.string[m.end():m.end() + 80].split("\n", 1)[0]
        word = _lead_word(before)
        assignment = re.match(r"^\s*\$[\w:]+\s*=\s*$", before) is not None
        if (word in _TEXT_SINKS or assignment) and not _PIPE_TO_INTERPRETER.search(after):
            return "@''@"
        return "\n" + m.group(2) + "\n"

    return _HERESTRING.sub(herestring, _HEREDOC.sub(heredoc, command))


def prepare(command: str) -> tuple[str, str]:
    """(text for the tool rules, text for the backstop).

    Heredoc and here-string bodies that are only text go, the others become
    command lines; message commands keep only their name; for the backstop
    every quoted string is also masked.
    """
    text = expand_bodies(command)
    quotes: list[str] = []

    def keep(m: re.Match) -> str:
        quotes.append(m.group(0))
        return f"\x00{len(quotes) - 1}\x00"

    masked = _QUOTED.sub(keep, text)
    parts = _SEGMENT_SPLIT.split(masked)
    for i in range(0, len(parts), 2):
        m = _LEAD.match(parts[i])
        if m:
            word = re.split(r"[\\/]", m.group(1))[-1].lower()
            word = re.sub(r"\.(exe|cmd|bat)$", "", word)
            if word in MESSAGE_COMMANDS:
                parts[i] = " " + word
    masked = "".join(parts)
    restored = re.sub("\x00(\\d+)\x00", lambda m: quotes[int(m.group(1))], masked)
    backstop = re.sub("\x00\\d+\x00", "''", masked)
    return restored, backstop


def classify(command: str, cfg: dict | None = None) -> str | None:
    """Return 'flash', 'build' or None for a shell command line.

    'flash' means anything that writes to or resets a device or enters its
    bootloader. A command that contains both a build and a flash is a flash.
    """
    if not command:
        return None
    command, unquoted = prepare(command)
    kinds: set[str] = set()

    for m in RX_PIO.finditer(command):
        rest = m.group("rest")
        if PIO_FLASH_TARGET.search(rest):
            kinds.add("flash")
        elif re.match(r"\s*run\b", rest, re.I):
            kinds.add("build")
    for m in RX_IDF.finditer(command):
        rest = m.group("rest")
        if IDF_FLASH.search(rest):
            kinds.add("flash")
        elif IDF_BUILD.search(rest):
            kinds.add("build")
    for m in RX_ESPTOOL.finditer(command):
        rest = m.group("rest")
        if ESPTOOL_OFFLINE_BUILD.search(rest):
            kinds.add("build")
        elif not ESPTOOL_OFFLINE_NONE.search(rest):
            kinds.add("flash")
    for m in RX_ESPEFUSE.finditer(command):
        if not HELP_ONLY.match(m.group("rest")):
            kinds.add("flash")
    for m in RX_ADA_NRFUTIL.finditer(command):
        rest = m.group("rest")
        if re.search(r"\bgenpkg\b", rest, re.I):
            kinds.add("build")
        elif re.search(r"\bdfu\b|--touch", rest, re.I):
            kinds.add("flash")
    for m in RX_NRFUTIL.finditer(command):
        if re.search(r"adafruit-nrfutil\W*$", m.group(0)[: m.start("rest") - m.start()], re.I):
            continue
        rest = m.group("rest")
        if NRFUTIL_BUILD.search(rest):
            kinds.add("build")
        elif NRFUTIL_FLASH.search(rest):
            kinds.add("flash")
    for m in RX_NRFJPROG.finditer(command):
        if not HELP_ONLY.match(m.group("rest")):
            kinds.add("flash")
    for m in RX_UF2CONV.finditer(command):
        rest = m.group("rest")
        if re.search(r"(?:^|\s)(?:-c|--convert)\b", rest):
            kinds.add("build")
        elif not HELP_ONLY.match(rest) and not re.search(r"(?:^|\s)(?:-l|--list|-i|--info)\b", rest):
            kinds.add("flash")
    if RX_TOUCH_1200.search(command):
        kinds.add("flash")
    for _ in RX_BUILD_PS1.finditer(command):
        kinds.add("build")
    for m in RX_ARDUINO.finditer(command):
        rest = m.group("rest")
        if re.search(r"(?:^|\s)(?:upload|burn-bootloader)\b|(?:^|\s)(?:-u|--upload)\b", rest, re.I):
            kinds.add("flash")
        elif re.search(r"(?:^|\s)compile\b", rest, re.I):
            kinds.add("build")
    for m in RX_PICOTOOL.finditer(command):
        rest = m.group("rest")
        if not HELP_ONLY.match(rest) and not re.match(r"\s*(?:help|version|uf2\s+info|coprodis)\b", rest, re.I):
            kinds.add("flash")
    if RX_BACKSTOP.search(unquoted):
        kinds.add("flash")

    cfg = cfg or {}
    for pattern in cfg.get("extra_flash_patterns", []):
        if re.search(pattern, command, re.IGNORECASE):
            kinds.add("flash")
    for pattern in cfg.get("extra_build_patterns", []):
        if re.search(pattern, command, re.IGNORECASE):
            kinds.add("build")

    if "flash" in kinds:
        return "flash"
    if "build" in kinds:
        return "build"
    return None


def device_for_command(command: str, cfg: dict) -> str:
    for device in cfg["devices"]:
        for hint in device.get("hints", []):
            if re.search(hint, command, re.IGNORECASE):
                return device["id"]
    return "unassigned"


_SECRET_NAME = r"[A-Za-z_][A-Za-z0-9_]*(?:PASS|TOKEN|SECRET|KEY|AUTH|PWD|CREDENTIAL|PSK)[A-Za-z0-9_]*"
_REDACTIONS = (
    # --password x, --token=x, --api-key x
    re.compile(r"(?i)(--?(?:password|passwd|pwd|token|secret|api[-_]?key|auth|psk|channel-psk|key)(?:\s+|=))(\"[^\"]*\"|'[^']*'|\S+)"),
    # NAME=value, $env:NAME = 'value', export NAME=value, set NAME=value, -DNAME=value
    re.compile(r"(?i)((?:\$env:|-D)?" + _SECRET_NAME + r"\s*=\s*)(\"[^\"]*\"|'[^']*'|[^\s;&|]+)"),
    # Authorization: Bearer x, Bearer x, Basic x
    re.compile(r"(?i)(\b(?:Bearer|Basic|token)\s+)([A-Za-z0-9._~+/=-]{8,})"),
    re.compile(r"(?i)(Authorization:\s*)([^\"'\n]+)"),
)


def redact(command: str) -> str:
    for pattern in _REDACTIONS:
        command = pattern.sub(lambda m: m.group(1) + "<redacted>", command)
    return command


# --------------------------------------------------------------------------
# Configuration and paths
# --------------------------------------------------------------------------


def load_config() -> dict:
    path = Path(os.environ.get("FIRMWRIGHT_CONFIG") or HOOK_DIR / "config.json")
    with open(path, encoding="utf-8") as handle:
        cfg = json.load(handle)
    root = os.environ.get("FIRMWRIGHT_STATE_ROOT") or cfg["state_root"]
    cfg["state_root"] = root
    for key in ("evidence_dir", "go_ahead_dir", "sessions_dir", "state_dir"):
        cfg[key] = str(cfg[key]).replace("{state_root}", root)
    cfg.setdefault("devices", [])
    return cfg


def default_repo() -> Path:
    env = os.environ.get("CLAUDE_PROJECT_DIR")
    return Path(env) if env else DEFAULT_REPO


def now() -> _dt.datetime:
    return _dt.datetime.now().astimezone()


def norm(path: str | Path) -> str:
    return os.path.normcase(os.path.normpath(str(path))).replace("\\", "/")


def real(path: str | Path, base: str | Path | None = None) -> Path:
    """Absolute, normalised, symlinks resolved; a relative path is taken from base."""
    p = Path(os.path.expandvars(os.path.expanduser(str(path))))
    if not p.is_absolute():
        p = Path(base or os.getcwd()) / p
    return Path(os.path.realpath(p))


def is_under(path: str | Path, folder: str | Path) -> bool:
    a, b = norm(path), norm(folder).rstrip("/")
    return a == b or a.startswith(b + "/")


def find_repo(start: str | Path | None) -> Path | None:
    """The Git checkout or worktree holding start, if it holds Firmwright records (a Trail checkout)."""
    if not start:
        return None
    try:
        p = real(start)
    except (OSError, ValueError):
        return None
    if not p.is_dir():
        p = p.parent
    for candidate in (p, *p.parents):
        if (candidate / ".git").exists():
            return candidate if (candidate / "docs" / "firmwright").is_dir() else None
    return None


_CD = re.compile(
    r"(?:^|[;&|\n(]|&&)\s*(?:cd|chdir|pushd|Set-Location|sl|Push-Location)(?:\s+-(?:Path|LiteralPath))?\s+"
    r"(\"[^\"]+\"|'[^']+'|[^\s;&|)]+)", re.IGNORECASE)
_DIR_ARG = re.compile(r"(?:^|\s)(?:-C|-d|--project-dir|--cwd|-WorkingDirectory)(?:\s+|=)(\"[^\"]+\"|'[^']+'|[^\s;&|)]+)")
_ABS_PATH = re.compile(r"(?<![\w/\\])([A-Za-z]:[\\/][^\s\"';&|)]+|/[a-z]/[^\s\"';&|)]+)")


def repo_for_command(command: str, cwd: str | None) -> Path | None:
    base = cwd or str(default_repo())
    candidates = []
    for rx in (_CD, _DIR_ARG, _ABS_PATH):
        for m in rx.finditer(command or ""):
            value = m.group(1).strip("\"'")
            if re.match(r"^/[a-z]/", value):  # Git Bash /d/... form
                value = value[1] + ":" + value[2:]
            candidates.append(value)
    candidates += [base, str(default_repo())]
    for value in candidates:
        repo = find_repo(real(value, base)) if value else None
        if repo:
            return repo
    return None


def rel_to_repo(path: str | Path, repo: Path) -> str | None:
    a, b = norm(path), norm(repo).rstrip("/")
    if not a.startswith(b + "/"):
        return None
    return str(real(path)).replace("\\", "/")[len(str(real(repo)).rstrip("\\/")) + 1:]


def device_for_path(rel: str, cfg: dict) -> str | None:
    """The device whose target or record files contain rel. The journal itself does not count."""
    for device in cfg["devices"]:
        if device.get("journal") and rel.lower() == device["journal"].lower():
            continue
        for pattern in device.get("paths", []):
            if fnmatch.fnmatch(rel.lower(), pattern.lower()) or fnmatch.fnmatch(rel.lower(), pattern.lower() + "/*"):
                return device["id"]
    return None


def device_cfg(cfg: dict, device_id: str) -> dict | None:
    return next((d for d in cfg["devices"] if d["id"] == device_id), None)

# --------------------------------------------------------------------------
# Per-session event file (append-only JSON lines, outside Git)
# --------------------------------------------------------------------------


def _safe(name: str) -> str:
    return re.sub(r"[^A-Za-z0-9._-]", "_", name or "unknown")


def events_path(cfg: dict, session: str) -> Path:
    return Path(cfg["state_dir"]) / f"{_safe(session)}.jsonl"


def append_jsonl(path: Path, record: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "a", encoding="utf-8") as handle:
        handle.write(json.dumps(record, ensure_ascii=False) + "\n")


def read_events(cfg: dict, session: str) -> list[dict]:
    path = events_path(cfg, session)
    if not path.exists():
        return []
    events = []
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            line = line.strip()
            if line:
                try:
                    events.append(json.loads(line))
                except ValueError:
                    pass
    return events


def record_event(cfg: dict, session: str, **fields) -> None:
    append_jsonl(events_path(cfg, session), {"time": now().isoformat(timespec="seconds"), **fields})

# --------------------------------------------------------------------------
# Journal and Git helpers
# --------------------------------------------------------------------------

_W_HEADING = re.compile(r"^## (W-(\d{3,}))\b.*$", re.MULTILINE)


def journal_entries(text: str) -> list[tuple[int, str]]:
    """(number, entry text) for each W-nnn entry, outside fenced code."""
    cleaned = re.sub(r"^```.*?^```", "", text, flags=re.MULTILINE | re.DOTALL)
    heads = list(_W_HEADING.finditer(cleaned))
    entries = []
    for i, m in enumerate(heads):
        end = heads[i + 1].start() if i + 1 < len(heads) else len(cleaned)
        entries.append((int(m.group(2)), cleaned[m.start():end]))
    return entries


def journal_max(repo: Path, journal: str) -> int:
    path = repo / journal
    if not path.exists():
        return 0
    entries = journal_entries(path.read_text(encoding="utf-8", errors="replace"))
    return max((n for n, _ in entries), default=0)


def missing_fields(entry: str) -> list[str]:
    present = set(re.findall(r"^- ([a-z][a-z-]*): *\S", entry, re.MULTILINE))
    return [f for f in JOURNAL_REQUIRED_FIELDS if f not in present]


def git(repo: Path, *args: str) -> str | None:
    try:
        out = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True,
                             encoding="utf-8", errors="replace", timeout=10)
    except (OSError, subprocess.SubprocessError):
        return None
    return out.stdout if out.returncode == 0 else None


def pathspecs(device: dict) -> list[str]:
    return [":(glob)" + p + suffix for p in device.get("paths", []) for suffix in ("", "/**")]


def device_status_digest(repo: Path, device: dict) -> str | None:
    """Hash of the uncommitted state of a device's files (journal excluded)."""
    out = git(repo, "status", "--porcelain=v1", "--untracked-files=all", "--", *pathspecs(device))
    if out is None:
        return None
    lines = [l for l in out.splitlines() if not l.rstrip().endswith(device.get("journal", "\0"))]
    body = []
    for line in sorted(lines):
        name = line[3:].split(" -> ")[-1].strip('"')
        try:
            body.append(line + ":" + hashlib.sha256((repo / name).read_bytes()).hexdigest())
        except OSError:
            body.append(line)
    return hashlib.sha256("\n".join(body).encode()).hexdigest()


def reflog(repo: Path) -> list[tuple[str, str]]:
    """(commit, action) for each HEAD reflog entry of this checkout, newest first."""
    out = git(repo, "log", "-g", "--format=%H%x09%gs", "HEAD")
    return [tuple(line.split("\t", 1)) for line in (out or "").splitlines() if "\t" in line]


def session_commit_changes(repo: Path, device: dict, reflog_count: int) -> list[str]:
    """Device files changed by commits made in this checkout after the baseline.

    Read from the HEAD reflog entries added since the baseline, so commits that
    arrive by pull, fetch, checkout, merge or rebase of other people's work are
    not counted (only `commit` and `cherry-pick` entries are).
    """
    entries = reflog(repo)
    new = entries[: max(0, len(entries) - reflog_count)]
    shas = [sha for sha, action in new if re.match(r"(commit|cherry-pick)\b", action)]
    if not shas:
        return []
    files = git(repo, "log", "--no-walk", "--name-only", "--format=", *dict.fromkeys(shas), "--", *pathspecs(device))
    journal = device.get("journal", "")
    return sorted({l for l in (files or "").splitlines() if l and l != journal})


def baselines(events: list[dict]) -> dict[str, dict]:
    result: dict[str, dict] = {}
    for e in events:
        if e.get("event") == "baseline" and e.get("repo") and norm(e["repo"]) not in result:
            result[norm(e["repo"])] = e
    return result


def ensure_baseline(cfg: dict, session: str, repo: Path | None, events: list[dict] | None = None) -> None:
    """Record, once per session and checkout, the journal number and Git state before any work there."""
    if repo is None:
        return
    events = read_events(cfg, session) if events is None else events
    if norm(repo) in baselines(events):
        return
    record = {"event": "baseline", "repo": str(repo), "reflog_count": len(reflog(repo)),
              "head": (git(repo, "rev-parse", "HEAD") or "").strip() or None, "devices": {}}
    for device in cfg["devices"]:
        entry = {"status": device_status_digest(repo, device)}
        if device.get("journal"):
            entry["journal_max"] = journal_max(repo, device["journal"])
        record["devices"][device["id"]] = entry
    record_event(cfg, session, **record)

# --------------------------------------------------------------------------
# Go-ahead files (written only by the owner, with New-GoAhead.ps1)
# --------------------------------------------------------------------------


def parse_fields(text: str) -> dict:
    return {k: v.strip() for k, v in re.findall(r"^- ([a-z][a-z-]*): *(.*)$", text, re.MULTILINE)}


def find_go_ahead(cfg: dict, session: str, device: str) -> tuple[Path | None, list[str]]:
    """A valid go-ahead file for this session and device, and why others were rejected."""
    folder = Path(cfg["go_ahead_dir"])
    reasons: list[str] = []
    if not folder.is_dir():
        return None, [f"no go-ahead folder {folder}"]
    current = now()
    for path in sorted(folder.glob("*.md")):
        try:
            fields = parse_fields(path.read_text(encoding="utf-8", errors="replace"))
        except OSError:
            continue
        missing = [f for f in GO_AHEAD_REQUIRED_FIELDS if not fields.get(f)]
        if missing:
            reasons.append(f"{path.name}: missing {', '.join(missing)}")
            continue
        if fields["session"] != session:
            continue
        if device != "unassigned" and fields["device"] not in (device, "any"):
            reasons.append(f"{path.name}: for {fields['device']}, not {device}")
            continue
        try:
            expires = _dt.datetime.fromisoformat(fields["expires"])
            if expires.tzinfo is None:
                expires = expires.astimezone()
        except ValueError:
            reasons.append(f"{path.name}: expires is not a date and time")
            continue
        if expires <= current:
            reasons.append(f"{path.name}: expired {fields['expires']}")
            continue
        scope = fields.get("scope", "flash, bootloader").lower()
        if "flash" not in scope and "bootloader" not in scope:
            reasons.append(f"{path.name}: scope '{scope}' does not include flash")
            continue
        return path, reasons
    return None, reasons

# --------------------------------------------------------------------------
# Guard: Claude may not record a go-ahead or change the hooks
# --------------------------------------------------------------------------

_PROTECTED_FILE = re.compile(r"/\.claude/(?:hooks/|settings[^/]*\.json$)", re.IGNORECASE)
_SENSITIVE_WORDS = re.compile(
    r"go-?ahead|new-go|\.claude[\\/]+(?:hooks|settings)|fwr_hook|firmwright[\\/]+config|firmwright_(?:state_root|config)",
    re.IGNORECASE)
_READ_ONLY_CMDS = {"ls", "dir", "cat", "type", "gc", "get-content", "get-childitem", "gci", "head", "tail",
                   "test-path", "select-string", "sls", "grep", "rg", "findstr", "get-item", "gi", "resolve-path",
                   "wc", "measure-object", "sort", "sort-object", "select-object", "format-list", "fl", "ft"}
_GIT_READ_ONLY = {"status", "diff", "log", "show", "grep", "blame", "ls-files", "rev-parse", "branch"}


def protected_file(path: str, cfg: dict, base: str | None) -> str | None:
    """Why Claude may not write path, or None."""
    target = real(path, base)
    if is_under(target, real(cfg["go_ahead_dir"])):
        return "only the owner records a flash go-ahead (D-255); Claude never writes to the go-ahead folder"
    if _PROTECTED_FILE.search(norm(target) if not norm(target).endswith("/") else norm(target)):
        return ("the Firmwright hooks and Claude Code settings cannot be changed from a session they guard; "
                "a person, or a Claude session started outside this repository, changes them through a reviewed PR")
    return None


def _guard_text(command: str) -> str:
    """The command with text-only heredoc bodies removed (others inlined) and git/gh message text dropped."""
    text = expand_bodies(command)
    out = []
    for segment in _SEGMENT_SPLIT.split(text):
        m = _LEAD.match(segment)
        if m and re.split(r"[\\/]", m.group(1))[-1].lower() in ("git", "git.exe", "gh", "gh.exe"):
            segment = _QUOTED.sub("''", segment)
        out.append(segment)
    return "".join(out)


def read_only(command: str) -> bool:
    masked = _QUOTED.sub("''", _guard_text(command))
    if re.search(r">|`|\$\(|\b(?:tee|Set-Content|Add-Content|Out-File|Invoke-Expression|iex)\b", masked, re.I):
        return False
    for i, segment in enumerate(_SEGMENT_SPLIT.split(masked)):
        if i % 2 or not segment.strip():
            continue
        words = segment.split()
        word = re.split(r"[\\/]", words[0])[-1].lower()
        if word in _READ_ONLY_CMDS:
            continue
        if word in ("git", "git.exe") and len(words) > 1 and words[1].lower() in _GIT_READ_ONLY:
            continue
        if _TEST_RUN.match(segment):
            continue
        return False
    return True


# Running the host tests (unittest, pytest or a script under tests/) counts as read-only for the guard.
_TEST_RUN = re.compile(
    r"^\s*(?:&\s*)?(?:[^\s]*[\\/])?(?:python[\d.]*|py)(?:\.exe)?\s+(?:-[XW]\s+\S+\s+|-(?!m\s)[\w.]+\s+)*"
    r"(?:-m\s+(?:unittest|pytest)\b|[\"']?(?:\./)?tests[\\/][^\s\"']+\.py[\"']?)",
    re.IGNORECASE)


def guard_shell(command: str) -> bool:
    """True when a shell command must be refused: it names the go-ahead or the hooks and is not read-only."""
    return bool(_SENSITIVE_WORDS.search(_guard_text(command))) and not read_only(command)


def guard_edit(tool_input: dict, cfg: dict, base: str | None) -> str | None:
    target = tool_input.get("file_path") or tool_input.get("notebook_path") or ""
    if target:
        reason = protected_file(target, cfg, base)
        if reason:
            return reason
    contents = [tool_input.get("content"), tool_input.get("new_string"), tool_input.get("new_source")]
    contents += [e.get("new_string") for e in tool_input.get("edits") or [] if isinstance(e, dict)]
    text = "\n".join(c for c in contents if isinstance(c, str))
    in_tests = "/tests/" in "/" + norm(real(target, base)).lstrip("/") if target else False
    if text and not in_tests and not target.lower().endswith((".md", ".markdown", ".txt")):
        folder = norm(cfg["go_ahead_dir"])
        low = text.replace("\\\\", "/").replace("\\", "/").lower()
        if folder in low or "firmwright/go-ahead" in low or "new-go" in low:
            return ("a script that writes to the go-ahead folder or runs New-GoAhead.ps1 is refused; "
                    "only the owner records a go-ahead (D-255)")
    return None

# --------------------------------------------------------------------------
# Output helpers
# --------------------------------------------------------------------------


def warn(message: str) -> int:
    """Non-blocking: show a warning to the user, let the action go ahead."""
    sys.stdout.write(json.dumps({"systemMessage": "Firmwright hook: " + message}))
    return 0


def block(message: str) -> int:
    sys.stderr.write("Firmwright: " + message + "\n")
    return 2

# --------------------------------------------------------------------------
# Handlers
# --------------------------------------------------------------------------


def _quiet(fn, *args) -> None:
    """Run bookkeeping that must never block a tool call."""
    try:
        fn(*args)
    except Exception:  # noqa: BLE001
        pass


def on_session_start(data: dict, cfg: dict) -> int:
    session = data.get("session_id", "unknown")
    repo = find_repo(data.get("cwd")) or find_repo(default_repo())
    record_event(cfg, session, event="session_start", source=data.get("source"), cwd=data.get("cwd"))
    ensure_baseline(cfg, session, repo)
    return 0


EDIT_TOOLS = ("Write", "Edit", "MultiEdit", "NotebookEdit")


def on_pre_tool(data: dict, cfg: dict) -> int:
    tool = data.get("tool_name", "")
    tool_input = data.get("tool_input") or {}
    session = data.get("session_id", "unknown")
    cwd = data.get("cwd")

    if tool in EDIT_TOOLS:
        reason = guard_edit(tool_input, cfg, cwd)
        if reason:
            return block(reason + ".")
        target = tool_input.get("file_path") or tool_input.get("notebook_path")
        _quiet(ensure_baseline, cfg, session, find_repo(real(target, cwd)) if target else None)
        return 0

    command = tool_input.get("command") or ""
    if guard_shell(command):
        return block("this command names the go-ahead folder, New-GoAhead or the hook files and is not read-only. "
                     "Only the owner records a go-ahead (D-255), in their own terminal; the hooks and settings "
                     "change only through a reviewed PR. Claude may list or read these files.")
    _quiet(lambda: ensure_baseline(cfg, session, repo_for_command(command, cwd)))
    _quiet(record_pre_digest, cfg, session, data, command)
    kind = classify(command, cfg)
    if kind != "flash":
        return 0
    device = device_for_command(command, cfg)
    found, reasons = find_go_ahead(cfg, session, device)
    if found:
        record_event(cfg, session, event="flash_allowed", device=device, go_ahead=found.name,
                     command=redact(command)[:2000])
        return 0
    record_event(cfg, session, event="flash_refused", device=device, command=redact(command)[:2000])
    helper = (default_repo() / ".claude/hooks/firmwright/New-GoAhead.ps1").as_posix()
    detail = ("; ".join(reasons[:3]) + ". ") if reasons else ""
    return block(
        f"refused a flash or bootloader command for device '{device}': no owner go-ahead is recorded "
        f"for this session. {detail}A device session needs the owner present and their go-ahead "
        f"(AGENTS.md, Devices; D-255). Ask the owner; if they agree, they run this in their own PowerShell "
        f"window (Claude must not):\n  pwsh -File \"{helper}\" -Device "
        f"{device if device != 'unassigned' else '<device>'} -Session {session}\nthen retry. "
        f"Build-only commands are not affected.")


def _output_of(data: dict) -> tuple[str, str, int | None]:
    """(result, output text, exit code) for a PostToolUse or PostToolUseFailure input."""
    if data.get("hook_event_name") == "PostToolUseFailure" or "error" in data and "tool_response" not in data:
        error = str(data.get("error") or "")
        m = re.match(r"\s*Exit code (-?\d+)", error)
        code = int(m.group(1)) if m else None
        if data.get("is_interrupt"):
            return "interrupted", error, code
        return (f"exit {code}" if code is not None else "failed"), error, code
    response = data.get("tool_response")
    if isinstance(response, dict):
        parts = [str(response.get(k) or "") for k in ("stdout", "stderr", "output")]
        text = "\n".join(p for p in parts if p) or json.dumps(response, sort_keys=True)
        if response.get("interrupted"):
            return "interrupted", text, None
        code = response.get("exit_code", response.get("exitCode"))
        if isinstance(code, int) and code != 0:
            return f"exit {code}", text, code
        return "ok", text, code if isinstance(code, int) else 0
    text = "" if response is None else str(response)
    return "ok", text, 0


def _gated_digests(repo: Path, cfg: dict) -> dict[str, str | None]:
    return {d["id"]: device_status_digest(repo, d) for d in cfg["devices"] if d.get("journal")}


def record_pre_digest(cfg: dict, session: str, data: dict, command: str) -> None:
    """Before a shell command that may write: the state of the journaled devices' files in its checkout."""
    if not data.get("tool_use_id") or read_only(command):
        return
    repo = repo_for_command(command, data.get("cwd"))
    if repo is None:
        return
    record_event(cfg, session, event="pre_digest", tool_use_id=data["tool_use_id"], repo=str(repo),
                 digests=_gated_digests(repo, cfg))


def record_shell_changes(cfg: dict, session: str, data: dict, command: str) -> None:
    """After that command: a device whose files changed across it was changed by this session."""
    tool_use_id = data.get("tool_use_id")
    if not tool_use_id:
        return
    before = next((e for e in reversed(read_events(cfg, session))
                   if e.get("event") == "pre_digest" and e.get("tool_use_id") == tool_use_id), None)
    if not before:
        return
    repo = Path(before["repo"])
    for device_id, digest in _gated_digests(repo, cfg).items():
        if digest is not None and before["digests"].get(device_id) not in (None, digest):
            dev = device_cfg(cfg, device_id) or {}
            record_event(cfg, session, event="shell_changed", device=device_id, repo=str(repo),
                         command=redact(command)[:500], journal_max=journal_max(repo, dev["journal"]))


def on_post_tool(data: dict, cfg: dict) -> int:
    tool = data.get("tool_name", "")
    tool_input = data.get("tool_input") or {}
    session = data.get("session_id", "unknown")
    cwd = data.get("cwd")

    if tool in EDIT_TOOLS:
        target = tool_input.get("file_path") or tool_input.get("notebook_path") or ""
        repo = find_repo(real(target, cwd)) if target else None
        rel = rel_to_repo(real(target, cwd), repo) if repo else None
        device = device_for_path(rel, cfg) if rel else None
        if device:
            dev = device_cfg(cfg, device) or {}
            extra = {"journal_max": journal_max(repo, dev["journal"])} if dev.get("journal") else {}
            record_event(cfg, session, event="file_changed", device=device, repo=str(repo), path=rel,
                         tool=tool, **extra)
        return 0

    command = tool_input.get("command") or ""
    _quiet(record_shell_changes, cfg, session, data, command)
    kind = classify(command, cfg)
    if not kind:
        return 0
    device = device_for_command(command, cfg)
    repo = repo_for_command(command, cwd)
    result, text, code = _output_of(data)
    record = {
        "time": now().isoformat(timespec="seconds"),
        "session": session,
        "device": device,
        "kind": kind,
        "tool": tool,
        "command": redact(command)[:4000],
        "cwd": cwd,
        "repo": str(repo) if repo else None,
        "result": result,
        "exit_code": code,
        "output_sha256": hashlib.sha256(text.encode("utf-8", errors="replace")).hexdigest(),
        "output_bytes": len(text.encode("utf-8", errors="replace")),
        "tool_use_id": data.get("tool_use_id"),
    }
    if data.get("duration_ms") is not None:
        record["duration_ms"] = data.get("duration_ms")
    if kind == "flash":
        found, _ = find_go_ahead(cfg, session, device)
        record["go_ahead"] = found.name if found else None
    append_jsonl(Path(cfg["evidence_dir"]) / f"{_safe(device)}.jsonl", record)
    dev = device_cfg(cfg, device) or {}
    extra = {"journal_max": journal_max(repo, dev["journal"])} if dev.get("journal") and repo else {}
    record_event(cfg, session, event=kind, device=device, repo=str(repo) if repo else None, result=result,
                 command=redact(command)[:2000], **extra)
    return 0


def touched_devices(data: dict, cfg: dict, unattributed: list | None = None) -> dict[tuple[str, str], dict]:
    """(device id, checkout) -> {'reasons': [...], 'baseline': journal number before this session's work}.

    A change counts as this session's only when it is seen across one of its
    own tool calls (an edit, a build or flash, a shell command that changed the
    files, or a commit it made). A change seen only by comparing the working
    tree with the baseline (another process, a parallel session, a stash) is
    added to unattributed instead, for a warning.
    """
    session = data.get("session_id", "unknown")
    events = read_events(cfg, session)
    bases = baselines(events)
    fallback = find_repo(data.get("cwd")) or find_repo(default_repo())
    result: dict[tuple[str, str], dict] = {}

    def add(device_id: str, repo: str, reason: str, journal_at: int | None = None) -> None:
        entry = result.setdefault((device_id, repo), {"reasons": [], "baseline": None})
        if reason not in entry["reasons"]:
            entry["reasons"].append(reason)
        if journal_at is not None:
            entry["baseline"] = journal_at if entry["baseline"] is None else min(entry["baseline"], journal_at)

    for e in events:
        if e.get("event") in ("build", "flash", "file_changed", "flash_allowed", "shell_changed") and e.get("device"):
            repo = e.get("repo") or (str(fallback) if fallback else None)
            if not repo:
                continue
            reason = {"build": "ran a build", "flash": "ran a flash or bootloader command",
                      "flash_allowed": "ran a flash or bootloader command",
                      "file_changed": f"changed {e.get('path')}",
                      "shell_changed": "changed its files with a shell command"}[e["event"]]
            add(e["device"], repo, reason, e.get("journal_max"))
    for key, base in bases.items():
        repo = Path(base["repo"])
        for device in cfg["devices"]:
            if base.get("reflog_count") is not None and session_commit_changes(repo, device, int(base["reflog_count"])):
                add(device["id"], base["repo"], "committed changes to its files")
            before = (base.get("devices") or {}).get(device["id"], {})
            if (unattributed is not None and device.get("journal") and (device["id"], base["repo"]) not in result
                    and before.get("status") is not None
                    and device_status_digest(repo, device) not in (None, before["status"])):
                unattributed.append(f"{device['id']} files in {base['repo']}")
    for (device_id, repo), entry in result.items():
        base = bases.get(norm(repo))
        before = (base or {}).get("devices", {}).get(device_id, {})
        if before.get("journal_max") is not None:
            entry["baseline"] = before["journal_max"]
    return result


def on_stop(data: dict, cfg: dict) -> int:
    session = data.get("session_id", "unknown")
    problems = []
    unattributed: list[str] = []
    for (device_id, repo_text), info in touched_devices(data, cfg, unattributed).items():
        device = device_cfg(cfg, device_id)
        if not device or not device.get("journal"):
            continue
        repo = Path(repo_text)
        journal_path = repo / device["journal"]
        text = journal_path.read_text(encoding="utf-8", errors="replace") if journal_path.exists() else ""
        entries = journal_entries(text)
        baseline = info["baseline"] if info["baseline"] is not None else max((n for n, _ in entries), default=0)
        new = [(n, body) for n, body in entries if n > baseline]
        last = f"W-{baseline:03d}" if baseline else "none"
        where = f"{journal_path}"
        if not new:
            problems.append(
                f"- {device_id}: this session {', '.join(info['reasons'])}, but {where} has no new "
                f"W-nnn entry (last before this session: {last}). Append W-{baseline + 1:03d} from "
                f"docs/firmwright/templates/journal-entry.md: what was done, the exact commands and their results.")
            continue
        gaps = [(n, missing_fields(body)) for n, body in new]
        gaps = [(n, m) for n, m in gaps if m]
        if gaps:
            n, m = gaps[0]
            problems.append(f"- {device_id}: journal entry W-{n:03d} in {where} is missing the field(s) "
                            f"{', '.join(m)} (write `unknown` or `none (<reason>)` rather than leaving one out).")
    if not problems:
        if unattributed:
            record_event(cfg, session, event="unattributed_change", detail=unattributed)
            return warn("changes appeared in " + "; ".join(unattributed) + " during this session, but not through "
                        "any of its own tool calls (another session or process, or a stash). Not blocking; if this "
                        "session did make them, add a journal entry.")
        return 0
    message = "the device journal is not up to date for this session:\n" + "\n".join(problems)
    if data.get("stop_hook_active"):
        record_event(cfg, session, event="stop_without_journal", detail=message)
        return warn("stopped a second time without the journal entry. " + message)
    return block(message + "\nWrite the entry now, in this session (D-248), then finish.")


def _transcript_excerpt(path: Path, limit: int = 40, width: int = 1500) -> list[str]:
    lines: list[str] = []
    try:
        with open(path, encoding="utf-8", errors="replace") as handle:
            raw = handle.readlines()
    except OSError:
        return lines
    for line in raw:
        try:
            item = json.loads(line)
        except ValueError:
            continue
        role = item.get("type")
        if role not in ("user", "assistant"):
            continue
        content = (item.get("message") or {}).get("content")
        if isinstance(content, str):
            text = content
        elif isinstance(content, list):
            text = "\n".join(c.get("text", "") for c in content if isinstance(c, dict) and c.get("type") == "text")
        else:
            text = ""
        text = text.strip()
        if text:
            lines.append(f"**{role}** ({item.get('timestamp', '')}):\n\n{text[:width]}\n")
    return lines[-limit:]


def on_pre_compact(data: dict, cfg: dict) -> int:
    session = data.get("session_id", "unknown")
    stamp = now().strftime("%Y-%m-%d_%H%M%S")
    folder = Path(cfg["sessions_dir"]) / _safe(session)
    folder.mkdir(parents=True, exist_ok=True)
    transcript = Path(data.get("transcript_path") or "")
    copied = None
    if transcript.is_file():
        copied = folder / f"{stamp}_precompact.jsonl"
        shutil.copy2(transcript, copied)
    events = read_events(cfg, session)
    touched = touched_devices(data, cfg)
    notes = [
        f"# Session notes before compaction: {session}", "",
        f"- time: {now().isoformat(timespec='seconds')}",
        f"- trigger: {data.get('trigger') or 'unknown'}",
        f"- instructions: {data.get('custom_instructions') or 'none'}",
        f"- cwd: {data.get('cwd') or 'unknown'}",
        f"- transcript: {transcript if transcript.is_file() else 'not available'}",
        f"- transcript copy: {copied.name if copied else 'none'}", "",
        "## Devices touched so far", "",
    ]
    notes += [f"- {d} ({r}): {', '.join(i['reasons'])}" for (d, r), i in touched.items()] or ["- none"]
    notes += ["", "## Build and flash commands so far", ""]
    cmds = [e for e in events if e.get("event") in ("build", "flash", "flash_refused", "flash_allowed")]
    notes += [f"- {e['time']} {e['event']} [{e.get('device')}] {e.get('result', '')}: `{e.get('command', '')[:300]}`"
              for e in cmds] or ["- none"]
    notes += ["", "## Last messages (excerpt)", ""] + (_transcript_excerpt(transcript) if transcript.is_file() else ["(none)"])
    (folder / f"{stamp}_precompact-notes.md").write_text("\n".join(notes) + "\n", encoding="utf-8")
    record_event(cfg, session, event="pre_compact", trigger=data.get("trigger"),
                 copy=str(copied) if copied else None)
    return 0


def on_session_end(data: dict, cfg: dict) -> int:
    session = data.get("session_id", "unknown")
    transcript = Path(data.get("transcript_path") or "")
    touched = touched_devices(data, cfg)
    targets = []
    for device_id, _ in touched:
        device = device_cfg(cfg, device_id) or {}
        if device.get("transcripts_dir"):
            targets.append(Path(device["transcripts_dir"]))
    targets = list(dict.fromkeys(targets))
    record_event(cfg, session, event="session_end", reason=data.get("reason"),
                 archived_to=[str(t) for t in targets])
    if not targets or not transcript.is_file():
        return 0
    started = next((e["time"][:10] for e in read_events(cfg, session)
                    if e.get("event") in ("session_start", "baseline")), now().strftime("%Y-%m-%d"))
    for target in targets:
        target.mkdir(parents=True, exist_ok=True)
        base = f"{started}_{_safe(session)}"
        shutil.copy2(transcript, target / f"{base}.jsonl")
        subagents = transcript.with_suffix("") / "subagents"
        if subagents.is_dir():
            shutil.copytree(subagents, target / f"{base}_subagents", dirs_exist_ok=True)
    return 0


HANDLERS = {
    "session-start": on_session_start,
    "pre-tool": on_pre_tool,
    "post-tool": on_post_tool,
    "post-tool-failure": on_post_tool,
    "stop": on_stop,
    "pre-compact": on_pre_compact,
    "session-end": on_session_end,
}


def main(argv: list[str]) -> int:
    event = argv[1] if len(argv) > 1 else ""
    raw = ""
    data: dict = {}
    try:
        raw = sys.stdin.buffer.read().decode("utf-8", errors="replace")
        data = json.loads(raw) if raw.strip() else {}
        if event == "post-tool-failure":
            data.setdefault("hook_event_name", "PostToolUseFailure")
        cfg = load_config()
        return HANDLERS[event](data, cfg)
    except Exception as exc:  # noqa: BLE001 - every failure must be turned into fail-open or fail-closed
        what = f"{type(exc).__name__}: {exc}"
        if event == "pre-tool":
            command = ""
            if isinstance(data, dict):
                command = str((data.get("tool_input") or {}).get("command") or "")
            if RX_FAILSAFE.search(command or raw):
                return block(f"the flash gate itself failed ({what}), so this command, which may touch a "
                             "device, is refused (the flash gate fails closed). Fix the hook or its config first.")
        return warn(f"'{event}' hook failed and was skipped ({what}). Records for this step may be incomplete.")


if __name__ == "__main__":
    sys.exit(main(sys.argv))
