#!/usr/bin/env python3
"""Run the gateway build's settings step (gateway_settings.cmake) on made-up files."""

from __future__ import annotations

from pathlib import Path
import re
import subprocess
import tempfile
import unittest

from heltec_v4_ble_stack_config_tests import cmake_command

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / "firmware/targets/heltec_v4_bench"
BASE = "wifi_ssid=example-network\nwifi_password=example-password\nserver_host=ts-002.lan\n"


class GatewaySettings(unittest.TestCase):
    def generate(self, text: str, board: str = "thinknode_g3") -> tuple[subprocess.CompletedProcess, dict[str, str]]:
        with tempfile.TemporaryDirectory(prefix="gateway-settings-") as temporary:
            folder = Path(temporary)
            settings, output, script = folder / "made-up.settings", folder / "out.h", folder / "run.cmake"
            settings.write_text(text, encoding="utf-8", newline="\n")
            script.write_text(
                f'include("{(TARGET / "main/gateway_settings.cmake").as_posix()}")\n'
                f'opentrail_gateway_settings_header("{settings.as_posix()}" "{ROOT.as_posix()}" '
                f'"{output.as_posix()}" "{board}")\n', encoding="utf-8", newline="\n")
            done = subprocess.run([cmake_command(), "-P", str(script)], capture_output=True, text=True, timeout=30)
            made = dict(re.findall(r"^#define (\w+) (.+)$", output.read_text(encoding="utf-8"), re.MULTILINE)) \
                if output.is_file() else {}
        return done, made

    def region(self, text: str, board: str = "thinknode_g3") -> str:
        done, made = self.generate(text, board)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(made["OPENTRAIL_GATEWAY_WIFI_SSID"], '"example-network"')
        self.assertNotIn("example-password", done.stdout + done.stderr)
        return made["OPENTRAIL_GATEWAY_REGION_ID"]

    def test_us915_is_the_catalog_entry(self) -> None:
        catalog = (ROOT / "firmware/components/companion/include/opentrail/companion_region_catalog.hpp").read_text(
            encoding="utf-8")
        self.assertIn('{1, "US915"}', catalog)
        self.assertEqual(self.region(BASE + "region=us915\n"), "1")
        self.assertEqual(self.region("# comment\n  region=us915  \n" + BASE), "1")

    def test_without_the_line_there_is_no_region(self) -> None:
        self.assertEqual(self.region(BASE), "0")
        self.assertEqual(self.region(BASE + "# region=us915\n"), "0")

    def test_any_other_value_refuses_the_build(self) -> None:
        for value in ("", "US915", "eu868", "au915", "1", "0", "us915 # note", "us9155", "us915;eu868"):
            for board in ("thinknode_g3", "heltec_v4_2"):
                with self.subTest(value=value, board=board):
                    done, made = self.generate(BASE + f"region={value}\n", board)
                    self.assertNotEqual(done.returncode, 0)
                    self.assertEqual(made, {})
        for line in ("region = us915\n", "Region=us915\n", "regions=us915\n"):
            with self.subTest(line=line):
                self.assertNotEqual(self.generate(BASE + line)[0].returncode, 0)

    def test_another_wrong_line_is_not_hidden_by_a_good_one(self) -> None:
        self.assertNotEqual(self.generate(BASE + "region=eu868\nregion=us915\n")[0].returncode, 0)

    def test_a_heltec_ignores_the_line(self) -> None:
        for board in ("heltec_v4_2", "heltec_v4_3"):
            self.assertEqual(self.region(BASE + "region=us915\n", board), "0")

    def test_the_template_builds(self) -> None:
        template = (TARGET / "gateway.settings.example").read_text(encoding="utf-8")
        self.assertEqual(self.region(template), "0")
        self.assertEqual(self.region(template.replace("# region=us915", "region=us915")), "1")


if __name__ == "__main__":
    unittest.main()
