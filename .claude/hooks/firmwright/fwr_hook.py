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

# A tool name counts only where a command starts: at the beginning, after a
# shell separator, after `-c "`/`-Command "`/`-File`, or after `&`/Start-Process.
# So `rg esptool notes.md` or `cat tools/Build-X.ps1` is not a build or flash.
_START = (
    r"(?:^|[;&|(){}\n]|\b(?:then|do|else)\s|\s-c\s+[\"']|\s-Command\s+[\"']?|\s-File\s+"
    r"|Start-Process\s+(?:-FilePath\s+)?)"
    r"\s*(?:&\s*)?(?:(?:sudo|call|exec|time|uv\s+run|pipx\s+run)\s+)?[\"']?"
)
_PATH = r"(?:[^\s\"';&|(){}]*[\\/])?"
_PY = r"(?:(?:python3?|py)(?:\.exe)?[\"']?\s+(?:-[A-Za-z]\S*\s+)*(?:-m\s+)?[\"']?)?"
_END = r"(?:\.exe|\.py|\.cmd|\.bat|\.ps1)?[\"']?(?=\s|$|[;&|)}])(?P<rest>[^\n;&|]*)"


def _tool(name: str) -> re.Pattern:
    return re.compile(_START + _PATH + _PY + _PATH + "(?:" + name + ")" + _END, re.IGNORECASE)


RX_PIO = _tool(r"pio|platformio")
RX_IDF = _tool(r"idf\.py|idf")
RX_ESPTOOL = _tool(r"esptool")
RX_ESPEFUSE = _tool(r"espefuse")
RX_NRFUTIL = _tool(r"nrfutil")
RX_ADA_NRFUTIL = _tool(r"adafruit-nrfutil")
RX_NRFJPROG = _tool(r"nrfjprog")
RX_UF2CONV = _tool(r"uf2conv")
RX_BUILD_PS1 = _tool(r"Build-[A-Za-z0-9-]+")
RX_COPY = _tool(r"cp|copy|xcopy|robocopy|mv|move|Copy-Item|Move-Item|cpi")
# 1200-baud touch: the usual way to put an nRF52/SAMD/ESP32-S3 USB board into its bootloader.
RX_TOUCH_1200 = re.compile(
    r"(?:\bmode\s+COM\d+:?[^\n;&|]*baud=1200\b|\bstty\b[^\n;&|]*\b1200\b"
    r"|\.BaudRate\s*=\s*1200\b|--touch\s+1200\b|SerialPort\([^)]*\b1200\b)",
    re.IGNORECASE,
)
# Rough net used only when this script crashes inside the flash gate (fail closed).
RX_FAILSAFE = re.compile(
    r"esptool|espefuse|nrfutil|nrfjprog|uf2|upload|write_flash|write-flash|\bflash\b|bootloader|\bdfu\b|1200",
    re.IGNORECASE,
)

ESPTOOL_OFFLINE_BUILD = re.compile(r"(?:^|\s)(?:merge[_-]bin|elf2image|make[_-]image)\b", re.I)
ESPTOOL_OFFLINE_NONE = re.compile(r"(?:^|\s)(?:image[_-]info|version|-h|--help)(?:\s|$)", re.I)
PIO_FLASH_TARGET = re.compile(
    r"(?:-t|--target)(?:\s+|=)(?:upload\w*|program\w*|fuses|bootloader|erase\w*)\b", re.I)
IDF_FLASH = re.compile(
    r"(?:^|\s)(?:[a-z-]*flash|erase[\w-]*|efuse-[\w-]*|secure-[\w-]*|read-otadata|dfu-flash)(?:\s|$)", re.I)
IDF_BUILD = re.compile(
    r"(?:^|\s)(?:build|all|app|bootloader|partition-table|size[\w-]*|reconfigure|set-target"
    r"|fullclean|clean|uf2[\w-]*|dfu|merge-bin)(?:\s|$)", re.I)
NRFUTIL_BUILD = re.compile(r"(?:^|\s)(?:pkg|settings)\s+(?:generate|display)\b", re.I)
NRFUTIL_FLASH = re.compile(r"(?:^|\s)(?:dfu|device|program|recover|erase|reset|nrf5sdk-tools\s+dfu)\b", re.I)
HELP_ONLY = re.compile(r"^\s*(?:-h|--help|--version|-v|version)?\s*$", re.I)
UF2_TO_DRIVE = re.compile(r"\.uf2\b[^\n;&|]*\s[\"']?(?:[A-Za-z]:[\\/]?(?:[^\\/\s\"']*)?|/(?:media|Volumes|run/media)/\S+)[\"']?\s*$", re.I)


def classify(command: str, cfg: dict | None = None) -> str | None:
    """Return 'flash', 'build' or None for a shell command line.

    'flash' means anything that writes to or resets a device or enters its
    bootloader. A command that contains both a build and a flash is a flash.
    """
    if not command:
        return None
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
        if m.group(0).lower().rstrip().endswith("adafruit-nrfutil"):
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
    for m in RX_COPY.finditer(command):
        if UF2_TO_DRIVE.search(m.group("rest")):
            kinds.add("flash")
    if RX_TOUCH_1200.search(command):
        kinds.add("flash")
    for _ in RX_BUILD_PS1.finditer(command):
        kinds.add("build")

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


