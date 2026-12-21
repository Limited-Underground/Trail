"""Firmwright linker and checker (phase 3, issue #370).

Reads the firmware build records in docs/firmwright/, links them into a graph
and checks the rules in docs/firmwright/README.md. Standard library only.

    python tools/firmwright/fwr.py graph [--out PATH]
    python tools/firmwright/fwr.py check [--base REF] [--portfolio DIR] [--graph-out PATH]

`graph` writes the graph JSON (schema below) and always exits 0 unless the
records cannot be read. `check` prints every rule violation as
`path:line: [rule] what is wrong. Fix: how` and exits 1 if there is any.

Graph JSON (schema "firmwright-graph/1"), read by the phase 4 viewer:

    {
      "schema": "firmwright-graph/1",
      "root": "docs/firmwright",
      "nodes": [ {"id", "kind", "device", "title", "file", "line", "fields", "external"} ],
      "edges": [ {"from", "to", "relation", "typed", "file", "line", "text"} ],
      "errors": [ {"file", "line", "rule", "message"} ]
    }

Node ids: workspace IDs as written (`L-07`, `I-033`, `D-248`, `ADR-0108`),
per-device IDs with their device folder (`wio-tracker-l1-pro/W-001`), pin map
rows as `<device>/<net name>`, GitHub numbers as `#349`, commits as
`commit:<hex>`. `kind` is one of journal-entry, lesson, release, stage-plan,
problem, risk, pin, measurement, test, issue, decision, adr, github, commit.
`external` is true for targets that are not records in this folder (Portfolio
issues and decisions, ADRs, GitHub numbers, commits). `fields` holds an
entry's field lines or a row's cells by column name. An edge's `relation` is
a relation name (`caused-by`, `lesson`, ...) with `typed: true`, or `mention`
with `typed: false` for a bare ID in prose. `from` is the record that holds
the reference, or `file:<path>` outside any record. `to` is null when a typed
value is free text (kept in `text`, for example `OT-168 review`).
"""
from __future__ import annotations

import argparse
import fnmatch
import json
import os
import re
import subprocess
import sys
import tempfile
from dataclasses import dataclass, field
from datetime import date
from pathlib import Path

SCHEMA = "firmwright-graph/1"
RECORDS = "docs/firmwright"
DEFAULT_LOCAL_OUT = Path(r"D:\LimitedUnderground\Build\firmwright\graph.json")

ID_PATTERN = r"(?:W-\d{3,}|I-\d{3,}|L-\d{2,}|R-\d{2,}|M-\d{2,}|T-\d{2,}|D-\d{3,}|ADR-\d{4,})"
ID_RE = re.compile(r"\b(" + ID_PATTERN + r")\b")
ID_FULL = re.compile(r"^" + ID_PATTERN + r"$")
LOOSE_ID = re.compile(r"\b(W|I|L|R|M|T|D|ADR)-(\d+)\b")
DEVICE_ID_RE = re.compile(r"(?<![\w./-])([a-z0-9][a-z0-9-]*)/(W-\d{3,}|R-\d{2,}|M-\d{2,}|T-\d{2,})\b")
FIELD_RE = re.compile(r"^- ([a-z][a-z-]*): (.*)$")
FIELD_EMPTY_RE = re.compile(r"^- ([a-z][a-z-]*):\s*$")
HEADING_RE = re.compile(r"^(#{1,6})\s+(.+?)\s*$")
ENTRY_HEADING_RE = re.compile(r"^##\s+(" + ID_PATTERN + r"):\s*(.*?)\s*$")
DATED_LINE_RE = re.compile(r"^- \d{4}-\d{2}-\d{2} \S")
COMMIT_RE = re.compile(r"^[0-9a-f]{7,40}$")
GITHUB_RE = re.compile(r"^#\d+$")
PLACEHOLDER_RE = re.compile(r"YYYY-MM-DD|\b(?:W|I|D)-nnn\b|\b(?:L|R|M|T)-nn\b|\bADR-nnnn\b")
NET_RE = re.compile(r"^[A-Za-z][A-Za-z0-9_.+/-]*$")

PER_DEVICE = ("W", "R", "M", "T")

# Relations from the README, plus three field names that hold IDs.
RELATIONS = {
    "caused-by": {"W", "I", "ADR", "commit"},
    "causes": {"I", "W", "L"},
    "fixed-by": {"W", "commit", "github"},
    "lesson": {"L"},
    "source": {"L", "I", "W", "D", "R", "text"},
    "risk": {"R"},
    "test": {"T"},
    "measurement": {"M"},
    "pin": {"pin"},
    "decision": {"D", "ADR"},
    "corrects": {"W"},
    "issue": {"github"},
    "pr": {"github"},
    "commit": {"commit"},
    "refs": {"W", "I", "L", "R", "M", "T", "D", "ADR", "text"},
    "journal": {"W"},
    "risks-covered": {"R"},
    "commits": {"commit", "text"},
}
FIELD_ONLY_RELATIONS = {"refs", "journal", "risks-covered", "commits"}
REL_RE = re.compile(r"(?<![\w-])(" + "|".join(sorted(
    (r for r in RELATIONS if r not in FIELD_ONLY_RELATIONS), key=len, reverse=True)) + r")\s*:\s*")

ENTRY_FIELDS = {
    "journal-entry": ("date", "stage", "author", "hardware", "go-ahead", "commits"),
    "lesson": ("device", "source"),
    "release": ("date", "version", "device", "commit", "pr", "accepted-by", "journal"),
    "stage-plan": ("stage", "image", "written", "risks-covered"),
}

# Row tables by device file: exact header (None = not checked), required columns.
ROW_TABLES = {
    "PROBLEMS.md": ("problem", "I", ["ID", "Date", "Stage", "Seen", "Cause", "Fix",
                                     "Prevention for next device", "Status", "Links"], {"Links"}),
    "PREMORTEM.md": ("risk", "R", ["ID", "What could go wrong", "Effect", "Severity", "Prevention",
                                   "Detection", "Check at stage", "Status", "Links"], set()),
    "MEASUREMENTS.md": ("measurement", "M", ["ID", "Date", "Quantity", "Value", "Instrument",
                                             "Conditions", "Firmware", "Run record", "Links"], set()),
    "TESTS.md": ("test", "T", None, {"Result", "Run record", "Notes"}),
    "PINMAP.md": ("pin", "pin", None, {"Notes"}),
}
CAUSED_BY_KINDS = ("journal-entry", "problem", "lesson")
PIN_STATUS = ("Verified on hardware", "From schematic", "Unknown")
RISK_STATUS = ("open", "prevented", "happened", "retired")
SEVERITY = ("High", "Medium", "Low")


# --------------------------------------------------------------------------
# Data model

@dataclass
class Problem:
    file: str
    line: int
    rule: str
    message: str

    def text(self) -> str:
        return f"{self.file}:{self.line}: [{self.rule}] {self.message}"


@dataclass
class Node:
    id: str
    kind: str
    device: str | None
    title: str
    file: str | None
    line: int | None
    fields: dict = field(default_factory=dict)
    external: bool = False
    # Internal: section of each line in an entry, and its line range.
    end: int = 0
    later_start: int | None = None


@dataclass
class Edge:
    src: str
    to: str | None
    relation: str
    typed: bool
    file: str
    line: int
    text: str
    kind: str = ""      # target kind: W, I, L, ..., pin, github, commit, text


@dataclass
class Graph:
    nodes: dict = field(default_factory=dict)
    edges: list = field(default_factory=list)
    problems: list = field(default_factory=list)
    devices: set = field(default_factory=set)
    journals: dict = field(default_factory=dict)   # path -> [entry ids in file order]
    lesson_index: dict = field(default_factory=dict)  # L id -> line in the index table

    def error(self, file, line, rule, message):
        self.problems.append(Problem(file, line, rule, message))

    def to_json(self) -> dict:
        return {
            "schema": SCHEMA,
            "root": RECORDS,
            "nodes": [{"id": n.id, "kind": n.kind, "device": n.device, "title": n.title,
                       "file": n.file, "line": n.line, "fields": n.fields, "external": n.external}
                      for n in sorted(self.nodes.values(), key=lambda n: (n.external, n.file or "", n.line or 0, n.id))],
            "edges": [{"from": e.src, "to": e.to, "relation": e.relation, "typed": e.typed,
                       "file": e.file, "line": e.line, "text": e.text} for e in self.edges],
            "errors": [{"file": p.file, "line": p.line, "rule": p.rule, "message": p.message}
                       for p in sorted(self.problems, key=lambda p: (p.file, p.line, p.rule))],
        }


