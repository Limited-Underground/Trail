#!/usr/bin/env python3
"""Run the repeater build's settings step (repeater_settings.cmake) on made-up files."""

from __future__ import annotations

from pathlib import Path
import re
import secrets
import subprocess
import tempfile
import unittest

from heltec_v4_ble_stack_config_tests import cmake_command

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / "firmware/targets/heltec_v4_bench"


def key() -> str:
    return "7" + secrets.token_hex(32)[1:]


class RepeaterSettings(unittest.TestCase):
    def generate(self, text: str, settings: Path | None = None) -> tuple[subprocess.CompletedProcess, str]:
        with tempfile.TemporaryDirectory(prefix="repeater-settings-") as temporary:
            folder = Path(temporary)
            output, script = folder / "out.h", folder / "run.cmake"
            if settings is None:
                settings = folder / "made-up.settings"
                settings.write_text(text, encoding="utf-8", newline="\n")
            script.write_text(
                f'include("{(TARGET / "main/repeater_settings.cmake").as_posix()}")\n'
                f'opentrail_repeater_settings_header("{settings.as_posix()}" "{ROOT.as_posix()}" '
                f'"{output.as_posix()}")\n', encoding="utf-8", newline="\n")
            done = subprocess.run([cmake_command(), "-P", str(script)], capture_output=True, text=True, timeout=30)
            return done, output.read_text(encoding="utf-8") if output.is_file() else ""

    def refused(self, text: str, reason: str) -> None:
        done, made = self.generate(text)
        self.assertNotEqual(done.returncode, 0)
        self.assertEqual(made, "")
        said = " ".join(done.stderr.split())
        self.assertIn(reason, said)
        for value in re.findall(r"^device=(.{8,})$", text, re.MULTILINE):
            self.assertNotIn(value[:16], said)

    def test_devices(self) -> None:
        for count in (1, 2, 16):
            keys = [f"{i + 1:08x}" + secrets.token_hex(28) for i in range(count)]
            done, made = self.generate("# note\n\nregion=us915\n" +
                                       "".join(f"device={k.upper()}\n" for k in keys))
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertIn(f"#define OPENTRAIL_REPEATER_DEVICE_COUNT {count}\n", made)
            self.assertIn("#define OPENTRAIL_REPEATER_REGION_ID 1\n", made)
            devices = re.search(r"^#define OPENTRAIL_REPEATER_DEVICES (.+)$", made, re.MULTILINE)[1]
            self.assertEqual(["".join(re.findall(r"0x(..),", d)) for d in re.findall(r"\{([^}]*)\},", devices)], keys)
            said = done.stdout + done.stderr
            self.assertIn(f"{count} devices served", said)
            self.assertFalse([k for k in keys if k[:12] in said.lower()], "the build must not print a key")

    def test_time_zone(self) -> None:
        for zone, minutes, summer in ((None, 0, "false"), ("utc", 0, "false"), ("us-eastern", -300, "true"),
                                      ("us-central", -360, "true"), ("us-mountain", -420, "true"),
                                      ("us-pacific", -480, "true")):
            line = f"timezone={zone}\n" if zone else ""
            done, made = self.generate(f"region=us915\n{line}device={key()}\n")
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertIn(f"#define OPENTRAIL_REPEATER_ZONE_MINUTES ({minutes})\n", made)
            self.assertIn(f"#define OPENTRAIL_REPEATER_US_SUMMER_TIME {summer}\n", made)
            self.assertIn('#define OPENTRAIL_REPEATER_REGION_NAME "US915"\n', made)

    def test_refusals(self) -> None:
        good = f"device={key()}\n"
        self.refused(good, "region line is missing")
        self.refused("region=eu868\n" + good, "region must be us915")
        self.refused("region=us915\n", "1 to 16 device lines")
        self.refused("region=us915\n" + "".join(f"device={i + 1:08x}{'ab' * 28}\n" for i in range(17)), "not 17")
        self.refused("region=us915\n" + good + good, "the same key")
        self.refused(f"region=us915\ndevice=0a0b0c0d{'11' * 28}\ndevice=0A0B0C0D{'22' * 28}\n", "start the same")
        self.refused("region=us915\ndevice=" + "0" * 64 + "\n", "not a usable key")
        for bad in (key()[:-1], key() + "0", "g" * 64, ""):
            self.refused(f"region=us915\ndevice={bad}\n", "64 hex")
        self.refused("region=us915\nwifi=x\n" + good, "unknown key wifi")
        self.refused("region us915\n" + good, "not key=value")
        self.refused("region=us915\ntimezone=mars\n" + good, "timezone must be")
        self.refused("region=us915\ntimezone=utc\ntimezone=utc\n" + good, "two timezone lines")

    def test_file_place(self) -> None:
        # The example is inside the checkout: refused there, good anywhere else.
        example = TARGET / "repeater.settings.example"
        done, made = self.generate("", example)
        self.assertNotEqual(done.returncode, 0)
        self.assertIn("must be outside the checkout", " ".join(done.stderr.split()))
        done, made = self.generate(example.read_text(encoding="utf-8"))
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("DEVICE_COUNT 2", made)
        done, _ = self.generate("", ROOT.parent / "no-such-repeater.settings")
        self.assertIn("not found", done.stderr)
        ignored = (TARGET / ".gitignore").read_text(encoding="utf-8").split()
        self.assertTrue({"repeater.settings", "*.repeater.settings"} <= set(ignored))


if __name__ == "__main__":
    unittest.main()