_REDACT = re.compile(r"(?i)(--?(?:password|passwd|token|secret|api[-_]?key)(?:\s+|=))(\S+)")


def redact(command: str) -> str:
    return _REDACT.sub(r"\1<redacted>", command)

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


def repo_root() -> Path:
    env = os.environ.get("CLAUDE_PROJECT_DIR")
    return Path(env) if env else DEFAULT_REPO


def now() -> _dt.datetime:
    return _dt.datetime.now().astimezone()


def norm(path: str) -> str:
    return os.path.normcase(os.path.normpath(path)).replace("\\", "/")


def rel_to_repo(path: str, repo: Path) -> str | None:
    if not path:
        return None
    p = Path(path)
    if not p.is_absolute():
        p = repo / p
    try:
        return Path(os.path.normpath(p)).relative_to(os.path.normpath(repo)).as_posix()
    except ValueError:
        try:
            return Path(os.path.normcase(os.path.normpath(p))).relative_to(
                os.path.normcase(os.path.normpath(repo))).as_posix()
        except ValueError:
            return None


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


def committed_device_changes(repo: Path, device: dict, start_head: str) -> list[str]:
    out = git(repo, "diff", "--name-only", f"{start_head}..HEAD", "--", *pathspecs(device))
    if not out:
        return []
    journal = device.get("journal", "")
    return [l for l in out.splitlines() if l and l != journal]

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


# Listing or reading the go-ahead folder is allowed; anything that could write to it is not.
READ_ONLY = re.compile(
    r"^\s*(?:ls|dir|Get-ChildItem|gci|cat|type|Get-Content|gc|head|tail|Test-Path|Select-String|grep|rg)\b"
    r"(?![^\n]*(?:>|\b(?:tee|Set-Content|Add-Content|Out-File|Copy-Item|Move-Item|New-Item|Remove-Item"
    r"|cp|mv|rm|sed|python|py|pwsh|powershell|bash|sh|New-GoAhead)\b|[;&|`$]))",
    re.IGNORECASE,
)


def touches_go_ahead(text: str, cfg: dict) -> bool:
    if not text:
        return False
    low = text.replace("\\\\", "/").replace("\\", "/").lower()
    folder = norm(cfg["go_ahead_dir"]).lower()
    folder_nodrive = re.sub(r"^[a-z]:", "", folder)
    return (folder in low or folder_nodrive in low or "firmwright/go-ahead" in low
            or GO_AHEAD_HELPER.lower() in low)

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


def on_session_start(data: dict, cfg: dict) -> int:
    repo = repo_root()
    session = data.get("session_id", "unknown")
    baseline = {"event": "session_start", "source": data.get("source"),
                "head": (git(repo, "rev-parse", "HEAD") or "").strip() or None, "devices": {}}
    for device in cfg["devices"]:
        entry = {"status": device_status_digest(repo, device)}
        if device.get("journal"):
            entry["journal_max"] = journal_max(repo, device["journal"])
        baseline["devices"][device["id"]] = entry
    record_event(cfg, session, **baseline)
    return 0


def on_pre_tool(data: dict, cfg: dict) -> int:
    tool = data.get("tool_name", "")
    tool_input = data.get("tool_input") or {}
    session = data.get("session_id", "unknown")

    if tool in ("Write", "Edit", "MultiEdit", "NotebookEdit"):
        target = tool_input.get("file_path") or tool_input.get("notebook_path") or ""
        if touches_go_ahead(target, cfg):
            return block("only the owner records a flash go-ahead. Claude may read the go-ahead "
                         f"folder ({cfg['go_ahead_dir']}) but never writes to it.")
        return 0

    command = tool_input.get("command") or ""
    if touches_go_ahead(command, cfg) and not READ_ONLY.match(command):
        return block("only the owner records a flash go-ahead, by running New-GoAhead.ps1 in their own "
                     "terminal. Claude may list or read the go-ahead folder, nothing else.")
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
    helper = (repo_root() / ".claude/hooks/firmwright/New-GoAhead.ps1").as_posix()
    detail = ("; ".join(reasons[:3]) + ". ") if reasons else ""
    return block(
        f"refused a flash or bootloader command for device '{device}': no owner go-ahead is recorded "
        f"for this session. {detail}A device session needs the owner present and their go-ahead "
        f"(AGENTS.md, Devices). Ask the owner; if they agree, they run this in their own terminal "
        f"(Claude must not):\n  pwsh -File \"{helper}\" -Device {device if device != 'unassigned' else '<device>'} "
        f"-Session {session}\nthen retry. Build-only commands are not affected.")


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