# --------------------------------------------------------------------------
# Markdown helpers

def code_mask(lines: list[str]) -> list[bool]:
    """True for lines inside fenced or indented code blocks."""
    mask, fence, previous_blank, in_indented = [], None, True, False
    for line in lines:
        marker = re.match(r"^\s{0,3}(`{3,}|~{3,})", line)
        if fence is not None:
            mask.append(True)
            if marker and marker[1][0] == fence[0] and len(marker[1]) >= len(fence):
                fence = None
            previous_blank = False
            continue
        if marker:
            fence = marker[1]
            mask.append(True)
            continue
        indented = line.startswith("    ") or line.startswith("\t")
        if indented and line.strip() and (previous_blank or in_indented):
            in_indented = True
            mask.append(True)
        else:
            if line.strip():
                in_indented = False
            mask.append(False)
        previous_blank = not line.strip()
    return mask


def strip_code_spans(text: str) -> str:
    """Blank out `inline code` and Markdown link destinations, keeping offsets."""
    text = re.sub(r"(`+)(.+?)\1", lambda m: " " * len(m[0]), text)
    return re.sub(r"\]\(([^)]*)\)", lambda m: "]" + " " * (len(m[0]) - 1), text)


def split_cells(line: str) -> list[str]:
    body = line.strip()
    if body.startswith("|"):
        body = body[1:]
    if body.endswith("|"):
        body = body[:-1]
    return [c.strip() for c in re.split(r"(?<!\\)\|", body)]


def is_separator(line: str) -> bool:
    return bool(re.match(r"^\s*\|?\s*:?-{3,}:?\s*(\|\s*:?-{3,}:?\s*)*\|?\s*$", line))


def split_items(value: str) -> list[tuple[int, str]]:
    """Split a relation value at top-level commas; returns (offset, item)."""
    items, depth, start = [], 0, 0
    for i, ch in enumerate(value):
        if ch in "([":
            depth += 1
        elif ch in ")]":
            depth = max(0, depth - 1)
        elif ch == "," and depth == 0:
            items.append((start, value[start:i]))
            start = i + 1
    items.append((start, value[start:]))
    out = []
    for offset, item in items:
        lead = len(item) - len(item.lstrip())
        if item.strip():
            out.append((offset + lead, item.strip()))
    return out


# --------------------------------------------------------------------------
# Parsing

