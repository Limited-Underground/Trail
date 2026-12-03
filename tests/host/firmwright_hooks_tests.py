"""Host tests for the Firmwright phase 2 Claude Code hooks (.claude/hooks/firmwright).

Every hook is run as Claude Code runs it: a separate Python process with the
hook's JSON on stdin, against a throw-away Git repository and a throw-away
state folder. No device, no network, nothing outside the temporary folder.
"""
from __future__ import annotations

import datetime as dt
import importlib.util
import json
import os
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HOOK = ROOT / ".claude/hooks/firmwright/fwr_hook.py"
SETTINGS = ROOT / ".claude/settings.json"
HELPER = ROOT / ".claude/hooks/firmwright/New-GoAhead.ps1"
SPEC = importlib.util.spec_from_file_location("fwr_hook", HOOK)
fwr = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(fwr)

WIO = "wio-tracker-l1-pro"
JOURNAL = "docs/firmwright/devices/wio-tracker-l1-pro/JOURNAL.md"
ENTRY = """
## W-{n:03d}: test entry

- date: 2026-12-03
- stage: 3
- author: test
- hardware: none (test)
- go-ahead: none needed (no hardware)
- commits: none

### Goal

Test.
"""


def _git(repo: Path, *args: str) -> None:
    subprocess.run(["git", "-C", str(repo), *args], check=True, capture_output=True)


class HookCase(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="fwr-hooks-"))
        self.repo = self.tmp / "repo"
        self.state = self.tmp / "state"
        self.backup = self.tmp / "backup"
        (self.repo / "firmware/targets/wio_tracker_l1_radio_off/src").mkdir(parents=True)
        (self.repo / "firmware/targets/heltec_v4_bench/main").mkdir(parents=True)
        (self.repo / "docs/firmwright/devices/wio-tracker-l1-pro").mkdir(parents=True)
        (self.repo / "firmware/targets/wio_tracker_l1_radio_off/src/main.cpp").write_text("int main(){}\n")
        (self.repo / "firmware/targets/heltec_v4_bench/main/app.cpp").write_text("void app_main(){}\n")
        (self.repo / JOURNAL).write_text("# Journal\n" + ENTRY.format(n=1), encoding="utf-8")
        (self.repo / "README.md").write_text("x\n")
        _git(self.repo, "init", "-q")
        _git(self.repo, "-c", "user.email=fwr-test", "-c", "user.name=t", "add", "-A")
        _git(self.repo, "-c", "user.email=fwr-test", "-c", "user.name=t", "commit", "-qm", "base")
        cfg = json.loads((HOOK.parent / "config.json").read_text(encoding="utf-8"))
        cfg["state_root"] = str(self.state).replace("\\", "/")
        cfg["devices"][0]["transcripts_dir"] = str(self.backup / "TRL-WIO/transcripts")
        self.config = self.tmp / "config.json"
        self.config.write_text(json.dumps(cfg), encoding="utf-8")
        self.session = "sess-0001-aaaa"
        self.transcript = self.tmp / f"{self.session}.jsonl"
        self.transcript.write_text(
            json.dumps({"type": "user", "message": {"content": "Build the Wio target"}, "timestamp": "t1"}) + "\n"
            + json.dumps({"type": "assistant", "message": {"content": [{"type": "text", "text": "Building now."}]},
                          "timestamp": "t2"}) + "\n", encoding="utf-8")
        self.timings: list[float] = []

    def tearDown(self) -> None:
        shutil.rmtree(self.tmp, ignore_errors=True)

    # -- helpers -----------------------------------------------------------

    def run_hook(self, event: str, payload: dict, config: Path | None = None) -> subprocess.CompletedProcess:
        env = {k: v for k, v in os.environ.items() if not k.startswith("FIRMWRIGHT_")}
        env.update({"CLAUDE_PROJECT_DIR": str(self.repo), "FIRMWRIGHT_CONFIG": str(config or self.config)})
        body = {"session_id": self.session, "transcript_path": str(self.transcript), "cwd": str(self.repo),
                **payload}
        start = time.perf_counter()
        proc = subprocess.run([sys.executable, "-I", "-S", "-B", "-X", "utf8", str(HOOK), event],
                              input=json.dumps(body).encode(), capture_output=True, env=env, timeout=60)
        self.timings.append(time.perf_counter() - start)
        proc.stdout = proc.stdout.decode("utf-8", "replace")
        proc.stderr = proc.stderr.decode("utf-8", "replace")
        return proc

    def bash(self, command: str) -> dict:
        return {"hook_event_name": "PreToolUse", "tool_name": "Bash", "tool_input": {"command": command}}

    def post(self, command: str, stdout: str = "ok", tool: str = "Bash") -> dict:
        return {"hook_event_name": "PostToolUse", "tool_name": tool, "tool_input": {"command": command},
                "tool_response": {"stdout": stdout, "stderr": "", "interrupted": False}, "tool_use_id": "tu1"}

    def evidence(self, device: str) -> list[dict]:
        path = self.state / "evidence" / f"{device}.jsonl"
        if not path.exists():
            return []
        return [json.loads(l) for l in path.read_text(encoding="utf-8").splitlines() if l.strip()]

    def write_go_ahead(self, session: str | None = None, device: str = WIO, hours: float = 2,
                       owner_words: str = "Go ahead and flash the Wio on COM7") -> Path:
        folder = self.state / "go-ahead"
        folder.mkdir(parents=True, exist_ok=True)
        now = dt.datetime.now().astimezone()
        path = folder / f"{now:%Y-%m-%d}-{device}-test.md"
        path.write_text("\n".join([
            "# Firmwright go-ahead", "",
            f"- device: {device}",
            f"- session: {session or self.session}",
            f"- owner-words: {owner_words}",
            f"- recorded: {now.isoformat(timespec='seconds')}",
            f"- expires: {(now + dt.timedelta(hours=hours)).isoformat(timespec='seconds')}",
            "- scope: flash, bootloader", ""]), encoding="utf-8")
        return path