def on_post_tool(data: dict, cfg: dict) -> int:
    tool = data.get("tool_name", "")
    tool_input = data.get("tool_input") or {}
    session = data.get("session_id", "unknown")
    repo = repo_root()

    if tool in ("Write", "Edit", "MultiEdit", "NotebookEdit"):
        rel = rel_to_repo(tool_input.get("file_path") or tool_input.get("notebook_path") or "", repo)
        device = device_for_path(rel, cfg) if rel else None
        if device:
            dev = device_cfg(cfg, device) or {}
            extra = {"journal_max": journal_max(repo, dev["journal"])} if dev.get("journal") else {}
            record_event(cfg, session, event="file_changed", device=device, path=rel, tool=tool, **extra)
        return 0

    command = tool_input.get("command") or ""
    kind = classify(command, cfg)
    if not kind:
        return 0
    device = device_for_command(command, cfg)
    result, text, code = _output_of(data)
    record = {
        "time": now().isoformat(timespec="seconds"),
        "session": session,
        "device": device,
        "kind": kind,
        "tool": tool,
        "command": redact(command)[:4000],
        "cwd": data.get("cwd"),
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
    extra = {"journal_max": journal_max(repo, dev["journal"])} if dev.get("journal") else {}
    record_event(cfg, session, event=kind, device=device, result=result, command=redact(command)[:2000], **extra)
    return 0


def touched_devices(data: dict, cfg: dict) -> dict[str, dict]:
    """device id -> {'reasons': [...], 'baseline': journal max at session start or first touch}."""
    repo = repo_root()
    session = data.get("session_id", "unknown")
    events = read_events(cfg, session)
    start = next((e for e in events if e.get("event") == "session_start"), None)
    result: dict[str, dict] = {}

    def add(device_id: str, reason: str, journal_at: int | None = None) -> None:
        entry = result.setdefault(device_id, {"reasons": [], "baseline": None})
        if reason not in entry["reasons"]:
            entry["reasons"].append(reason)
        if journal_at is not None:
            entry["baseline"] = journal_at if entry["baseline"] is None else min(entry["baseline"], journal_at)

    for e in events:
        if e.get("event") in ("build", "flash", "file_changed", "flash_allowed") and e.get("device"):
            reason = {"build": "ran a build", "flash": "ran a flash or bootloader command",
                      "flash_allowed": "ran a flash or bootloader command",
                      "file_changed": f"changed {e.get('path')}"}[e["event"]]
            add(e["device"], reason, e.get("journal_max"))
    if start:
        for device in cfg["devices"]:
            base = (start.get("devices") or {}).get(device["id"], {})
            if base.get("status") is not None and device_status_digest(repo, device) not in (None, base.get("status")):
                add(device["id"], "changed its files (Git working tree)")
            if start.get("head") and committed_device_changes(repo, device, start["head"]):
                add(device["id"], "committed changes to its files")
        for device_id, entry in result.items():
            base = (start.get("devices") or {}).get(device_id, {})
            if base.get("journal_max") is not None:
                entry["baseline"] = base["journal_max"]
    return result


def on_stop(data: dict, cfg: dict) -> int:
    repo = repo_root()
    session = data.get("session_id", "unknown")
    problems = []
    for device_id, info in touched_devices(data, cfg).items():
        device = device_cfg(cfg, device_id)
        if not device or not device.get("journal"):
            continue
        journal_path = repo / device["journal"]
        text = journal_path.read_text(encoding="utf-8", errors="replace") if journal_path.exists() else ""
        entries = journal_entries(text)
        baseline = info["baseline"] if info["baseline"] is not None else max((n for n, _ in entries), default=0)
        new = [(n, body) for n, body in entries if n > baseline]
        last = f"W-{baseline:03d}" if baseline else "none"
        if not new:
            problems.append(
                f"- {device_id}: this session {', '.join(info['reasons'])}, but {device['journal']} has no new "
                f"W-nnn entry (last before this session: {last}). Append W-{baseline + 1:03d} from "
                f"docs/firmwright/templates/journal-entry.md: what was done, the exact commands and their results.")
            continue
        gaps = [(n, missing_fields(body)) for n, body in new]
        gaps = [(n, m) for n, m in gaps if m]
        if gaps:
            n, m = gaps[0]
            problems.append(f"- {device_id}: journal entry W-{n:03d} is missing the field(s) {', '.join(m)} "
                            f"(write `unknown` or `none (<reason>)` rather than leaving one out).")
    if not problems:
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
    notes += [f"- {d}: {', '.join(i['reasons'])}" for d, i in touched.items()] or ["- none"]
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
    for device_id in touched:
        device = device_cfg(cfg, device_id) or {}
        if device.get("transcripts_dir"):
            targets.append(Path(device["transcripts_dir"]))
    record_event(cfg, session, event="session_end", reason=data.get("reason"),
                 archived_to=[str(t) for t in targets])
    if not targets or not transcript.is_file():
        return 0
    started = next((e["time"][:10] for e in read_events(cfg, session) if e.get("event") == "session_start"),
                   now().strftime("%Y-%m-%d"))
    for target in dict.fromkeys(targets):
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