class Parser:
    def __init__(self, graph: Graph, files: dict[str, str], repo_files: set[str]):
        self.g = graph
        self.files = files
        self.repo_files = repo_files

    def run(self):
        for path in sorted(self.files):
            parts = path.split("/")
            if len(parts) >= 5 and parts[2] == "devices":
                self.g.devices.add(parts[3])
        for path in sorted(self.files):
            self.parse_file(path)

    @staticmethod
    def device_of(path: str) -> str | None:
        parts = path.split("/")
        if len(parts) >= 5 and parts[2] == "devices":
            return parts[3]
        return None

    def add_node(self, node: Node):
        existing = self.g.nodes.get(node.id)
        if existing is not None and not existing.external:
            self.g.error(node.file, node.line, "duplicate-id",
                         f"{node.id} is defined twice (first at {existing.file}:{existing.line}). "
                         "Fix: IDs are unique and never reused; give this record the next free number.")
            return
        self.g.nodes[node.id] = node

    def parse_file(self, path: str):
        text = self.files[path].replace("\r\n", "\n").replace("\r", "\n")
        lines = text.split("\n")
        mask = code_mask(lines)
        name = path.rsplit("/", 1)[-1]
        device = self.device_of(path)
        owner = [None] * (len(lines) + 2)      # line number -> node id holding it
        field_lines: dict[int, tuple[str, str]] = {}

        # Entries: level-2 headings with an ID (or a release / stage-plan heading).
        headings = [(i + 1, m) for i, line in enumerate(lines)
                    if not mask[i] and (m := HEADING_RE.match(line))]
        for index, (lineno, m) in enumerate(headings):
            level, title = len(m[1]), m[2]
            node = None
            if level == 2 and (em := ENTRY_HEADING_RE.match(lines[lineno - 1])):
                node = self.entry_node(path, name, device, em[1], em[2], lineno)
            elif level == 2 and name == "JOURNAL.md":
                self.g.error(path, lineno, "journal-heading",
                             f"level-2 heading '{title}' in a journal is not an entry. "
                             "Fix: every '## ' heading in JOURNAL.md is '## W-nnn: <title>'; use '###' inside an entry.")
            elif level == 2 and name == "TESTS.md" and (sm := re.match(r"^Stage (\d+):\s*(.*)$", title)):
                node = Node(f"{device}/stage-{sm[1]}", "stage-plan", device, sm[2], path, lineno)
            elif level == 1 and re.match(r"^RELEASE-.+\.md$", name) and device and (
                    rm := re.match(r"^Release (.+?):\s*(.*)$", title)):
                node = Node(f"{device}/{name[:-3]}", "release", device, f"{rm[1]}: {rm[2]}", path, lineno)
            if node is None:
                continue
            end = len(lines)
            for later_line, later in headings[index + 1:]:
                if len(later[1]) <= level:
                    end = later_line - 1
                    break
            node.end = end
            for n in range(lineno, end + 1):
                owner[n] = node.id
                if not mask[n - 1] and HEADING_RE.match(lines[n - 1]) and \
                        lines[n - 1].strip().lower() == "### later findings":
                    node.later_start = n
            node.fields = self.read_fields(path, lines, mask, lineno, field_lines)
            self.add_node(node)
            if node.kind == "journal-entry":
                self.g.journals.setdefault(path, []).append(node.id)

        # Rows: tables in device files whose first column is ID (or Net in a pin map).
        if device and name in ROW_TABLES:
            self.parse_tables(path, name, device, lines, mask, owner)
        if name == "LESSONS.md" and device is None:
            self.parse_lesson_index(path, lines, mask)

        # References and mentions.
        self.scan_references(path, device, lines, mask, owner, field_lines)

    def entry_node(self, path, name, device, ident, title, lineno) -> Node | None:
        prefix = ident.split("-")[0]
        if name == "JOURNAL.md":
            if prefix != "W" or not device:
                self.g.error(path, lineno, "journal-heading",
                             f"journal entry heading uses {ident}. Fix: journal entries are '## W-nnn: <title>' "
                             "in a device folder.")
                return None
            return Node(f"{device}/{ident}", "journal-entry", device, title, path, lineno)
        if name == "LESSONS.md" and device is None:
            if prefix != "L":
                self.g.error(path, lineno, "lesson-heading",
                             f"heading {ident} in LESSONS.md is not a lesson. Fix: lessons are '## L-nn: <title>'.")
                return None
            return Node(ident, "lesson", None, title, path, lineno)
        return None

    def read_fields(self, path, lines, mask, heading_line, field_lines) -> dict:
        fields: dict[str, str] = {}
        n = heading_line + 1
        while n <= len(lines) and not lines[n - 1].strip():
            n += 1
        while n <= len(lines) and not mask[n - 1]:
            line = lines[n - 1]
            m = FIELD_RE.match(line) or FIELD_EMPTY_RE.match(line)
            if not m:
                break
            key = m[1]
            value = m[2].strip() if m.lastindex and m.lastindex >= 2 else ""
            start = n
            while n < len(lines) and lines[n].strip() and re.match(r"^\s+\S", lines[n]) and not mask[n]:
                n += 1
                value = (value + " " + lines[n - 1].strip()).strip()
            if key in fields:
                self.g.error(path, start, "duplicate-field",
                             f"field '{key}' appears twice. Fix: keep one '- {key}:' line.")
            fields[key] = value
            field_lines[start] = (key, value)
            for extra in range(start + 1, n + 1):
                field_lines[extra] = (key, None)
            n += 1
        return fields

    def parse_tables(self, path, name, device, lines, mask, owner):
        kind, prefix, template_header, optional = ROW_TABLES[name]
        i = 0
        while i < len(lines) - 1:
            if mask[i] or not lines[i].lstrip().startswith("|") or not is_separator(lines[i + 1]):
                i += 1
                continue
            header = split_cells(lines[i])
            first = header[0]
            is_record = (first == "ID" and prefix != "pin") or (first == "Net" and prefix == "pin")
            j = i + 2
            while j < len(lines) and lines[j].lstrip().startswith("|") and not mask[j]:
                j += 1
            if not is_record:
                i = j
                continue
            if template_header is not None and header != template_header:
                self.g.error(path, i + 1, "table-header",
                             f"table header differs from the template: {' | '.join(header)}. "
                             f"Fix: use exactly '| {' | '.join(template_header)} |' "
                             f"(templates/{kind if kind != 'risk' else 'premortem'}-row.md).")
            for r in range(i + 2, j):
                lineno = r + 1
                cells = split_cells(lines[r])
                if len(cells) != len(header):
                    self.g.error(path, lineno, "table-row",
                                 f"row has {len(cells)} cells but the header has {len(header)}. "
                                 "Fix: one cell per column; write '|' inside a cell as '\\|'.")
                cells += [""] * (len(header) - len(cells))
                key = strip_code_spans(cells[0]).strip() if prefix != "pin" else cells[0].strip()
                fields = dict(zip(header, cells))
                if prefix == "pin":
                    node = Node(f"{device}/{key}", "pin", device, fields.get("Function", ""), path, lineno, fields)
                else:
                    if not ID_FULL.match(key) or key.split("-")[0] != prefix:
                        self.g.error(path, lineno, "row-id",
                                     f"first cell '{cells[0]}' is not a {prefix}-ID. "
                                     f"Fix: rows in {name} start with an ID like {prefix}-{'nnn' if prefix == 'I' else 'nn'}.")
                        continue
                    node_id = key if prefix == "I" else f"{device}/{key}"
                    title_col = header[1] if len(header) > 1 else ""
                    node = Node(node_id, kind, device, fields.get(title_col, ""), path, lineno, fields)
                node.end = lineno
                for column, value in fields.items():
                    if column in optional:
                        continue
                    if not value.strip():
                        self.g.error(path, lineno, "empty-field",
                                     f"{node.id}: column '{column}' is empty. "
                                     "Fix: fill it; write 'unknown' if not known, or 'none (<reason>)' if it does not apply.")
                    elif PLACEHOLDER_RE.search(value):
                        self.g.error(path, lineno, "placeholder",
                                     f"{node.id}: column '{column}' still holds a template placeholder ('{value}'). "
                                     "Fix: replace it with the real value or 'unknown'.")
                self.check_row_values(path, lineno, node)
                owner[lineno] = node.id
                self.add_node(node)
            i = j

    def check_row_values(self, path, lineno, node: Node):
        f = node.fields
        if node.kind == "pin":
            status = f.get("Status", "").strip()
            if status and status not in PIN_STATUS:
                self.g.error(path, lineno, "bad-value",
                             f"{node.id}: status '{status}' is not one of {', '.join(PIN_STATUS)}. "
                             "Fix: use one of those exactly (templates/pin-map-row.md).")
            if status == "Verified on hardware":
                evidence = f.get("Evidence", "")
                if not (re.search(r"\bW-\d{3,}", evidence) and re.search(r"\bT-\d{2,}", evidence)):
                    self.g.error(path, lineno, "pin-evidence",
                                 f"{node.id} is Verified on hardware without a run record. "
                                 "Fix: Evidence names the journal entry and test step, 'W-nnn, T-nn: <what was seen>'.")
        elif node.kind == "risk":
            if f.get("Severity", "").strip() and f["Severity"].strip() not in SEVERITY:
                self.g.error(path, lineno, "bad-value",
                             f"{node.id}: severity '{f['Severity']}' is not High, Medium or Low. Fix: use one word.")
            status = f.get("Status", "").strip()
            if status and status.split(" ")[0].split("(")[0] not in RISK_STATUS:
                self.g.error(path, lineno, "bad-value",
                             f"{node.id}: status '{status}' must start with open, prevented, happened or retired. "
                             "Fix: see templates/premortem-row.md.")

    def parse_lesson_index(self, path, lines, mask):
        for i in range(len(lines) - 1):
            if mask[i] or not lines[i].lstrip().startswith("|") or not is_separator(lines[i + 1]):
                continue
            if split_cells(lines[i])[0] != "ID":
                continue
            j = i + 2
            while j < len(lines) and lines[j].lstrip().startswith("|"):
                key = split_cells(lines[j])[0]
                if ID_FULL.match(key) and key.startswith("L-"):
                    if key in self.g.lesson_index:
                        self.g.error(path, j + 1, "lesson-index",
                                     f"{key} is listed twice in the index. Fix: one index row per lesson.")
                    self.g.lesson_index[key] = j + 1
                j += 1

    # ---- references -----------------------------------------------------

    def scan_references(self, path, device, lines, mask, owner, field_lines):
        n = 0
        while n < len(lines):
            lineno = n + 1
            line = lines[n]
            if mask[n] or not line.strip():
                n += 1
                continue
            src = owner[lineno] or f"file:{path}"
            if lineno in field_lines:
                key, _ = field_lines[lineno]
                end = lineno
                while end + 1 in field_lines and field_lines[end + 1][1] is None:
                    end += 1
                segs = [(k, lines[k - 1]) for k in range(lineno, end + 1)]
                text = "\n".join(s for _, s in segs)
                m = FIELD_RE.match(segs[0][1]) or FIELD_EMPTY_RE.match(segs[0][1])
                if key in FIELD_ONLY_RELATIONS:
                    value_start = len(m[0]) - len(m[2]) if m.lastindex and m.lastindex >= 2 else len(segs[0][1])
                    self.scan_unit(path, device, src, segs, strict=True, forced=(key, value_start))
                elif key in RELATIONS:
                    self.scan_unit(path, device, src, segs, strict=True)
                else:
                    self.scan_unit(path, device, src, segs, strict=False)
                n = end
                continue
            if line.lstrip().startswith("|"):
                if not is_separator(line):
                    # Each cell is its own unit; ';' also separates relations.
                    for cell in re.finditer(r"(?:\\\||[^|])+", line):
                        text = strip_code_spans(cell[0])
                        if text.strip():
                            self.scan_text(path, device, src, text, [(lineno, cell.start())], strict=True)
                n += 1
                continue
            if HEADING_RE.match(line):
                self.scan_unit(path, device, src, [(lineno, line)], strict=False)
                n += 1
                continue
            # Paragraph or list item with its continuation lines.
            end = n
            while end + 1 < len(lines) and lines[end + 1].strip() and not mask[end + 1] \
                    and not lines[end + 1].lstrip().startswith("|") \
                    and not HEADING_RE.match(lines[end + 1]) \
                    and not re.match(r"^\s{0,3}([-*+]|\d+\.)\s", lines[end + 1]) \
                    and (end + 2) not in field_lines:
                end += 1
            self.scan_unit(path, device, src, [(k + 1, lines[k]) for k in range(n, end + 1)], strict=False)
            n = end + 1

    def scan_unit(self, path, device, src, segs, strict, forced=None):
        text = "\n".join(strip_code_spans(s) for _, s in segs)
        starts, offset = [], 0
        for lineno, s in segs:
            starts.append((offset, lineno))
            offset += len(s) + 1
        self.scan_text(path, device, src, text, None, strict, forced, starts)

    def scan_text(self, path, device, src, text, cell_pos, strict, forced=None, starts=None):
        def line_at(offset):
            if starts is None:
                return cell_pos[0][0]
            line = starts[0][1]
            for start, lineno in starts:
                if start <= offset:
                    line = lineno
            return line

        typed_spans = []
        relations = []
        if forced is not None:
            relations.append((forced[0], forced[1], len(text)))
        for m in REL_RE.finditer(text):
            relations.append((m[1], m.end(), None))
        relations.sort(key=lambda r: r[1])
        for index, (relation, start, end) in enumerate(relations):
            if end is None:
                end = len(text)
                if index + 1 < len(relations):
                    nxt = relations[index + 1][1]
                    end = text.rfind(relations[index + 1][0], start, nxt)
                    end = end if end >= start else nxt
                semi = text.find(";", start, end)
                if semi >= 0:
                    end = semi
            value = text[start:end]
            typed_spans.append((start, end))
            for item_offset, item in split_items(value):
                self.typed_item(path, device, src, relation, item, line_at(start + item_offset), strict)

        for m in DEVICE_ID_RE.finditer(text):
            if any(a <= m.start() < b for a, b in typed_spans):
                continue
            target = f"{m[1]}/{m[2]}"
            self.g.edges.append(Edge(src, target, "mention", False, path, line_at(m.start()), m[0], m[2][0]))
        for m in ID_RE.finditer(text):
            if any(a <= m.start() < b for a, b in typed_spans):
                continue
            if m.start() > 0 and text[m.start() - 1] == "/":
                continue
            ident = m[1]
            prefix = ident.split("-")[0]
            lineno = line_at(m.start())
            if prefix in PER_DEVICE:
                if device is None:
                    self.g.error(path, lineno, "device-prefix",
                                 f"{ident} is a per-device ID mentioned outside a device folder. "
                                 f"Fix: write it with its device folder, for example <device>/{ident}.")
                    continue
                target = f"{device}/{ident}"
            else:
                target = ident
            if target == src:
                continue
            self.g.edges.append(Edge(src, target, "mention", False, path, lineno, ident, prefix))

    def typed_item(self, path, device, src, relation, item, lineno, strict):
        allowed = RELATIONS[relation]
        token = re.split(r"[\s()\[\];]", item, maxsplit=1)[0].rstrip(".;:")
        kind, target = None, None
        dm = re.match(r"^([a-z0-9][a-z0-9-]*)/(.+)$", token)
        if relation == "pin":
            net, dev = token, device
            if dm and dm[1] in self.g.devices:
                dev, net = dm[1], dm[2]
            if not strict and "_" not in net:
                kind = "text"
            elif dev is None:
                self.g.error(path, lineno, "device-prefix",
                             f"pin: {token} is outside a device folder. Fix: write pin: <device>/{token}.")
                return
            else:
                kind, target = "pin", f"{dev}/{net}"
        elif dm and ID_FULL.match(dm[2]) and dm[2].split("-")[0] in PER_DEVICE:
            kind, target = dm[2].split("-")[0], token
            if dm[1] not in self.g.devices:
                self.g.error(path, lineno, "unknown-device",
                             f"{relation}: {token} names device folder '{dm[1]}', which does not exist. "
                             f"Fix: use one of {', '.join(sorted(self.g.devices)) or '(none)'}.")
                return
        elif ID_FULL.match(token):
            kind = token.split("-")[0]
            if kind in PER_DEVICE:
                if device is None:
                    self.g.error(path, lineno, "device-prefix",
                                 f"{relation}: {token} is a per-device ID used outside a device folder. "
                                 f"Fix: write {relation}: <device>/{token}.")
                    return
                target = f"{device}/{token}"
            else:
                target = token
        elif GITHUB_RE.match(token):
            kind, target = "github", token
        elif COMMIT_RE.match(token) and "commit" in allowed:
            kind, target = "commit", f"commit:{token}"
        else:
            loose = LOOSE_ID.match(token)
            if loose:
                width = {"W": 3, "I": 3, "D": 3, "ADR": 4}.get(loose[1], 2)
                self.g.error(path, lineno, "malformed-id",
                             f"{relation}: '{token}' is not a valid ID. "
                             f"Fix: {loose[1]}- IDs have at least {width} digits ({loose[1]}-{loose[2].zfill(width)}).")
                return
            if relation == "commit" and re.match(r"^[0-9a-fA-F]+$", token):
                self.g.error(path, lineno, "malformed-id",
                             f"commit: '{token}' is not 7 to 40 lowercase hex digits. Fix: copy the hash from git log.")
                return
            kind = "text"
        if kind == "text":
            if strict and "text" not in allowed and PLACEHOLDER_RE.search(item) is None:
                self.g.error(path, lineno, "wrong-kind",
                             f"{relation}: '{item}' is not an ID. Fix: {relation} takes "
                             f"{', '.join(sorted(k for k in allowed if k != 'text'))}.")
                return
            if PLACEHOLDER_RE.search(item):
                self.g.error(path, lineno, "placeholder",
                             f"{relation}: '{item}' is a template placeholder. Fix: write the real ID.")
                return
            self.g.edges.append(Edge(src, None, relation, True, path, lineno, " ".join(item.split()), "text"))
            return
        if kind not in allowed:
            self.g.error(path, lineno, "wrong-kind",
                         f"{relation}: {token} is a {kind} reference. Fix: {relation} takes "
                         f"{', '.join(sorted(k for k in allowed if k != 'text'))} (README, References).")
            return
        self.g.edges.append(Edge(src, target, relation, True, path, lineno, " ".join(item.split()), kind))