class ClassifyTests(unittest.TestCase):
    CASES = {
        # build only
        "pio run -e wio_tracker_l1_radio_off": "build",
        "cd firmware/targets/wio_tracker_l1_radio_off && platformio run": "build",
        "python -m platformio run -d firmware/targets/wio_tracker_l1_radio_off": "build",
        "idf.py -C firmware/targets/heltec_v4_bench build": "build",
        "& .\\tools\\Build-HeltecV4BenchTarget.ps1": "build",
        "pwsh -NoProfile -File tools/Build-HeltecV4BenchTarget.ps1 -BuildProfile standard": "build",
        "esptool.py --chip esp32s3 merge_bin -o out.bin 0x0 a.bin": "build",
        "nrfutil pkg generate --hw-version 52 fw.zip": "build",
        "adafruit-nrfutil dfu genpkg --dev-type 0x0052 --application fw.hex fw.zip": "build",
        "python uf2conv.py -c -f 0xADA52840 -o fw.uf2 fw.hex": "build",
        # flash, bootloader or device writes
        "pio run -e wio -t upload": "flash",
        "platformio run --target upload --upload-port COM7": "flash",
        "pio run -t upload; pio run": "flash",
        "idf.py -p COM5 flash": "flash",
        "idf.py -p COM5 bootloader-flash": "flash",
        "idf.py erase-flash": "flash",
        "esptool --port COM5 write_flash 0x0 fw.bin": "flash",
        "python -m esptool --chip esp32s3 -p COM5 read_flash 0 0x400000 dump.bin": "flash",
        "C:\\Users\\x\\.espressif\\python_env\\Scripts\\esptool.exe -p COM5 erase_flash": "flash",
        "espefuse.py -p COM5 burn_efuse X 1": "flash",
        "adafruit-nrfutil dfu serial --package fw.zip -p COM7 -b 115200 --singlebank": "flash",
        "adafruit-nrfutil --verbose dfu serial -pkg fw.zip -p COM7 --touch 1200": "flash",
        "nrfutil dfu usb-serial -pkg fw.zip -p COM7": "flash",
        "nrfutil device program --firmware fw.hex": "flash",
        "nrfjprog --program fw.hex --chiperase --reset": "flash",
        "python uf2conv.py fw.hex --family 0xADA52840": "flash",
        "Copy-Item build/fw.uf2 E:\\": "flash",
        "cp .pio/build/wio/firmware.uf2 /media/user/WIO_BOOT": "flash",
        "mode COM7: BAUD=1200": "flash",
        "bash -c \"esptool -p /dev/ttyACM0 write_flash 0 x.bin\"": "flash",
        # neither
        "rg esptool docs": None,
        "grep -n 'write_flash' tools/x.py": None,
        "cat tools/Build-HeltecV4BenchTarget.ps1": None,
        "git log --oneline": None,
        "esptool version": None,
        "nrfutil --version": None,
        "pio device list": None,
        "Copy-Item build/fw.uf2 D:/LimitedUnderground/Build/firmware/archive/fw.uf2": None,
        "echo 'run pio run -t upload later'": None,
    }

    def test_classification(self) -> None:
        cfg = {"devices": []}
        for command, expected in self.CASES.items():
            with self.subTest(command=command):
                self.assertEqual(fwr.classify(command, cfg), expected)

    def test_device_and_redaction(self) -> None:
        cfg = json.loads((HOOK.parent / "config.json").read_text(encoding="utf-8"))
        self.assertEqual(fwr.device_for_command("pio run -d firmware/targets/wio_tracker_l1_radio_off", cfg), WIO)
        self.assertEqual(fwr.device_for_command("& tools/Build-HeltecV4BenchTarget.ps1", cfg), "heltec-v4")
        self.assertEqual(fwr.device_for_command("idf.py build", cfg), "unassigned")
        self.assertNotIn("hunter2", fwr.redact("tool --password hunter2 --token=abc"))


