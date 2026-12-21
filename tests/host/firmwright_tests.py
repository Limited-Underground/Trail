"""Host tests for the Firmwright linker and checker (tools/firmwright/fwr.py, #370).

Each rule has a good fixture that passes and a bad fixture that fails with the
expected rule code. Fixtures are written to a temporary folder; the
append-only and removed-ID cases build a small Git repository there.
"""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "firmwright"))
import fwr  # noqa: E402

DEV = "docs/firmwright/devices/test-board"

JOURNAL = """# Test board: engineering journal

Append-only.

## W-001: First session

- date: 2026-12-01
- stage: 1
- author: owner
- hardware: none (desk)
- go-ahead: none needed (no hardware, D-234)
- commits: 415c4227
- pr: #349
- refs: I-033, R-01

### Goal

Start. See `W-999` in code, which is ignored.

```text
caused-by: W-777
```

### Back-references

- lesson: L-01
- pin: LoRa_RST

### Later findings

- 2026-12-02 causes: I-230

## W-002: Second session

- date: 2026-12-02
- stage: 2
- author: Claude (test)
- hardware: unit A on COM5
- go-ahead: D-234
- commits: none (desk only)
- refs: I-230

### Back-references

- caused-by: W-001
- corrects: W-001

### Later findings
"""

PROBLEMS = """# Problems

| ID | Date | Stage | Seen | Cause | Fix | Prevention for next device | Status | Links |
|---|---|---|---|---|---|---|---|---|
| I-230 | 2026-12-02 | 2 | Boot loop | UNKNOWN | none yet | unknown | open | caused-by: W-001; lesson: L-01; risk: R-01 |
"""

PREMORTEM = """# Pre-mortem

| ID | What could go wrong | Effect | Severity | Prevention | Detection | Check at stage | Status | Links |
|---|---|---|---|---|---|---|---|---|
| R-01 | Pins differ | Bring-up fails | High | Read the revision | Pin map status | 1 | open | source: L-01, I-033, OT-12 review |
"""

PINMAP = """# Pin map

| Net | nRF52840 pin | Arduino pin | Function | Status | Date | Evidence | Notes |
|---|---|---|---|---|---|---|---|
| LoRa_RST | P1.07 | 39 | Radio reset | From schematic | 2026-12-01 | Schematic; W-001 | |

| Fact | Status | Evidence | Notes |
|---|---|---|---|
| OLED address | Unknown | none | |
"""

LESSONS = """# Lessons

## Index

| ID | Former playbook lesson | Short title | Problems behind it |
|---|---|---|---|
| L-01 | 1 | Freeze identity | OT-168 |

## L-01: Freeze the board identity first

- device: Heltec V4
- source: OT-168 review, I-033
- playbook: lesson 1

Text. Seen on test-board/W-001.
"""

GOOD = {
    f"{DEV}/JOURNAL.md": JOURNAL,
    f"{DEV}/PROBLEMS.md": PROBLEMS,
    f"{DEV}/PREMORTEM.md": PREMORTEM,
    f"{DEV}/PINMAP.md": PINMAP,
    "docs/firmwright/LESSONS.md": LESSONS,
    "docs/firmwright/README.md": "# README\n\ncaused-by: W-404 is only an example here.\n",
    "docs/firmwright/templates/journal-entry.md": "## W-nnn: <title>\n\n- date: YYYY-MM-DD\n",
    "docs/decisions/0108-example.md": "# ADR 0108\n",
}

PORTFOLIO_ISSUES = "| ID | Date | Text |\n|---|---|---|\n| I-033 | 2026-11-17 | x |\n| I-230 | 2026-12-02 | y |\n"
PORTFOLIO_DECISIONS = "| ID | Decision | Words |\n|---|---|---|\n| D-234 | x | y |\n"


def write_tree(root: Path, files: dict):
    for rel, text in files.items():
        path = root / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8", newline="\n")


def git(root: Path, *args):
    subprocess.run(["git", "-C", str(root), "-c", "user.name=t", "-c", "user.email=fwr-test",
                    "-c", "commit.gpgsign=false", "-c", "core.autocrlf=false", *args],
                   check=True, capture_output=True)


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = Path(tempfile.mkdtemp(prefix="fwr-test-"))

    def tearDown(self):
        shutil.rmtree(self.tmp, ignore_errors=True)

    def check(self, changes=None, remove=(), portfolio=False, base=None):
        files = dict(GOOD)
        files.update(changes or {})
        for rel in remove:
            files.pop(rel, None)
        if base is None:
            write_tree(self.tmp, files)
        pf = None
        if portfolio:
            pf = self.tmp / "Portfolio"
            write_tree(pf, {"ISSUES.md": PORTFOLIO_ISSUES, "DECISIONS.md": PORTFOLIO_DECISIONS})
        return fwr.run(self.tmp, base, pf)

    def rules(self, graph):
        return sorted({p.rule for p in graph.problems})

    def assertClean(self, graph):
        self.assertEqual([p.text() for p in graph.problems], [])

    def assertRule(self, graph, rule, needle=""):
        hits = [p for p in graph.problems if p.rule == rule and needle in p.message]
        self.assertTrue(hits, f"expected [{rule}] {needle!r}; got {[p.text() for p in graph.problems]}")
        for p in hits:
            self.assertIn("Fix:", p.message)
            self.assertTrue(p.file and p.line >= 1)
        return hits