# --------------------------------------------------------------------------
# Checks

def portfolio_ids(portfolio: Path) -> tuple[set, set]:
    issues = set(re.findall(r"^\|\s*(I-\d{3,})\s*\|", (portfolio / "ISSUES.md").read_text(encoding="utf-8"), re.M))
    decisions = set(re.findall(r"^\|\s*(D-\d{3,})\s*\|", (portfolio / "DECISIONS.md").read_text(encoding="utf-8"), re.M))
    return issues, decisions


def check_graph(g: Graph, repo_files: set[str], portfolio: Path | None):
    issues = decisions = None
    if portfolio is not None:
        issues, decisions = portfolio_ids(portfolio)

    # Required fields of entries.
    for node in list(g.nodes.values()):
        required = ENTRY_FIELDS.get(node.kind)
        if required is None:
            continue
        for key in required:
            if key not in node.fields:
                g.error(node.file, node.line, "missing-field",
                        f"{node.id} has no '- {key}:' field. Fix: add it in the field list under the heading; "
                        "write 'unknown' or 'none (<reason>)' rather than leaving it out.")
            elif not node.fields[key].strip():
                g.error(node.file, node.line, "empty-field",
                        f"{node.id}: field '{key}' is empty. Fix: write the value, 'unknown', or 'none (<reason>)'.")
        if node.kind == "lesson" and "date" not in node.fields and "playbook" not in node.fields:
            g.error(node.file, node.line, "missing-field",
                    f"{node.id} has neither '- date:' nor '- playbook:'. Fix: add '- date: YYYY-MM-DD' (new lessons).")
        for key, value in node.fields.items():
            if PLACEHOLDER_RE.search(value):
                g.error(node.file, node.line, "placeholder",
                        f"{node.id}: field '{key}' still holds a template placeholder ('{value}'). Fix: write the real value.")
        for key in ("date", "written"):
            value = node.fields.get(key, "").strip()
            if value and value != "unknown" and not PLACEHOLDER_RE.search(value):
                m = re.match(r"^(\d{4})-(\d{2})-(\d{2})\b", value)
                valid = False
                if m:
                    try:
                        date(int(m[1]), int(m[2]), int(m[3]))
                        valid = True
                    except ValueError:
                        pass
                if not valid:
                    g.error(node.file, node.line, "bad-value",
                            f"{node.id}: {key} '{value}' is not a date. Fix: write YYYY-MM-DD or 'unknown'.")
        if node.kind == "release" and not re.match(r"^[0-9a-f]{40}$", node.fields.get("commit", "").strip()) \
                and node.fields.get("commit", "").strip() not in ("", "unknown"):
            g.error(node.file, node.line, "bad-value",
                    f"{node.id}: commit must be the full 40-hex commit. Fix: copy it from git log.")

    # Journal entry order: W numbers increase down the file.
    for path, ids in g.journals.items():
        numbers = [int(i.rsplit("-", 1)[1]) for i in ids]
        for a, b, ident in zip(numbers, numbers[1:], ids[1:]):
            if b <= a:
                node = g.nodes[ident]
                g.error(node.file, node.line, "journal-order",
                        f"{ident} comes after W-{a:03d}. Fix: append new entries at the end with the next number.")

    # Lessons index matches the entries.
    lessons = {n.id: n for n in g.nodes.values() if n.kind == "lesson"}
    if lessons or g.lesson_index:
        lesson_file = next(iter(lessons.values())).file if lessons else f"{RECORDS}/LESSONS.md"
        for ident, node in lessons.items():
            if ident not in g.lesson_index:
                g.error(node.file, node.line, "lesson-index",
                        f"{ident} has no row in the LESSONS.md index. Fix: add '| {ident} | — | <short title> | <source> |'.")
        for ident, line in g.lesson_index.items():
            if ident not in lessons:
                g.error(lesson_file, line, "lesson-index",
                        f"index row {ident} has no '## {ident}: <title>' entry. Fix: add the entry or remove the row.")

    # Typed references resolve.
    externals = {}
    for e in g.edges:
        if e.to is None or e.kind == "text":
            continue
        if e.kind in ("W", "R", "M", "T", "L", "pin"):
            if e.to not in g.nodes:
                if e.typed:
                    where = "LESSONS.md" if e.kind == "L" else f"devices/{e.to.split('/')[0]}/"
                    g.error(e.file, e.line, "unknown-id",
                            f"{e.relation}: {e.text.split()[0]} names {e.to}, which is not defined. "
                            f"Fix: correct the ID, or add the record in {where}.")
                continue
            if e.relation == "corrects":
                src_node = g.nodes.get(e.src)
                if src_node is None or src_node.kind != "journal-entry":
                    g.error(e.file, e.line, "wrong-kind",
                            f"corrects: {e.text.split()[0]} is on {e.src}, which is not a journal entry. "
                            "Fix: a correction is a new journal entry with '- corrects: W-nnn'; remove it here.")
                elif int(e.to.rsplit("-", 1)[1]) >= int(e.src.rsplit("-", 1)[1]):
                    g.error(e.file, e.line, "bad-reference",
                            f"{e.src} corrects {e.to}, which is not earlier. Fix: corrects names an earlier entry.")
        elif e.kind == "I":
            if e.to in g.nodes:
                continue
            if e.typed and issues is not None and e.to not in issues:
                g.error(e.file, e.line, "unknown-id",
                        f"{e.relation}: {e.to} is not in Portfolio ISSUES.md. Fix: open the issue there first, or correct the number.")
            externals.setdefault(e.to, ("issue", None if issues is None else e.to in issues))
        elif e.kind == "D":
            if e.typed and decisions is not None and e.to not in decisions:
                g.error(e.file, e.line, "unknown-id",
                        f"{e.relation}: {e.to} is not in Portfolio DECISIONS.md. Fix: correct the number.")
            externals.setdefault(e.to, ("decision", None if decisions is None else e.to in decisions))
        elif e.kind == "ADR":
            number = e.to.split("-")[1]
            found = any(re.match(rf"^docs/decisions/{number}-.*\.md$", f) for f in repo_files)
            if e.typed and not found:
                g.error(e.file, e.line, "unknown-id",
                        f"{e.relation}: {e.to} has no file docs/decisions/{number}-*.md. Fix: correct the number.")
            externals.setdefault(e.to, ("adr", found))
        elif e.kind == "github":
            externals.setdefault(e.to, ("github", None))
        elif e.kind == "commit":
            externals.setdefault(e.to, ("commit", None))
    for ident, (kind, _exists) in externals.items():
        if ident not in g.nodes:
            g.nodes[ident] = Node(ident, kind, None, "", None, None, {}, external=True)

    # Problem rows exist in the Portfolio.
    if issues is not None:
        for node in g.nodes.values():
            if node.kind == "problem" and node.id not in issues:
                g.error(node.file, node.line, "unknown-id",
                        f"{node.id} is a problem row but not in Portfolio ISSUES.md. Fix: open it there first (templates/problem-row.md).")

    # A risk that happened names the problem it became (templates/premortem-row.md, I-218).
    for node in g.nodes.values():
        if node.kind != "risk":
            continue
        status = node.fields.get("Status", "").strip()
        if not status.startswith("happened"):
            continue
        named = re.findall(r"\bI-\d{3,}\b", status)
        if not named:
            g.error(node.file, node.line, "risk-happened",
                    f"{node.id}: status '{status}' names no problem. "
                    "Fix: write 'happened (I-nnn)' with the Portfolio issue, then any note after it.")
        elif issues is not None:
            for ident in named:
                if ident not in issues:
                    g.error(node.file, node.line, "unknown-id",
                            f"{node.id}: status names {ident}, which is not in Portfolio ISSUES.md. "
                            "Fix: open the issue there first, or correct the number.")

    # caused-by <-> causes (D-248).
    out: dict[str, list[Edge]] = {}
    for e in g.edges:
        out.setdefault(e.src, []).append(e)

    def related_issues(node_id):
        return {e.to for e in out.get(node_id, []) if e.kind == "I" and e.to}

    def back_name(node_id):
        """The ID to write in the earlier record's causes: line."""
        node = g.nodes[node_id]
        if node.kind == "journal-entry":
            issues_here = sorted(related_issues(node_id))
            return issues_here[0] if issues_here else node_id.split("/")[-1]
        return node_id

    for e in g.edges:
        if e.relation != "caused-by" or not e.typed:
            continue
        src_node = g.nodes.get(e.src)
        if src_node is None or src_node.kind not in CAUSED_BY_KINDS:
            what = src_node.kind if src_node is not None else "text outside any record"
            g.error(e.file, e.line, "wrong-kind",
                    f"caused-by: {e.text.split()[0]} is on {e.src} ({what}). caused-by belongs on a journal entry, "
                    "a problem row or a lesson (D-248). Fix: record the problem as a PROBLEMS.md row with the "
                    "caused-by, and link it from here (for a risk: status 'happened (I-nnn)').")
            continue
        if e.to not in g.nodes or g.nodes[e.to].external:
            continue
        earlier = g.nodes[e.to]
        names = {e.src} | related_issues(e.src) | ({e.src} if e.src.startswith("I-") else set())
        back = {c.to for c in out.get(earlier.id, []) if c.relation == "causes"}
        if not names & back:
            label = e.src if not e.src.startswith("file:") else "this record"
            if earlier.kind == "journal-entry":
                where = (f"under {earlier.id}'s '### Later findings' ({earlier.file}:{earlier.later_start or earlier.line}) "
                         f"add '- YYYY-MM-DD causes: {back_name(e.src)}'")
            else:
                where = f"add 'causes: {back_name(e.src)}' to {earlier.id}'s Links ({earlier.file}:{earlier.line})"
            g.error(e.file, e.line, "missing-backref",
                    f"{label} says caused-by: {earlier.id}, but {earlier.id} has no causes: back-reference to it (D-248). "
                    f"Fix: {where}.")
    for e in g.edges:
        if e.relation != "causes" or not e.typed:
            continue
        src = g.nodes.get(e.src)
        if src is not None and src.kind == "journal-entry":
            in_later = src.later_start is not None and e.line > src.later_start
            if not in_later:
                g.error(e.file, e.line, "causes-placement",
                        f"causes: in {src.id} is outside its '### Later findings' section. "
                        "Fix: add it there as a dated line, '- YYYY-MM-DD causes: I-nnn'.")
        target = g.nodes.get(e.to) if e.to else None
        if target is None or target.external:
            continue
        caused = {c.to for c in out.get(target.id, []) if c.relation == "caused-by"}
        if e.src not in caused:
            g.error(e.file, e.line, "missing-forward",
                    f"{e.src} says causes: {target.id}, but {target.id} ({target.file}:{target.line}) has no caused-by: {e.src}. "
                    f"Fix: add 'caused-by: {e.src}' to {target.id}'s {'Links' if target.kind != 'journal-entry' else 'Back-references'}.")