class FlashGateTests(HookCase):
    def test_flash_refused_without_go_ahead(self) -> None:
        proc = self.run_hook("pre-tool", self.bash("pio run -d firmware/targets/wio_tracker_l1_radio_off -t upload"))
        self.assertEqual(proc.returncode, 2, proc.stderr)
        self.assertIn("refused a flash", proc.stderr)
        self.assertIn(self.session, proc.stderr)
        self.assertIn("New-GoAhead.ps1", proc.stderr)

    def test_build_allowed(self) -> None:
        for command in ("pio run -d firmware/targets/wio_tracker_l1_radio_off", "git status", "rg esptool"):
            with self.subTest(command=command):
                self.assertEqual(self.run_hook("pre-tool", self.bash(command)).returncode, 0)

    def test_flash_allowed_with_go_ahead_for_this_session_only(self) -> None:
        self.write_go_ahead()
        cmd = "pio run -d firmware/targets/wio_tracker_l1_radio_off -t upload"
        self.assertEqual(self.run_hook("pre-tool", self.bash(cmd)).returncode, 0)
        self.session = "another-session-bbbb"
        self.assertEqual(self.run_hook("pre-tool", self.bash(cmd)).returncode, 2)

    def test_go_ahead_rejected_when_expired_wrong_device_or_incomplete(self) -> None:
        cmd = "pio run -d firmware/targets/wio_tracker_l1_radio_off -t upload"
        path = self.write_go_ahead(hours=-1)
        self.assertEqual(self.run_hook("pre-tool", self.bash(cmd)).returncode, 2)
        path.unlink()
        path = self.write_go_ahead(device="heltec-v4")
        proc = self.run_hook("pre-tool", self.bash(cmd))
        self.assertEqual(proc.returncode, 2)
        self.assertIn("for heltec-v4", proc.stderr)
        path.unlink()
        self.write_go_ahead(owner_words="")
        self.assertEqual(self.run_hook("pre-tool", self.bash(cmd)).returncode, 2)

    def test_claude_cannot_write_a_go_ahead(self) -> None:
        folder = str(self.state / "go-ahead")
        write = {"tool_name": "Write", "tool_input": {"file_path": folder + "/2026-12-03-x.md", "content": "x"}}
        self.assertEqual(self.run_hook("pre-tool", write).returncode, 2)
        for command in (f"echo '- device: x' > {folder}/a.md",
                        f"Set-Content -Path {folder}\\a.md -Value x",
                        "pwsh -File .claude/hooks/firmwright/New-GoAhead.ps1 -Device x -Session y",
                        f"cat {folder}/a.md > {folder}/b.md"):
            with self.subTest(command=command):
                self.assertEqual(self.run_hook("pre-tool", self.bash(command)).returncode, 2)
        self.assertEqual(self.run_hook("pre-tool", self.bash(f"ls {folder}")).returncode, 0)

    def test_fails_closed_for_flash_and_open_for_others(self) -> None:
        broken = self.tmp / "broken.json"
        broken.write_text("{not json", encoding="utf-8")
        proc = self.run_hook("pre-tool", self.bash("esptool -p COM5 write_flash 0 fw.bin"), config=broken)
        self.assertEqual(proc.returncode, 2)
        self.assertIn("fails closed", proc.stderr)
        proc = self.run_hook("pre-tool", self.bash("git status"), config=broken)
        self.assertEqual(proc.returncode, 0)
        self.assertIn("systemMessage", proc.stdout)

    def test_owner_helper_refuses_inside_claude(self) -> None:
        pwsh = shutil.which("pwsh")
        if not pwsh:
            self.skipTest("pwsh not installed")
        env = {**os.environ, "CLAUDECODE": "1", "FIRMWRIGHT_CONFIG": str(self.config)}
        proc = subprocess.run([pwsh, "-NoProfile", "-File", str(HELPER), "-Device", WIO, "-Session", self.session],
                              capture_output=True, text=True, env=env, stdin=subprocess.DEVNULL, timeout=60)
        self.assertNotEqual(proc.returncode, 0)
        self.assertIn("Only the owner", proc.stdout + proc.stderr)
        self.assertFalse((self.state / "go-ahead").exists())