class GoodRecords(Base):
    def test_good_fixture_is_clean(self):
        self.assertClean(self.check())

    def test_good_fixture_is_clean_with_portfolio(self):
        self.assertClean(self.check(portfolio=True))

    def test_graph_json_shape(self):
        g = self.check()
        data = g.to_json()
        self.assertEqual(data["schema"], "firmwright-graph/1")
        ids = {n["id"] for n in data["nodes"]}
        for ident in ("test-board/W-001", "test-board/W-002", "I-230", "test-board/R-01",
                      "test-board/LoRa_RST", "L-01", "I-033", "D-234", "#349", "commit:415c4227"):
            self.assertIn(ident, ids)
        edge = next(e for e in data["edges"] if e["relation"] == "caused-by" and e["from"] == "test-board/W-002")
        self.assertEqual(edge["to"], "test-board/W-001")
        self.assertEqual(edge["file"], f"{DEV}/JOURNAL.md")
        self.assertTrue(edge["typed"])
        text = [e for e in data["edges"] if e["to"] is None]
        self.assertIn("OT-12 review", {e["text"] for e in text})
        mention = [e for e in data["edges"] if e["relation"] == "mention" and e["to"] == "test-board/W-001"]
        self.assertTrue(any(e["file"].endswith("LESSONS.md") for e in mention))
        # Code spans, fences, README and templates are not read.
        self.assertFalse(any("W-999" in e["to"] or "W-777" in e["to"] or "W-404" in e["to"]
                             for e in data["edges"] if e["to"]))
        w1 = next(n for n in data["nodes"] if n["id"] == "test-board/W-001")
        self.assertEqual(w1["fields"]["stage"], "1")
        self.assertEqual(w1["line"], 5)

    def test_cli_exit_codes_and_graph_file(self):
        write_tree(self.tmp, GOOD)
        out = self.tmp / "out" / "graph.json"
        script = ROOT / "tools" / "firmwright" / "fwr.py"
        env = dict(os.environ, GITHUB_ACTIONS="")
        ok = subprocess.run([sys.executable, str(script), "--root", str(self.tmp), "check", "--graph-out", str(out)],
                            capture_output=True, text=True, encoding="utf-8", env=env)
        self.assertEqual(ok.returncode, 0, ok.stdout + ok.stderr)
        self.assertEqual(json.loads(out.read_text(encoding="utf-8"))["schema"], "firmwright-graph/1")
        write_tree(self.tmp, {f"{DEV}/PROBLEMS.md": PROBLEMS.replace("caused-by: W-001", "caused-by: W-009")})
        bad = subprocess.run([sys.executable, str(script), "--root", str(self.tmp), "check"],
                             capture_output=True, text=True, encoding="utf-8", env=env)
        self.assertEqual(bad.returncode, 1)
        self.assertIn(f"{DEV}/PROBLEMS.md:5: [unknown-id]", bad.stdout)
        graph = subprocess.run([sys.executable, str(script), "--root", str(self.tmp), "graph", "--out", str(out)],
                               capture_output=True, text=True, encoding="utf-8", env=env)
        self.assertEqual(graph.returncode, 0)
        errors = json.loads(out.read_text(encoding="utf-8"))["errors"]
        self.assertIn("unknown-id", {e["rule"] for e in errors})