# --------------------------------------------------------------------------
# Comparison with the pull request base

def git(root: Path, *args) -> str:
    result = subprocess.run(["git", "-C", str(root), "--no-optional-locks", *args],
                            capture_output=True, text=True, encoding="utf-8", errors="replace")
    if result.returncode != 0:
        raise RuntimeError(result.stderr.strip() or f"git {' '.join(args)} failed")
    return result.stdout


def entry_blocks(text: str) -> list[tuple[str, int, list[str], list[str]]]:
    """Journal entries as (W id, heading line, main lines, later-findings lines)."""
    lines = text.replace("\r\n", "\n").split("\n")
    mask = code_mask(lines)
    starts = [(i, m[1]) for i, line in enumerate(lines)
              if not mask[i] and (m := ENTRY_HEADING_RE.match(line))]
    blocks = []
    for index, (start, ident) in enumerate(starts):
        end = len(lines)
        for j in range(start + 1, len(lines)):
            if not mask[j] and re.match(r"^#{1,2}\s", lines[j]):
                end = j
                break
        body = [l.rstrip() for l in lines[start:end]]
        later = next((k for k, l in enumerate(body) if l.strip().lower() == "### later findings"), None)
        main = body if later is None else body[:later]
        rest = [] if later is None else [l for l in body[later + 1:] if l.strip()]
        while main and not main[-1].strip():
            main.pop()
        blocks.append((ident, start + 1, main, rest))
    return blocks