class EvidenceLogTests(HookCase):
    def test_build_logged_with_hash(self) -> None:
        cmd = "pio run -d firmware/targets/wio_tracker_l1_radio_off"
        self.assertEqual(self.run_hook("post-tool", self.post(cmd, stdout="SUCCESS")).returncode, 0)
        rows = self.evidence(WIO)
        self.assertEqual(len(rows), 1)
        row = rows[0]
        for field in ("time", "session", "command", "result", "output_sha256", "kind", "device"):
            self.assertIn(field, row)
        self.assertEqual((row["session"], row["kind"], row["result"]), (self.session, "build", "ok"))
        self.assertEqual(row["output_sha256"], __import__("hashlib").sha256(b"SUCCESS").hexdigest())

    def test_failure_logged_with_exit_code(self) -> None:
        payload = {"hook_event_name": "PostToolUseFailure", "tool_name": "PowerShell",
                   "tool_input": {"command": "& tools/Build-HeltecV4BenchTarget.ps1"},
                   "error": "Exit code 1\nESP-IDF not found", "tool_use_id": "tu2"}
        self.assertEqual(self.run_hook("post-tool-failure", payload).returncode, 0)
        row = self.evidence("heltec-v4")[0]
        self.assertEqual((row["result"], row["exit_code"], row["tool"]), ("exit 1", 1, "PowerShell"))

    def test_flash_logged_with_go_ahead_name(self) -> None:
        self.write_go_ahead()
        self.run_hook("post-tool", self.post("pio run -d firmware/targets/wio_tracker_l1_radio_off -t upload"))
        row = self.evidence(WIO)[0]
        self.assertEqual(row["kind"], "flash")
        self.assertTrue(row["go_ahead"].endswith("-test.md"))

    def test_ordinary_commands_not_logged(self) -> None:
        self.run_hook("post-tool", self.post("git status"))
        self.assertFalse((self.state / "evidence").exists())