class TypedReferencesExist(Base):
    def test_unknown_journal_entry(self):
        g = self.check({f"{DEV}/PROBLEMS.md": PROBLEMS.replace("caused-by: W-001", "caused-by: W-009")})
        self.assertRule(g, "unknown-id", "test-board/W-009")

    def test_unknown_lesson_risk_and_pin(self):
        g = self.check({f"{DEV}/JOURNAL.md": JOURNAL.replace("- lesson: L-01", "- lesson: L-99")
                        .replace("- pin: LoRa_RST", "- pin: LoRa_RESET").replace("refs: I-033, R-01", "refs: I-033, R-07")})
        self.assertRule(g, "unknown-id", "L-99")
        self.assertRule(g, "unknown-id", "LoRa_RESET")
        self.assertRule(g, "unknown-id", "R-07")

    def test_bare_mentions_are_not_checked(self):
        g = self.check({f"{DEV}/JOURNAL.md": JOURNAL.replace("Start.", "Start, see W-050 and L-77.")})
        self.assertClean(g)

    def test_portfolio_ids_form_only_without_portfolio(self):
        g = self.check({f"{DEV}/PREMORTEM.md": PREMORTEM.replace("I-033", "I-999")})
        self.assertClean(g)

    def test_portfolio_ids_in_full_with_portfolio(self):
        g = self.check({f"{DEV}/PREMORTEM.md": PREMORTEM.replace("I-033", "I-999"),
                        f"{DEV}/JOURNAL.md": JOURNAL.replace("- go-ahead: D-234", "- go-ahead: D-234\n- decision: D-998")},
                       portfolio=True)
        self.assertRule(g, "unknown-id", "I-999")
        self.assertRule(g, "unknown-id", "D-998")

    def test_problem_row_must_be_a_portfolio_issue(self):
        changes = {f"{DEV}/PROBLEMS.md": PROBLEMS.replace("| I-230 |", "| I-231 |"),
                   f"{DEV}/JOURNAL.md": JOURNAL.replace("I-230", "I-231")}
        self.assertClean(self.check(changes))
        self.assertRule(self.check(changes, portfolio=True), "unknown-id", "I-231 is a problem row")

    def test_adr_file(self):
        good = JOURNAL.replace("- go-ahead: D-234", "- go-ahead: D-234\n- decision: ADR-0108")
        self.assertClean(self.check({f"{DEV}/JOURNAL.md": good}))
        g = self.check({f"{DEV}/JOURNAL.md": good.replace("ADR-0108", "ADR-0109")})
        self.assertRule(g, "unknown-id", "docs/decisions/0109")

    def test_wrong_kind_and_malformed(self):
        g = self.check({f"{DEV}/JOURNAL.md": JOURNAL.replace("- lesson: L-01", "- lesson: R-01, L-1")})
        self.assertRule(g, "wrong-kind", "lesson: R-01")
        self.assertRule(g, "malformed-id", "L-1")

    def test_placeholder_in_reference(self):
        g = self.check({f"{DEV}/JOURNAL.md": JOURNAL.replace("- lesson: L-01", "- lesson: L-nn")})
        self.assertRule(g, "placeholder", "L-nn")

    def test_corrects_must_point_back(self):
        text = JOURNAL.replace("- corrects: W-001", "- corrects: W-002")
        self.assertRule(self.check({f"{DEV}/JOURNAL.md": text}), "bad-reference", "not earlier")


class ReviewFixes(Base):
    """PR #372 review items 1 to 4."""

    def test_corrects_on_non_journal_record_is_wrong_kind_not_a_crash(self):
        pin = PINMAP.replace("| Schematic; W-001 | |", "| Schematic; W-001 | corrects: W-001 |")
        self.assertRule(self.check({f"{DEV}/PINMAP.md": pin}), "wrong-kind", "not a journal entry")
        release = ("# Release 0.1.0: test board\n\n- date: 2026-12-04\n- version: 0.1.0\n- device: unit A\n"
                   f"- commit: {'a' * 40}\n- pr: #349\n- accepted-by: owner, decision: D-234\n- journal: W-002\n"
                   "- corrects: W-001\n")
        g = self.check({f"{DEV}/RELEASE-0.1.0.md": release})
        self.assertRule(g, "wrong-kind", "test-board/RELEASE-0.1.0")
        self.assertEqual(self.rules(g), ["wrong-kind"])

    def test_stray_backtick_in_one_cell_does_not_hide_later_cells(self):
        text = PREMORTEM.replace("| Bring-up fails |", "| Bring-up `fails |").replace("source: L-01,", "source: L-99,")
        hits = self.assertRule(self.check({f"{DEV}/PREMORTEM.md": text}), "unknown-id", "L-99")
        self.assertEqual(hits[0].line, 5)
        # Code spans inside one cell are still ignored, and escaped pipes stay in their cell.
        text = PREMORTEM.replace("| Bring-up fails |", "| Bring-up `L-99` a \\| b |")
        self.assertClean(self.check({f"{DEV}/PREMORTEM.md": text}))

    def test_caused_by_on_risk_measurement_pin_row_is_rejected(self):
        risk = PREMORTEM.replace("source: L-01, I-033, OT-12 review", "source: L-01; caused-by: W-001")
        hits = self.assertRule(self.check({f"{DEV}/PREMORTEM.md": risk}), "wrong-kind", "caused-by belongs on")
        self.assertIn("test-board/R-01", hits[0].message)
        pin = PINMAP.replace("| Schematic; W-001 | |", "| Schematic; W-001 | caused-by: W-001 |")
        self.assertRule(self.check({f"{DEV}/PINMAP.md": pin}), "wrong-kind", "caused-by belongs on")
        self.assertFalse([p for p in self.check({f"{DEV}/PINMAP.md": pin}).problems if p.rule == "missing-backref"])

    def test_caused_by_on_lesson_is_answered_by_causes_naming_the_lesson(self):
        lesson = LESSONS.replace("Text. Seen on", "Repeats earlier work (caused-by: test-board/W-001). Seen on")
        g = self.check({"docs/firmwright/LESSONS.md": lesson})
        hits = self.assertRule(g, "missing-backref", "L-01 says caused-by")
        self.assertIn("causes: L-01", hits[0].message)
        journal = JOURNAL.replace("- 2026-12-02 causes: I-230", "- 2026-12-02 causes: I-230, L-01")
        self.assertClean(self.check({"docs/firmwright/LESSONS.md": lesson, f"{DEV}/JOURNAL.md": journal}))

    def test_workflow_fails_on_unresolved_base_except_manual_runs(self):
        workflow = (ROOT / ".github" / "workflows" / "documentation.yml").read_text(encoding="utf-8")
        step = workflow.split("name: Check Firmwright records", 1)[1].split("- name:", 1)[0]
        self.assertIn('elif [ "$EVENT_NAME" != "workflow_dispatch" ]; then', step)
        self.assertIn("exit 1", step.split("workflow_dispatch", 1)[1].split("else", 1)[0])
        self.assertIn("--base", step)