def check_against_base(g: Graph, root: Path, base: str, current_files: dict, base_files: dict, base_graph: Graph):
    # IDs are never removed or renumbered.
    for ident, node in base_graph.nodes.items():
        if node.external or node.kind == "stage-plan":
            continue
        if ident not in g.nodes:
            path = node.file if node.file in current_files else f"{RECORDS}"
            g.error(path, 1 if path == RECORDS else 1, "removed-id",
                    f"{ident} ({node.kind}) existed at {base[:12]} ({node.file}:{node.line}) and is gone. "
                    "Fix: IDs are never removed or reused; restore it and correct it with a new record.")
    # Journals are append-only.
    for path, old_text in base_files.items():
        if not path.endswith("/JOURNAL.md"):
            continue
        if path not in current_files:
            g.error(path, 1, "journal-edit", f"{path} existed at {base[:12]} and was deleted. Fix: restore it; journals are append-only.")
            continue
        old_blocks = entry_blocks(old_text)
        new_blocks = entry_blocks(current_files[path])
        new_by_id = {b[0]: b for b in new_blocks}
        order = [b[0] for b in new_blocks]
        for position, (ident, _line, main, later) in enumerate(old_blocks):
            new = new_by_id.get(ident)
            if new is None:
                continue  # reported as removed-id
            if order.index(ident) != position:
                g.error(path, new[1], "journal-order",
                        f"{ident} moved from position {position + 1} to {order.index(ident) + 1}. "
                        "Fix: keep earlier entries where they are; append new entries at the end.")
            if new[2] != main:
                diff_at = next((k for k, (a, b) in enumerate(zip(main, new[2])) if a != b), min(len(main), len(new[2])))
                g.error(path, new[1] + diff_at, "journal-edit",
                        f"{ident} was changed outside its 'Later findings' section (first difference at this line). "
                        f"Fix: revert the change; to correct {ident}, add a new entry with '- corrects: {ident}', "
                        "or add a dated line under its '### Later findings'.")
            new_later = new[3]
            if new_later[:len(later)] != later:
                g.error(path, new[1], "journal-edit",
                        f"{ident}: existing 'Later findings' lines were changed or removed. Fix: only add new dated lines after them.")
            else:
                for added in new_later[len(later):]:
                    if not DATED_LINE_RE.match(added):
                        g.error(path, new[1], "journal-edit",
                                f"{ident}: new 'Later findings' line '{added.strip()}' is not dated. "
                                "Fix: write '- YYYY-MM-DD <finding>', for example '- 2026-12-20 causes: I-230'.")
        old_ids = {b[0] for b in old_blocks}
        seen_new = False
        for ident, line, _m, _l in new_blocks:
            if ident not in old_ids:
                seen_new = True
            elif seen_new:
                g.error(path, line, "journal-order",
                        f"a new entry was inserted before {ident}. Fix: append new entries at the end of the journal.")
                break


# --------------------------------------------------------------------------
# Loading

def record_paths(paths) -> list[str]:
    out = []
    for p in paths:
        p = p.replace("\\", "/")
        if not p.startswith(RECORDS + "/") or not p.endswith(".md"):
            continue
        rel = p[len(RECORDS) + 1:]
        if rel == "README.md" or rel.startswith("templates/"):
            continue
        out.append(p)
    return sorted(out)


def load_current(root: Path) -> tuple[dict, set]:
    base = root / RECORDS
    files = {}
    if base.is_dir():
        for p in base.rglob("*.md"):
            rel = p.relative_to(root).as_posix()
            files[rel] = p.read_text(encoding="utf-8")
    decisions = root / "docs" / "decisions"
    repo_files = set()
    if decisions.is_dir():
        repo_files = {p.relative_to(root).as_posix() for p in decisions.glob("*.md")}
    return {k: files[k] for k in record_paths(files)}, repo_files


def load_base(root: Path, base: str) -> dict:
    listing = git(root, "ls-tree", "-r", "--name-only", base, "--", RECORDS).splitlines()
    return {p: git(root, "show", f"{base}:{p}") for p in record_paths(listing)}


def build(files: dict, repo_files: set, portfolio: Path | None = None, check: bool = True) -> Graph:
    g = Graph()
    Parser(g, files, repo_files).run()
    if check:
        check_graph(g, repo_files, portfolio)
    return g


def run(root: Path, base: str | None = None, portfolio: Path | None = None, history: bool = False) -> Graph:
    """Check the records. history (needs a base): also check what this change adds
    against Git: commit hashes newly named in the records exist, and the trailers of
    the commits since the base match the records. Meant for a pull request; after a
    squash merge the branch commits are gone, so a push to main does not run it."""
    files, repo_files = load_current(root)
    g = build(files, repo_files, portfolio)
    if history and not base:
        g.error(RECORDS, 1, "base", "the history checks compare with a base revision. Fix: pass --base with --history.")
        return g
    if base:
        try:
            base_files = load_base(root, base)
        except RuntimeError as exc:
            g.error(RECORDS, 1, "base", f"cannot read the base revision {base}: {exc}. "
                    "Fix: fetch the base (actions/checkout with fetch-depth: 0) or pass a valid --base.")
            return g
        base_graph = build(base_files, repo_files, None, check=False)
        check_against_base(g, root, base, files, base_files, base_graph)
        if history:
            check_commits_exist(g, root, base_graph)
            check_trailers(g, root, base, portfolio)
            check_journaled(g, root, base, base_graph)
    return g


# --------------------------------------------------------------------------
# Checks against Git history (I-218)

# Commits that touch these paths belong to the Wio and need a Wio-Stage trailer
# (templates/commit-trailers.md).
WIO_DEVICE = "wio-tracker-l1-pro"
WIO_PATHS = ("firmware/targets/wio_tracker_l1_", f"{RECORDS}/devices/{WIO_DEVICE}/")
# Commits before this date were made before the trailer check existed; the
# missing-trailer rule starts here. Trailers that are present are always checked.
TRAILERS_REQUIRED_FROM = "2026-12-16"
TRAILER_KEYS = ("Refs", "Wio-Stage", "Journal")