class StopGateTests(HookCase):
    def start(self) -> None:
        self.assertEqual(self.run_hook("session-start", {"hook_event_name": "SessionStart", "source": "startup"}).returncode, 0)

    def stop(self, active: bool = False) -> subprocess.CompletedProcess:
        return self.run_hook("stop", {"hook_event_name": "Stop", "stop_hook_active": active})

    def add_entry(self, n: int, text: str | None = None) -> None:
        with open(self.repo / JOURNAL, "a", encoding="utf-8") as handle:
            handle.write(text if text is not None else ENTRY.format(n=n))

    def test_no_device_work_stops(self) -> None:
        self.start()
        self.run_hook("post-tool", self.post("git status"))
        self.assertEqual(self.stop().returncode, 0)

    def test_build_without_entry_blocks_then_entry_passes(self) -> None:
        self.start()
        self.run_hook("post-tool", self.post("pio run -d firmware/targets/wio_tracker_l1_radio_off"))
        proc = self.stop()
        self.assertEqual(proc.returncode, 2)
        self.assertIn("no new W-nnn entry", proc.stderr)
        self.assertIn("W-002", proc.stderr)
        self.add_entry(2)
        self.assertEqual(self.stop().returncode, 0)

    def test_incomplete_entry_blocks(self) -> None:
        self.start()
        self.run_hook("post-tool", self.post("pio run -d firmware/targets/wio_tracker_l1_radio_off"))
        self.add_entry(2, "\n## W-002: half\n\n- date: 2026-12-03\n")
        proc = self.stop()
        self.assertEqual(proc.returncode, 2)
        self.assertIn("missing the field(s) stage", proc.stderr)

    def test_stop_hook_active_does_not_loop(self) -> None:
        self.start()
        self.run_hook("post-tool", self.post("pio run -d firmware/targets/wio_tracker_l1_radio_off"))
        proc = self.stop(active=True)
        self.assertEqual(proc.returncode, 0)
        self.assertIn("stopped a second time", json.loads(proc.stdout)["systemMessage"])

    def test_edit_tool_on_target_blocks(self) -> None:
        self.start()
        path = self.repo / "firmware/targets/wio_tracker_l1_radio_off/src/main.cpp"
        self.run_hook("post-tool", {"hook_event_name": "PostToolUse", "tool_name": "Edit",
                                    "tool_input": {"file_path": str(path)}, "tool_response": {}})
        self.assertEqual(self.stop().returncode, 2)

    def test_journal_edit_alone_does_not_count(self) -> None:
        self.start()
        self.run_hook("post-tool", {"hook_event_name": "PostToolUse", "tool_name": "Edit",
                                    "tool_input": {"file_path": str(self.repo / JOURNAL)}, "tool_response": {}})
        self.assertEqual(self.stop().returncode, 0)

    def test_change_made_by_shell_is_found_through_git(self) -> None:
        self.start()
        (self.repo / "firmware/targets/wio_tracker_l1_radio_off/src/main.cpp").write_text("int main(){return 1;}\n")
        proc = self.stop()
        self.assertEqual(proc.returncode, 2)
        self.assertIn("Git working tree", proc.stderr)

    def test_committed_change_is_found(self) -> None:
        self.start()
        (self.repo / "docs/firmwright/devices/wio-tracker-l1-pro/PINMAP.md").write_text("| net |\n")
        _git(self.repo, "add", "-A")
        _git(self.repo, "-c", "user.email=fwr-test", "-c", "user.name=t", "commit", "-qm", "pins")
        self.assertEqual(self.stop().returncode, 2)
        self.add_entry(2)
        self.assertEqual(self.stop().returncode, 0)

    def test_entry_written_before_the_build_counts(self) -> None:
        self.start()
        self.add_entry(2)
        self.run_hook("post-tool", self.post("pio run -d firmware/targets/wio_tracker_l1_radio_off"))
        self.assertEqual(self.stop().returncode, 0)

    def test_heltec_work_is_logged_but_not_gated(self) -> None:
        self.start()
        self.run_hook("post-tool", self.post("& tools/Build-HeltecV4BenchTarget.ps1"))
        self.assertEqual(len(self.evidence("heltec-v4")), 1)
        self.assertEqual(self.stop().returncode, 0)

    def test_broken_config_fails_open(self) -> None:
        broken = self.tmp / "broken.json"
        broken.write_text("[]", encoding="utf-8")
        proc = self.run_hook("stop", {"hook_event_name": "Stop", "stop_hook_active": False}, config=broken)
        self.assertEqual(proc.returncode, 0)
        self.assertIn("hook failed and was skipped", proc.stdout)