class CausedByHasCauses(Base):
    def test_missing_causes_on_journal_entry(self):
        text = JOURNAL.replace("- 2026-12-02 causes: I-230\n", "")
        g = self.check({f"{DEV}/JOURNAL.md": text})
        hits = self.assertRule(g, "missing-backref", "caused-by: test-board/W-001")
        self.assertTrue(any("Later findings" in h.message for h in hits))

    def test_journal_to_journal_matches_through_the_problem(self):
        # W-002 caused-by W-001 matches W-001's 'causes: I-230' only if W-002 references I-230.
        text = JOURNAL.replace("- caused-by: W-001", "- caused-by: W-001\n- refs: I-230")
        self.assertClean(self.check({f"{DEV}/JOURNAL.md": text}))

    def test_missing_causes_between_journal_entries(self):
        text = JOURNAL.replace("- 2026-12-02 causes: I-230", "- 2026-12-02 causes: I-230, W-002")
        self.assertClean(self.check({f"{DEV}/JOURNAL.md": text}))
        g = self.check({f"{DEV}/PROBLEMS.md": PROBLEMS.replace("caused-by: W-001; ", "")})
        self.assertRule(g, "missing-forward", "has no caused-by: test-board/W-001")

    def test_causes_only_in_later_findings_and_dated(self):
        text = JOURNAL.replace("- pin: LoRa_RST", "- pin: LoRa_RST\n- causes: I-230")
        self.assertRule(self.check({f"{DEV}/JOURNAL.md": text}), "causes-placement")

    def test_problem_caused_by_problem_row(self):
        rows = PROBLEMS + "| I-240 | 2026-12-03 | 2 | Reset | I-230 | none | unknown | open | caused-by: I-230 |\n"
        issues = PORTFOLIO_ISSUES + "| I-240 | 2026-12-03 | z |\n"
        g = self.check({f"{DEV}/PROBLEMS.md": rows})
        self.assertRule(g, "missing-backref", "I-230 has no causes")
        rows_ok = rows.replace("risk: R-01 |", "risk: R-01; causes: I-240 |")
        self.assertClean(self.check({f"{DEV}/PROBLEMS.md": rows_ok}))
        del issues


class RequiredFields(Base):
    def test_missing_journal_field(self):
        g = self.check({f"{DEV}/JOURNAL.md": JOURNAL.replace("- hardware: none (desk)\n", "", 1)})
        self.assertRule(g, "missing-field", "'- hardware:'")

    def test_empty_journal_field(self):
        g = self.check({f"{DEV}/JOURNAL.md": JOURNAL.replace("- author: owner", "- author:")})
        self.assertRule(g, "empty-field", "'author'")

    def test_unknown_and_none_are_allowed(self):
        text = JOURNAL.replace("- author: owner", "- author: unknown").replace("- commits: 415c4227", "- commits: none (no code)")
        self.assertClean(self.check({f"{DEV}/JOURNAL.md": text}))

    def test_placeholder_and_bad_date(self):
        g = self.check({f"{DEV}/JOURNAL.md": JOURNAL.replace("- date: 2026-12-01", "- date: YYYY-MM-DD")})
        self.assertRule(g, "placeholder", "'date'")
        g = self.check({f"{DEV}/JOURNAL.md": JOURNAL.replace("- date: 2026-12-01", "- date: 2026-13-01")})
        self.assertRule(g, "bad-value", "not a date")

    def test_lesson_fields(self):
        g = self.check({"docs/firmwright/LESSONS.md": LESSONS.replace("- playbook: lesson 1\n", "")})
        self.assertRule(g, "missing-field", "neither")
        g = self.check({"docs/firmwright/LESSONS.md": LESSONS.replace("- device: Heltec V4\n", "")})
        self.assertRule(g, "missing-field", "'- device:'")

    def test_empty_row_cell(self):
        g = self.check({f"{DEV}/PREMORTEM.md": PREMORTEM.replace("| Bring-up fails |", "|  |")})
        self.assertRule(g, "empty-field", "'Effect'")
        # Optional columns may stay empty: Links of a problem, Notes of a pin (fixture).
        rows = PROBLEMS + "| I-240 | 2026-12-03 | 2 | Reset | unknown | none | unknown | open | |\n"
        self.assertClean(self.check({f"{DEV}/PROBLEMS.md": rows}))

    def test_row_values_and_header(self):
        g = self.check({f"{DEV}/PREMORTEM.md": PREMORTEM.replace("| High |", "| Severe |").replace("| open |", "| maybe |")})
        self.assertRule(g, "bad-value", "severity")
        self.assertRule(g, "bad-value", "status 'maybe'")
        g = self.check({f"{DEV}/PINMAP.md": PINMAP.replace("From schematic", "Verified on hardware")})
        self.assertRule(g, "pin-evidence")
        g = self.check({f"{DEV}/PROBLEMS.md": PROBLEMS.replace("| Seen |", "| Observed |")})
        self.assertRule(g, "table-header")

    def test_lesson_index_matches_entries(self):
        g = self.check({"docs/firmwright/LESSONS.md": LESSONS.replace("| L-01 | 1 |", "| L-02 | 1 |")})
        self.assertRule(g, "lesson-index", "L-01 has no row")
        self.assertRule(g, "lesson-index", "index row L-02")