def check_commits_exist(g: Graph, root: Path, base_graph: Graph):
    """A commit a record newly names (commits:, commit:, fixed-by:, caused-by:) is in this repository.

    Only references added since the base are checked: journal entries are append-only,
    and older entries may name commits that were squashed away or never pushed."""
    before = {(e.src, e.to) for e in base_graph.edges if e.kind == "commit"}
    refs = {}
    for e in g.edges:
        if e.kind == "commit" and e.to and (e.src, e.to) not in before:
            refs.setdefault(e.to.split(":", 1)[1], e)
    if not refs:
        return
    try:
        shallow = git(root, "rev-parse", "--is-shallow-repository").strip() == "true"
    except RuntimeError as exc:
        g.error(RECORDS, 1, "commit-history", f"cannot read Git history in {root}: {exc}. "
                "Fix: run the history checks inside the repository checkout.")
        return
    if shallow:
        g.error(RECORDS, 1, "commit-history",
                "the checkout is shallow, so commit hashes in the records cannot be checked. "
                "Fix: fetch the full history (actions/checkout with fetch-depth: 0, or git fetch --unshallow).")
        return
    hashes = sorted(refs)
    result = subprocess.run(["git", "-C", str(root), "--no-optional-locks", "cat-file", "--batch-check"],
                            input="".join(f"{h}^{{commit}}\n" for h in hashes),
                            capture_output=True, text=True, encoding="utf-8", errors="replace")
    answers = result.stdout.splitlines()
    if result.returncode != 0 or len(answers) != len(hashes):
        g.error(RECORDS, 1, "commit-history",
                f"git cat-file could not check the commit hashes: {result.stderr.strip() or 'no answer'}. "
                "Fix: run the checker inside the repository checkout with a working git.")
        return
    for h, answer in zip(hashes, answers):
        e = refs[h]
        if answer.endswith(" missing"):
            g.error(e.file, e.line, "unknown-commit",
                    f"commit {h} (in {e.relation}:) is not in this repository's history. "
                    "Fix: copy the hash from git log, or write the PR number if the commit was squashed away.")
        elif answer.endswith(" ambiguous"):
            g.error(e.file, e.line, "unknown-commit",
                    f"commit {h} (in {e.relation}:) matches more than one object. Fix: write more hex digits.")


def commit_trailers(root: Path, commit: str) -> dict[str, list[str]]:
    fmt = "%x1f".join(f"%(trailers:key={k},valueonly,separator=%x1e)" for k in TRAILER_KEYS)
    raw = git(root, "show", "-s", f"--format={fmt}", commit).rstrip("\n").split("\x1f")
    out = {}
    for key, value in zip(TRAILER_KEYS, raw):
        items = [i.strip() for part in value.split("\x1e") for i in part.split(",")]
        out[key] = [i for i in items if i]
    return out


def check_trailers(g: Graph, root: Path, base: str, portfolio: Path | None):
    """Trailers of the commits since the base agree with the records (templates/commit-trailers.md)."""
    try:
        log = git(root, "log", "--no-merges", "--format=%H %cs", f"{base}..HEAD").split("\n")
    except RuntimeError as exc:
        g.error(RECORDS, 1, "commit-history", f"cannot list the commits since {base}: {exc}. "
                "Fix: fetch the full history (fetch-depth: 0).")
        return
    issues = decisions = None
    if portfolio is not None:
        issues, decisions = portfolio_ids(portfolio)
    journaled = journaled_devices(root, g)
    for line in filter(None, log):
        commit, day = line.split(" ", 1)
        where = f"commit {commit[:12]}"
        files = git(root, "show", "--name-only", "--format=", commit).split("\n")
        devices = sorted({f.split("/")[3] for f in files if f.startswith(f"{RECORDS}/devices/") and f.count("/") >= 4})
        wio = any(f.startswith(WIO_PATHS) for f in files)
        if wio and WIO_DEVICE not in devices:
            devices.append(WIO_DEVICE)
        # A firmware target of a journaled device (hook config) also names its device.
        for f in files:
            d = _device_of_file(f, journaled)
            if d and d not in devices:
                devices.append(d)
        device = devices[0] if len(devices) == 1 else None
        t = commit_trailers(root, commit)

        stages = t["Wio-Stage"]
        if wio and not stages and day >= TRAILERS_REQUIRED_FROM:
            g.error(where, 1, "trailer",
                    f"{where} changes Wio firmware or Wio records but has no 'Wio-Stage:' trailer. "
                    "Fix: amend the commit message and add 'Wio-Stage: <1 to 8>' as a trailer (templates/commit-trailers.md).")
        for s in stages:
            if not re.fullmatch(r"[1-8]", s):
                g.error(where, 1, "trailer",
                        f"{where}: 'Wio-Stage: {s}' is not a stage. Fix: one number from 1 to 8 per stage.")
        if stages and not wio:
            g.error(where, 1, "trailer",
                    f"{where} has 'Wio-Stage:' but changes no Wio firmware or Wio records. Fix: remove the trailer.")

        for j in t["Journal"]:
            target = None
            dm = re.fullmatch(r"([a-z0-9][a-z0-9-]*)/(W-\d{3,})", j)
            if dm:
                target = j
            elif re.fullmatch(r"W-\d{3,}", j):
                if device is None:
                    g.error(where, 1, "trailer",
                            f"{where}: 'Journal: {j}' does not say which device's journal (the commit changes "
                            f"{len(devices)} device folders). Fix: write 'Journal: <device>/{j}'.")
                    continue
                target = f"{device}/{j}"
            else:
                g.error(where, 1, "trailer", f"{where}: 'Journal: {j}' is not a journal entry. Fix: write 'Journal: W-nnn'.")
                continue
            node = g.nodes.get(target)
            if node is None or node.kind != "journal-entry":
                g.error(where, 1, "trailer",
                        f"{where}: 'Journal: {j}' names {target}, which is not in the journal. "
                        "Fix: write the journal entry in this pull request, or correct the number.")
                continue
            numbers = set(re.findall(r"\b[1-8]\b", node.fields.get("stage", "")))
            if stages and numbers and target.startswith(WIO_DEVICE + "/") and not set(stages) & numbers:
                g.error(where, 1, "trailer",
                        f"{where}: 'Wio-Stage: {', '.join(stages)}' does not match {target}'s stage "
                        f"'{node.fields.get('stage')}'. Fix: use the stage of the session's journal entry.")

        for r in t["Refs"]:
            dm = re.fullmatch(r"([a-z0-9][a-z0-9-]*)/(.+)", r)
            ident = dm[2] if dm else r
            if not ID_FULL.match(ident):
                g.error(where, 1, "trailer", f"{where}: 'Refs: {r}' is not an ID. "
                        "Fix: Refs takes IDs such as I-201, R-08, L-36 or D-281, separated by commas.")
                continue
            kind = ident.split("-")[0]
            if kind in PER_DEVICE:
                dev = dm[1] if dm else device
                if dev is None:
                    continue  # no device to resolve against; the ID form is all that can be checked
                if f"{dev}/{ident}" not in g.nodes:
                    g.error(where, 1, "trailer", f"{where}: 'Refs: {r}' names {dev}/{ident}, which is not defined. "
                            f"Fix: correct the ID, or add the record in devices/{dev}/.")
            elif kind == "L" and ident not in g.nodes:
                g.error(where, 1, "trailer", f"{where}: 'Refs: {r}' is not in LESSONS.md. Fix: correct the number.")
            elif kind == "I" and issues is not None and ident not in issues:
                g.error(where, 1, "trailer", f"{where}: 'Refs: {r}' is not in Portfolio ISSUES.md. Fix: correct the number.")
            elif kind == "D" and decisions is not None and ident not in decisions:
                g.error(where, 1, "trailer", f"{where}: 'Refs: {r}' is not in Portfolio DECISIONS.md. Fix: correct the number.")