class CompactAndEndTests(HookCase):
    def test_pre_compact_saves_notes_and_transcript(self) -> None:
        self.run_hook("post-tool", self.post("pio run -d firmware/targets/wio_tracker_l1_radio_off"))
        proc = self.run_hook("pre-compact", {"hook_event_name": "PreCompact", "trigger": "auto",
                                             "custom_instructions": None})
        self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
        folder = self.state / "sessions" / self.session
        notes = list(folder.glob("*_precompact-notes.md"))
        copies = list(folder.glob("*_precompact.jsonl"))
        self.assertEqual((len(notes), len(copies)), (1, 1))
        text = notes[0].read_text(encoding="utf-8")
        self.assertIn("pio run", text)
        self.assertIn("Building now.", text)
        self.assertEqual(copies[0].read_bytes(), self.transcript.read_bytes())

    def test_session_end_archives_device_sessions_only(self) -> None:
        end = {"hook_event_name": "SessionEnd", "reason": "other"}
        self.assertEqual(self.run_hook("session-end", end).returncode, 0)
        self.assertFalse((self.backup / "TRL-WIO/transcripts").exists())
        self.run_hook("post-tool", self.post("pio run -d firmware/targets/wio_tracker_l1_radio_off"))
        sub = self.transcript.with_suffix("") / "subagents"
        sub.mkdir(parents=True)
        (sub / "agent-1.jsonl").write_text("{}\n")
        self.assertEqual(self.run_hook("session-end", end).returncode, 0)
        archived = list((self.backup / "TRL-WIO/transcripts").glob("*.jsonl"))
        self.assertEqual(len(archived), 1)
        self.assertEqual(archived[0].read_bytes(), self.transcript.read_bytes())
        self.assertTrue(list((self.backup / "TRL-WIO/transcripts").glob("*_subagents/agent-1.jsonl")))


class SettingsTests(unittest.TestCase):
    def test_settings_wire_every_hook(self) -> None:
        settings = json.loads(SETTINGS.read_text(encoding="utf-8"))["hooks"]
        wired = {}
        for event, groups in settings.items():
            for group in groups:
                for hook in group["hooks"]:
                    self.assertEqual(hook["type"], "command")
                    self.assertIn("${CLAUDE_PROJECT_DIR}/.claude/hooks/firmwright/fwr_hook.py", hook["args"])
                    wired.setdefault(event, []).append((group.get("matcher"), hook["args"][-1], hook.get("onFailure")))
        self.assertEqual(set(wired), {"SessionStart", "PreToolUse", "PostToolUse", "PostToolUseFailure", "Stop",
                                      "PreCompact", "SessionEnd"})
        self.assertIn(("Bash|PowerShell", "pre-tool", "block"), wired["PreToolUse"])
        for event, handlers in wired.items():
            for _, name, _ in handlers:
                self.assertIn(name, fwr.HANDLERS)


class SpeedTests(HookCase):
    def test_ordinary_tool_call_overhead(self) -> None:
        for _ in range(10):
            self.run_hook("pre-tool", self.bash("git status"))
            self.run_hook("post-tool", self.post("git status"))
        median = statistics.median(self.timings)
        print(f"\nfirmwright hook median per call: {median * 1000:.0f} ms over {len(self.timings)} calls",
              file=sys.stderr)
        self.assertLess(median, 1.0)


if __name__ == "__main__":
    unittest.main(verbosity=2)