class UniqueIds(Base):
    def test_duplicate_journal_entry(self):
        text = JOURNAL + "\n## W-002: Again\n\n- date: 2026-12-03\n- stage: 2\n- author: x\n- hardware: none\n- go-ahead: none\n- commits: none\n"
        g = self.check({f"{DEV}/JOURNAL.md": text})
        self.assertRule(g, "duplicate-id", "test-board/W-002 is defined twice")
        self.assertRule(g, "journal-order")

    def test_duplicate_row(self):
        g = self.check({f"{DEV}/PREMORTEM.md": PREMORTEM + PREMORTEM.splitlines()[-1] + "\n"})
        self.assertRule(g, "duplicate-id", "R-01")

    def test_same_id_on_two_devices_is_fine(self):
        other = "docs/firmwright/devices/other-board"
        self.assertClean(self.check({f"{other}/PREMORTEM.md": PREMORTEM.replace("L-01, I-033", "L-01")}))


class DevicePrefix(Base):
    def test_typed_reference_outside_device_needs_prefix(self):
        bad = LESSONS.replace("- source: OT-168 review, I-033", "- source: OT-168 review, W-001")
        self.assertRule(self.check({"docs/firmwright/LESSONS.md": bad}), "device-prefix", "W-001")
        good = LESSONS.replace("- source: OT-168 review, I-033", "- source: OT-168 review, test-board/W-001")
        self.assertClean(self.check({"docs/firmwright/LESSONS.md": good}))

    def test_mention_outside_device_needs_prefix(self):
        bad = LESSONS.replace("Seen on test-board/W-001.", "Seen on W-001.")
        self.assertRule(self.check({"docs/firmwright/LESSONS.md": bad}), "device-prefix")

    def test_unknown_device_folder(self):
        bad = LESSONS.replace("- source: OT-168 review, I-033", "- source: no-such-board/W-001")
        self.assertRule(self.check({"docs/firmwright/LESSONS.md": bad}), "unknown-device")

    def test_prefixed_reference_to_other_device(self):
        other = "docs/firmwright/devices/other-board"
        text = PREMORTEM.replace("source: L-01, I-033, OT-12 review", "source: L-01, test-board/W-001")
        g = self.check({f"{other}/PREMORTEM.md": text})
        self.assertClean(g)
        edge = next(e for e in g.edges if e.src == "other-board/R-01" and e.relation == "source" and e.kind == "W")
        self.assertEqual(edge.to, "test-board/W-001")