# --------------------------------------------------------------------------
# Every change to a journaled device is journaled (I-283, I-227)
#
# The Claude Code hooks ask for a journal entry before a session in the Trail
# checkout stops, but they do not run in a session started elsewhere (the
# workspace folder, Codex, a person). This check catches that work in the pull
# request instead: whoever made it and wherever they started.

# Device paths come from the hooks' own config (read here, never written), so the
# hooks and this check agree on what belongs to a device.
HOOK_CONFIG = ".claude/hooks/firmwright/config.json"
# Commits before this date were made before this check existed.
JOURNAL_REQUIRED_FROM = "2026-12-21"


def journaled_devices(root: Path, g: Graph) -> dict[str, tuple[str, list[str]]]:
    """device id -> (journal path, path patterns) for each device that keeps a journal."""
    out: dict[str, tuple[str, list[str]]] = {}
    try:
        cfg = json.loads((root / HOOK_CONFIG).read_text(encoding="utf-8"))
        for d in cfg.get("devices", []):
            if d.get("id") and d.get("journal"):
                out[d["id"]] = (d["journal"], list(d.get("paths", [])))
    except (OSError, ValueError):
        pass
    # A records folder with a journal is a journaled device even if the config does not list it.
    for node in g.nodes.values():
        if node.kind == "journal-entry" and node.device and node.device not in out:
            out[node.device] = (f"{RECORDS}/devices/{node.device}/JOURNAL.md", [f"{RECORDS}/devices/{node.device}"])
    for device, (journal, patterns) in out.items():
        folder = f"{RECORDS}/devices/{device}"
        if folder not in patterns:
            patterns.append(folder)
    return out


def _device_of_file(path: str, devices: dict[str, tuple[str, list[str]]]) -> str | None:
    low = path.lower()
    for device, (journal, patterns) in devices.items():
        if low == journal.lower():
            continue
        for p in patterns:
            p = p.lower().rstrip("/")
            if fnmatch.fnmatch(low, p) or fnmatch.fnmatch(low, p + "/*"):
                return device
    return None


def check_journaled(g: Graph, root: Path, base: str, base_graph: Graph):
    """A pull request that changes a journaled device's files adds a journal entry for
    that device, or its changing commit names an existing entry with a 'Journal:' trailer."""
    devices = journaled_devices(root, g)
    if not devices:
        return
    try:
        log = git(root, "log", "--no-merges", "--format=%H %cs", f"{base}..HEAD").split("\n")
    except RuntimeError as exc:
        g.error(RECORDS, 1, "commit-history", f"cannot list the commits since {base}: {exc}. "
                "Fix: fetch the full history (fetch-depth: 0).")
        return
    new_entries = {n.device for i, n in g.nodes.items()
                   if n.kind == "journal-entry" and not n.external and i not in base_graph.nodes}
    changed: dict[str, list[tuple[str, str]]] = {}  # device -> [(commit, first file)]
    named: set[str] = set()  # devices whose changing commit names an existing entry
    for line in filter(None, log):
        commit, day = line.split(" ", 1)
        if day < JOURNAL_REQUIRED_FROM:
            continue
        files = [f for f in git(root, "show", "--name-only", "--format=", commit).split("\n") if f]
        touched: dict[str, str] = {}
        for f in files:
            device = _device_of_file(f, devices)
            if device and device not in touched:
                touched[device] = f
        if not touched:
            continue
        for device, f in touched.items():
            changed.setdefault(device, []).append((commit, f))
        for j in commit_trailers(root, commit)["Journal"]:
            m = re.fullmatch(r"(?:([a-z0-9][a-z0-9.-]*)/)?(W-\d{3,})", j)
            if not m:
                continue
            device = m[1] or (next(iter(touched)) if len(touched) == 1 else None)
            node = g.nodes.get(f"{device}/{m[2]}") if device else None
            if node is not None and node.kind == "journal-entry":
                named.add(device)
    for device, commits in sorted(changed.items()):
        if device in new_entries or device in named:
            continue
        commit, f = commits[0]
        journal = devices[device][0]
        g.error(journal, 1, "journal-missing",
                f"commit {commit[:12]} changes {device} ({f}) but this pull request adds no entry to {journal} "
                "and no changing commit names one with a 'Journal:' trailer. Every step on a device is journaled "
                "(D-248, I-283), wherever the session started. "
                "Fix: append a W-nnn entry from templates/journal-entry.md for the session that made the change, "
                "or add 'Journal: W-nnn' to the commit if an existing entry already covers it.")


def default_out() -> Path:
    if os.environ.get("CI") or os.environ.get("GITHUB_ACTIONS"):
        return Path(os.environ.get("RUNNER_TEMP") or tempfile.gettempdir()) / "firmwright" / "graph.json"
    if DEFAULT_LOCAL_OUT.parent.parent.is_dir():
        return DEFAULT_LOCAL_OUT
    return Path(tempfile.gettempdir()) / "firmwright" / "graph.json"


def write_graph(g: Graph, out: Path):
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(g.to_json(), indent=1, ensure_ascii=False) + "\n", encoding="utf-8")


def main(argv=None) -> int:
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="backslashreplace")
        except (AttributeError, ValueError):
            pass
    parser = argparse.ArgumentParser(description="Firmwright linker and checker for docs/firmwright/.")
    parser.add_argument("--root", default=str(Path(__file__).resolve().parents[2]),
                        help="repository root (default: the checkout holding this script)")
    sub = parser.add_subparsers(dest="command", required=True)
    graph_cmd = sub.add_parser("graph", help="write the record graph as JSON")
    graph_cmd.add_argument("--out", help=f"output file (default {DEFAULT_LOCAL_OUT} locally, a temp folder in CI)")
    graph_cmd.add_argument("--portfolio", help="Portfolio folder, to check I- and D- numbers in full")
    check_cmd = sub.add_parser("check", help="check the records; exit 1 on any problem")
    check_cmd.add_argument("--base", help="git revision to compare with (the pull request base): append-only journals, no removed IDs")
    check_cmd.add_argument("--portfolio", help=r"Portfolio folder (C:\Projects\LimitedUnderground\Portfolio), to check I- and D- numbers in full")
    check_cmd.add_argument("--graph-out", help="also write the graph JSON here")
    check_cmd.add_argument("--history", action="store_true",
                           help="with --base: commit hashes newly named in the records exist, and the trailers of the "
                                "commits since the base match the records (for a pull request, not a push to main)")
    args = parser.parse_args(argv)

    root = Path(args.root)
    portfolio = Path(args.portfolio) if args.portfolio else None
    if portfolio is not None and not (portfolio / "ISSUES.md").is_file():
        print(f"error: {portfolio} has no ISSUES.md", file=sys.stderr)
        return 2
    g = run(root, getattr(args, "base", None), portfolio, history=getattr(args, "history", False))
    nodes = sum(1 for n in g.nodes.values() if not n.external)
    typed = sum(1 for e in g.edges if e.typed)

    if args.command == "graph":
        out = Path(args.out) if args.out else default_out()
        write_graph(g, out)
        print(f"Firmwright graph: {nodes} records, {typed} typed references, "
              f"{len(g.edges) - typed} mentions, {len(g.problems)} problems -> {out}")
        return 0

    if args.graph_out:
        write_graph(g, Path(args.graph_out))
    problems = sorted(g.problems, key=lambda p: (p.file, p.line, p.rule))
    annotate = os.environ.get("GITHUB_ACTIONS") == "true"
    for p in problems:
        print(p.text())
        if annotate:
            message = p.message.replace("%", "%25").replace("\n", "%0A")
            print(f"::error file={p.file},line={p.line},title=Firmwright {p.rule}::{message}")
    scope = []
    scope.append(f"base {args.base}" if args.base else "no base (append-only and removed-ID checks skipped)")
    scope.append("Portfolio IDs in full" if portfolio else "I-/D- checked for form only")
    if getattr(args, "history", False):
        scope.append("new commit hashes and commit trailers checked")
    print(f"Firmwright check: {nodes} records, {typed} typed references, {len(problems)} problems "
          f"({'; '.join(scope)}).")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