class AgainstBase(Base):
    def commit_base(self):
        write_tree(self.tmp, GOOD)
        git(self.tmp, "init", "-q")
        git(self.tmp, "add", "-A")
        git(self.tmp, "commit", "-q", "-m", "base")
        return "HEAD"

    def after(self, changes, remove=()):
        files = dict(GOOD)
        files.update(changes)
        write_tree(self.tmp, files)
        for rel in remove:
            (self.tmp / rel).unlink()
        return fwr.run(self.tmp, "HEAD", None)

    def test_unchanged_is_clean(self):
        self.commit_base()
        self.assertClean(fwr.run(self.tmp, "HEAD", None))

    def test_append_new_entry_is_clean(self):
        self.commit_base()
        text = JOURNAL + "\n## W-003: Third\n\n- date: 2026-12-03\n- stage: 2\n- author: x\n- hardware: none\n- go-ahead: none needed\n- commits: none\n"
        self.assertClean(self.after({f"{DEV}/JOURNAL.md": text}))

    def test_dated_later_finding_is_clean(self):
        self.commit_base()
        text = JOURNAL.replace("- 2026-12-02 causes: I-230\n", "- 2026-12-02 causes: I-230\n- 2026-12-04 see test-board/W-002 too\n")
        self.assertClean(self.after({f"{DEV}/JOURNAL.md": text}))

    def test_editing_an_earlier_entry_fails(self):
        self.commit_base()
        g = self.after({f"{DEV}/JOURNAL.md": JOURNAL.replace("- stage: 1", "- stage: 2", 1)})
        hits = self.assertRule(g, "journal-edit", "W-001 was changed outside")
        self.assertEqual(hits[0].line, 8)

    def test_undated_later_finding_fails(self):
        self.commit_base()
        text = JOURNAL.replace("- 2026-12-02 causes: I-230\n", "- 2026-12-02 causes: I-230\n- also this\n")
        self.assertRule(self.after({f"{DEV}/JOURNAL.md": text}), "journal-edit", "not dated")

    def test_changing_a_later_finding_fails(self):
        self.commit_base()
        text = JOURNAL.replace("- 2026-12-02 causes: I-230", "- 2026-12-01 causes: I-230")
        self.assertRule(self.after({f"{DEV}/JOURNAL.md": text}), "journal-edit", "changed or removed")

    def test_inserting_before_an_entry_fails(self):
        self.commit_base()
        new = "## W-003: Squeezed in\n\n- date: 2026-12-03\n- stage: 2\n- author: x\n- hardware: none\n- go-ahead: none\n- commits: none\n\n"
        text = JOURNAL.replace("## W-002:", new + "## W-002:")
        g = self.after({f"{DEV}/JOURNAL.md": text})
        self.assertRule(g, "journal-order")

    def test_removed_ids_fail(self):
        self.commit_base()
        text = JOURNAL.split("## W-002:")[0]
        g = self.after({f"{DEV}/JOURNAL.md": text,
                        f"{DEV}/PREMORTEM.md": PREMORTEM.split("| R-01")[0]})
        self.assertRule(g, "removed-id", "test-board/W-002")
        self.assertRule(g, "removed-id", "test-board/R-01")

    def test_deleted_journal_fails(self):
        self.commit_base()
        g = self.after({}, remove=[f"{DEV}/JOURNAL.md"])
        self.assertRule(g, "journal-edit", "was deleted")

    def test_crlf_checkout_is_not_an_edit(self):
        self.commit_base()
        (self.tmp / DEV / "JOURNAL.md").write_bytes(JOURNAL.replace("\n", "\r\n").encode("utf-8"))
        self.assertClean(fwr.run(self.tmp, "HEAD", None))

    def test_bad_base_is_reported(self):
        self.commit_base()
        self.assertRule(fwr.run(self.tmp, "no-such-ref", None), "base")


class RiskHappened(Base):
    def test_happened_needs_an_issue(self):
        text = PREMORTEM.replace("| 1 | open |", "| 1 | happened (W-001: it did) |")
        self.assertRule(self.check({f"{DEV}/PREMORTEM.md": text}), "risk-happened", "R-01")

    def test_happened_with_issue_then_note_is_clean(self):
        text = PREMORTEM.replace("| 1 | open |", "| 1 | happened (I-230; W-001: it did) |")
        self.assertClean(self.check({f"{DEV}/PREMORTEM.md": text}, portfolio=True))

    def test_happened_issue_checked_against_portfolio(self):
        text = PREMORTEM.replace("| 1 | open |", "| 1 | happened (I-999) |")
        self.assertClean(self.check({f"{DEV}/PREMORTEM.md": text}))
        self.assertRule(self.check({f"{DEV}/PREMORTEM.md": text}, portfolio=True), "unknown-id", "I-999")


def commit_at(root: Path, message: str, day: str):
    env = dict(os.environ, GIT_AUTHOR_DATE=f"{day}T12:00:00+00:00", GIT_COMMITTER_DATE=f"{day}T12:00:00+00:00")
    subprocess.run(["git", "-C", str(root), "-c", "user.name=t", "-c", "user.email=fwr-test",
                    "-c", "commit.gpgsign=false", "-c", "core.autocrlf=false", "commit", "-q", "-m", message],
                   check=True, capture_output=True, env=env)


WIO_DEV = "docs/firmwright/devices/wio-tracker-l1-pro"
WIO_JOURNAL = ("# Wio journal\n\n## W-001: Storage\n\n- date: 2026-12-20\n- stage: 3\n- author: x\n"
               "- hardware: none\n- go-ahead: none needed\n- commits: none (fixture)\n")


class HistoryFixture(Base):
    """A small Git repository with records at a base commit, for the history checks."""

    def setUp(self):
        super().setUp()
        files = dict(GOOD)
        files[f"{DEV}/JOURNAL.md"] = JOURNAL.replace("- commits: 415c4227", "- commits: none (fixture)")
        files[f"{WIO_DEV}/JOURNAL.md"] = WIO_JOURNAL
        write_tree(self.tmp, files)
        git(self.tmp, "init", "-q")
        git(self.tmp, "add", "-A")
        commit_at(self.tmp, "base", "2026-12-01")
        self.base = subprocess.run(["git", "-C", str(self.tmp), "rev-parse", "HEAD"],
                                   capture_output=True, text=True, check=True).stdout.strip()

    def change(self, rel: str, message: str, day: str = "2026-12-20"):
        path = self.tmp / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        with open(path, "a", encoding="utf-8", newline="\n") as f:
            f.write("\nchange\n")
        git(self.tmp, "add", "-A")
        commit_at(self.tmp, message, day)

    def run_history(self, portfolio=False):
        pf = None
        if portfolio:
            pf = self.tmp / "Portfolio"
            write_tree(pf, {"ISSUES.md": PORTFOLIO_ISSUES, "DECISIONS.md": PORTFOLIO_DECISIONS})
        return fwr.run(self.tmp, self.base, pf, history=True)

    def new_entry(self, commits: str):
        current = (self.tmp / DEV / "JOURNAL.md").read_text(encoding="utf-8")
        entry = ("\n## W-003: Third\n\n- date: 2026-12-03\n- stage: 2\n- author: x\n- hardware: none\n"
                 f"- go-ahead: none needed\n- commits: {commits}\n")
        write_tree(self.tmp, {f"{DEV}/JOURNAL.md": current + entry})


class History(HistoryFixture):
    """history=True: commit hashes exist; trailers of the commits since the base (I-218)."""

    def test_base_alone_is_clean(self):
        self.assertClean(fwr.run(self.tmp, self.base, None, history=True))

    def test_history_needs_a_base(self):
        self.assertRule(fwr.run(self.tmp, None, None, history=True), "base", "--history")

    def test_new_unknown_commit_hash(self):
        self.new_entry("415c4227")  # not in this repository
        self.assertRule(fwr.run(self.tmp, self.base, None, history=True), "unknown-commit", "415c4227")
        self.assertClean(fwr.run(self.tmp, self.base, None))  # without history only the form is checked

    def test_new_known_commit_hash(self):
        self.new_entry(self.base[:10])
        self.assertClean(fwr.run(self.tmp, self.base, None, history=True))

    def test_hash_already_at_the_base_is_not_checked_again(self):
        # Append-only entries may name commits that were squashed away or never pushed.
        write_tree(self.tmp, {f"{DEV}/JOURNAL.md": JOURNAL})
        git(self.tmp, "add", "-A")
        commit_at(self.tmp, "old entry names a squashed commit", "2026-12-02")
        head = subprocess.run(["git", "-C", str(self.tmp), "rev-parse", "HEAD"],
                              capture_output=True, text=True, check=True).stdout.strip()
        self.assertClean(fwr.run(self.tmp, head, None, history=True))

    def test_wio_commit_needs_stage(self):
        self.change("firmware/targets/wio_tracker_l1_radio_off/src/a.cpp", "Wio: change\n\nRefs: I-230")
        self.assertRule(self.run_history(), "trailer", "no 'Wio-Stage:'")

    def test_wio_commit_before_the_rule_is_not_asked_for_a_stage(self):
        self.change("firmware/targets/wio_tracker_l1_radio_off/src/a.cpp", "Wio: old change", day="2026-12-10")
        self.assertClean(self.run_history())

    def test_wio_commit_with_matching_stage_and_journal_is_clean(self):
        self.change(f"{WIO_DEV}/PINMAP.md", "Wio records\n\nRefs: I-230\nWio-Stage: 3\nJournal: W-001")
        self.assertClean(self.run_history(portfolio=True))

    def test_stage_must_match_the_journal_entry(self):
        self.change(f"{WIO_DEV}/PINMAP.md", "Wio records\n\nWio-Stage: 4\nJournal: W-001")
        self.assertRule(self.run_history(), "trailer", "does not match")

    def test_bad_stage_and_stage_on_other_device(self):
        self.change(f"{WIO_DEV}/PINMAP.md", "Wio records\n\nWio-Stage: 9")
        self.assertRule(self.run_history(), "trailer", "is not a stage")
        self.change(f"{DEV}/PINMAP.md", "Test board\n\nWio-Stage: 2")
        self.assertRule(self.run_history(), "trailer", "changes no Wio")

    def test_journal_trailer_must_exist(self):
        self.change(f"{DEV}/PINMAP.md", "Test board\n\nJournal: W-009")
        self.assertRule(self.run_history(), "trailer", "test-board/W-009")

    def test_journal_trailer_needs_device_when_two_folders_change(self):
        (self.tmp / DEV / "PINMAP.md").write_text(PINMAP + "\nx\n", encoding="utf-8", newline="\n")
        self.change(f"{WIO_DEV}/PINMAP.md", "Both\n\nWio-Stage: 3\nJournal: W-001")
        self.assertRule(self.run_history(), "trailer", "which device's journal")

    def test_refs_are_ids_that_resolve(self):
        self.change(f"{DEV}/PINMAP.md", "Test board\n\nRefs: R-01, L-01, D-234")
        self.assertClean(self.run_history(portfolio=True))
        self.change(f"{DEV}/PINMAP.md", "Test board\n\nRefs: R-77, banana, I-999, L-99")
        g = self.run_history(portfolio=True)
        self.assertRule(g, "trailer", "test-board/R-77")
        self.assertRule(g, "trailer", "'Refs: banana' is not an ID")
        self.assertRule(g, "trailer", "I-999")
        self.assertRule(g, "trailer", "L-99")

    def test_cli_checks_history(self):
        self.change("firmware/targets/wio_tracker_l1_radio_off/src/a.cpp", "Wio: change")
        script = ROOT / "tools" / "firmwright" / "fwr.py"
        args = [sys.executable, str(script), "--root", str(self.tmp), "check", "--base", self.base]
        plain = subprocess.run(args, capture_output=True, text=True)
        self.assertEqual(plain.returncode, 0, plain.stdout)  # history checks only on request
        bad = subprocess.run(args + ["--history"], capture_output=True, text=True)
        self.assertEqual(bad.returncode, 1)
        self.assertIn("[trailer]", bad.stdout)

    def test_workflow_runs_history_on_pull_requests_only(self):
        workflow = (ROOT / ".github" / "workflows" / "documentation.yml").read_text(encoding="utf-8")
        step = workflow.split("name: Check Firmwright records", 1)[1].split("- name:", 1)[0]
        self.assertIn('if [ "$EVENT_NAME" = "pull_request" ]; then history="--history"; fi', step)
        self.assertIn('--base "$FIRMWRIGHT_BASE" $history', step)


class Journaled(HistoryFixture):
    """history=True: a change to a journaled device's files comes with a journal entry (I-283, I-227)."""

    TARGET = "firmware/targets/test_board_radio/src/a.cpp"

    def setUp(self):
        super().setUp()
        config = {"devices": [
            {"id": "test-board", "paths": ["firmware/targets/test_board_*", DEV], "journal": f"{DEV}/JOURNAL.md"},
            {"id": "plain-board", "paths": ["firmware/targets/plain_board_*"]},
        ]}
        write_tree(self.tmp, {fwr.HOOK_CONFIG: json.dumps(config)})
        git(self.tmp, "add", "-A")
        commit_at(self.tmp, "hook config", "2026-12-01")
        self.base = subprocess.run(["git", "-C", str(self.tmp), "rev-parse", "HEAD"],
                                   capture_output=True, text=True, check=True).stdout.strip()

    def test_target_change_without_entry_is_refused(self):
        self.change(self.TARGET, "Test board change", day="2026-12-21")
        hits = self.assertRule(self.run_history(), "journal-missing", "test-board")
        self.assertIn(self.TARGET, hits[0].message)

    def test_record_change_without_entry_is_refused(self):
        self.change(f"{DEV}/PINMAP.md", "Pin map", day="2026-12-21")
        self.assertRule(self.run_history(), "journal-missing", "test-board")

    def test_new_entry_in_the_pull_request_is_enough(self):
        self.new_entry("none (fixture)")
        self.change(self.TARGET, "Test board change", day="2026-12-21")
        self.assertClean(self.run_history())

    def test_trailer_naming_an_existing_entry_is_enough(self):
        self.change(self.TARGET, "Test board change\n\nJournal: W-002", day="2026-12-21")
        self.assertClean(self.run_history())
        self.change(self.TARGET, "Again\n\nJournal: test-board/W-001", day="2026-12-21")
        self.assertClean(self.run_history())

    def test_trailer_naming_a_missing_entry_is_not_enough(self):
        self.change(self.TARGET, "Test board change\n\nJournal: W-050", day="2026-12-21")
        g = self.run_history()
        self.assertRule(g, "journal-missing", "test-board")
        self.assertRule(g, "trailer", "test-board/W-050")

    def test_journal_alone_and_devices_without_journal_are_not_asked(self):
        self.new_entry("none (fixture)")
        git(self.tmp, "add", "-A")
        commit_at(self.tmp, "journal only", "2026-12-21")
        self.change("firmware/targets/plain_board_x/src/a.cpp", "Plain board", day="2026-12-21")
        self.change("firmware/components/radio/a.cpp", "Shared code", day="2026-12-21")
        self.assertClean(self.run_history())

    def test_records_folder_with_journal_counts_without_config(self):
        # The Wio folder is not in this config, but it keeps a journal.
        self.change(f"{WIO_DEV}/PINMAP.md", "Wio records\n\nWio-Stage: 3", day="2026-12-21")
        self.assertRule(self.run_history(), "journal-missing", "wio-tracker-l1-pro")

    def test_commits_before_the_rule_are_not_asked(self):
        self.change(self.TARGET, "Old change", day="2026-12-20")
        self.assertClean(self.run_history())

    def test_only_with_history(self):
        self.change(self.TARGET, "Test board change", day="2026-12-21")
        self.assertClean(fwr.run(self.tmp, self.base, None))

    def test_repository_config_is_read(self):
        devices = fwr.journaled_devices(ROOT, fwr.run(ROOT, None, None))
        self.assertIn("wio-tracker-l1-pro", devices)
        self.assertIn("heltec-v4.3", devices)
        self.assertNotIn("heltec-v4", devices)
        self.assertEqual(fwr._device_of_file("firmware/targets/wio_tracker_l1_radio_on/src/main.cpp", devices),
                         "wio-tracker-l1-pro")
        self.assertIsNone(fwr._device_of_file(devices["heltec-v4.3"][0], devices))


class RealRecords(unittest.TestCase):
    def test_repository_records_pass(self):
        g = fwr.run(ROOT, None, None)
        self.assertEqual([p.text() for p in g.problems], [])
        kinds = {n.kind for n in g.nodes.values()}
        self.assertTrue({"journal-entry", "lesson", "risk", "pin"} <= kinds)


if __name__ == "__main__":
    unittest.main(verbosity=1)
