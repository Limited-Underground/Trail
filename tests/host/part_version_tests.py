#!/usr/bin/env python3
"""D-467: one version number per board and role in versions.json, used by the build.

The build file itself is configured up to the point where it loads ESP-IDF; a
stand-in for ESP-IDF writes down the version it was given and stops there.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

from heltec_v4_ble_stack_config_tests import cmake_command

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / "firmware/targets/heltec_v4_bench"
VERSIONS = json.loads((ROOT / "versions.json").read_text(encoding="utf-8"))
NUMBER = r"(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)"
sys.path.insert(0, str(ROOT / "tools"))


def git(folder: Path, *arguments: str) -> str:
    return subprocess.run(["git", "-C", str(folder), "-c", "user.name=t", "-c", "user.email=version-test",
                           "-c", "commit.gpgsign=false", *arguments],
                          check=True, capture_output=True, text=True).stdout.strip()


def configure(*switches: str) -> tuple[str | None, str]:
    """The version the real build file hands to ESP-IDF, or None, and what CMake said."""
    with tempfile.TemporaryDirectory(prefix="part-version-") as temporary:
        folder = Path(temporary)
        stub = folder / "idf/tools/cmake/project.cmake"
        stub.parent.mkdir(parents=True)
        stub.write_text('file(WRITE "$ENV{PART_VERSION_OUT}" "${PROJECT_VER}")\nmessage(FATAL_ERROR "stand-in")\n',
                        encoding="utf-8")
        out = folder / "version.txt"
        done = subprocess.run([cmake_command(), "-G", "Ninja", "-S", str(TARGET), "-B", str(folder / "build"),
                               *(f"-D{switch}" for switch in switches)], capture_output=True, text=True, timeout=60,
                              env={**os.environ, "IDF_PATH": str(folder / "idf"), "PART_VERSION_OUT": str(out)})
        return out.read_text(encoding="utf-8") if out.is_file() else None, " ".join(done.stderr.split())


class Numbers(unittest.TestCase):
    def test_every_board_the_build_accepts_has_a_number(self) -> None:
        cmake = (TARGET / "CMakeLists.txt").read_text(encoding="utf-8")
        boards = re.search(r"set_property\(CACHE OPENTRAIL_BOARD PROPERTY STRINGS ([^)]+)\)", cmake)[1].split()
        self.assertEqual(set(VERSIONS), {"firmware", "gateway", "repeater", "pc_tool", "windows_app"})
        self.assertEqual(sorted(VERSIONS["gateway"]), sorted(boards))
        # The G3 builds as a gateway only (checked by the build below).
        self.assertEqual(sorted(VERSIONS["firmware"]), sorted(set(boards) - {"thinknode_g3"}))
        self.assertIsNone(configure("OPENTRAIL_BOARD=thinknode_g3")[0])
        # The repeater builds for the V4.3 only.
        self.assertEqual(list(VERSIONS["repeater"]), ["heltec_v4_3"])
        self.assertIsNone(configure("OPENTRAIL_REPEATER=ON", "OPENTRAIL_BOARD=heltec_v4_2")[0])

    def test_format(self) -> None:
        for number in (*VERSIONS["firmware"].values(), *VERSIONS["gateway"].values(),
                       *VERSIONS["repeater"].values(), VERSIONS["pc_tool"],
                       VERSIONS["windows_app"]):
            self.assertRegex(number, f"^{NUMBER}$")

    def test_pc_tool(self) -> None:
        done = subprocess.run([sys.executable, "-B", str(ROOT / "tools/pc_member"), "--version"],
                              capture_output=True, text=True, timeout=60)
        self.assertEqual(done.stdout.strip(), f"MeshTrail PC member {VERSIONS['pc_tool']}", done.stderr)


class Build(unittest.TestCase):
    def expect(self, role: str, board: str, *switches: str) -> None:
        version, said = configure(f"OPENTRAIL_BOARD={board}", *switches)
        self.assertIsNotNone(version, said)
        commit = git(ROOT, "rev-parse", "HEAD")[:8]
        self.assertIn(version, {f"{VERSIONS[role][board]}-dev-{commit}{end}" for end in ("", "-dirty")})

    def test_each_board_and_role(self) -> None:
        for board in VERSIONS["firmware"]:
            self.expect("firmware", board)
            self.expect("firmware", board, "OPENTRAIL_LORA_LINK_TEST=ON")
            self.expect("firmware", board, "OPENTRAIL_LORA_LINK_TEST=ON", "OPENTRAIL_LINK_TEST_QUIET=ON")
        for board in VERSIONS["gateway"]:
            self.expect("gateway", board, "OPENTRAIL_GATEWAY=ON")
        for board in VERSIONS["repeater"]:
            self.expect("repeater", board, "OPENTRAIL_REPEATER=ON")
        self.expect("firmware", "heltec_v4_2", "OPENTRAIL_LORA_LINK_TEST=ON", "OPENTRAIL_RELAY=ON",
                    "OPENTRAIL_BENCH_RELAY_ONLY=ON")

    def test_repeater_switches_stay_apart(self) -> None:
        production = ("OPENTRAIL_V1_PRODUCTION=ON", "OPENTRAIL_RELEASE_GENERATION=1")
        for switches, reason in (
                (("OPENTRAIL_RELAY=ON", *production), "rejects enabled bench switches: OPENTRAIL_RELAY"),
                (("OPENTRAIL_BENCH_RELAY_ONLY=ON", *production), "bench switches: OPENTRAIL_BENCH_RELAY_ONLY"),
                (("OPENTRAIL_RELAY=ON",), "OPENTRAIL_RELAY requires the radio runtime"),
                (("OPENTRAIL_BENCH_RELAY_ONLY=ON", "OPENTRAIL_LORA_LINK_TEST=ON"), "requires OPENTRAIL_RELAY"),
                (("OPENTRAIL_BENCH_RELAY_ONLY=ON", "OPENTRAIL_RELAY=ON", "OPENTRAIL_GATEWAY=ON"),
                 "requires OPENTRAIL_RELAY and OPENTRAIL_LORA_LINK_TEST"),
                (("OPENTRAIL_REPEATER=ON", "OPENTRAIL_BOARD=heltec_v4_3", *production), "excludes OPENTRAIL_V1_PRODUCTION"),
                (("OPENTRAIL_REPEATER=ON", "OPENTRAIL_GATEWAY=ON"), "excludes OPENTRAIL_GATEWAY"),
                (("OPENTRAIL_REPEATER=ON", "OPENTRAIL_LORA_LINK_TEST=ON"), "excludes OPENTRAIL_LORA_LINK_TEST"),
                (("OPENTRAIL_REPEATER=ON", "OPENTRAIL_BOARD=heltec_v4_3", "OPENTRAIL_RELEASE_GENERATION=1"),
                 "development build only")):
            version, said = configure(*switches)
            self.assertIsNone(version, switches)
            self.assertIn(reason, said)

    def test_production(self) -> None:
        production = ("OPENTRAIL_V1_PRODUCTION=ON", "OPENTRAIL_RELEASE_GENERATION=1")
        for board, number in VERSIONS["firmware"].items():
            version, said = configure(f"OPENTRAIL_BOARD={board}", *production)
            self.assertIsNotNone(version, said)
            # A checkout with changes never gives a release.
            clean = not git(ROOT, "status", "--porcelain", "--untracked-files=no")
            self.assertEqual(version == number, clean, version)
            self.assertTrue(version == number or version.endswith("-dirty"), version)
        self.expect("firmware", "heltec_v4_2", *production, "OPENTRAIL_EFUSE_REHEARSAL=ON")
        version, said = configure(*production, "PROJECT_VER=mine")
        self.assertIsNone(version)
        self.assertIn("takes its version from versions.json", said)

    def test_quiet_image_is_link_test_only(self) -> None:
        quiet = "OPENTRAIL_LINK_TEST_QUIET=ON"
        for others, reason in (
                ((), "requires OPENTRAIL_LORA_LINK_TEST"),
                (("OPENTRAIL_GATEWAY=ON",), "requires OPENTRAIL_LORA_LINK_TEST"),
                (("OPENTRAIL_V1_PRODUCTION=ON", "OPENTRAIL_RELEASE_GENERATION=1"), "rejects enabled bench switches"),
                (("OPENTRAIL_LORA_LINK_TEST=ON", "OPENTRAIL_RELEASE_GENERATION=1"), "development build only")):
            version, said = configure(quiet, *others)
            self.assertIsNone(version)
            self.assertIn(reason, " ".join(said.split()))

    def test_evaluation_and_diagnostic_builds_keep_their_names(self) -> None:
        self.assertEqual(configure("OPENTRAIL_CONFIRMATION_EVALUATION=ON")[0], "ot216-ble-confirmation-v1")
        self.assertEqual(configure("OPENTRAIL_CONNECTION_DIAGNOSTICS=ON", "PROJECT_VER=my-diag")[0], "my-diag")

    def test_shown_version_is_the_image_version(self) -> None:
        # The boot line, the screen and the gateway's hello all read the image's own description.
        app = (TARGET / "main/app_main.cpp").read_text(encoding="utf-8")
        link = (TARGET / "main/gateway_link_runtime.cpp").read_text(encoding="utf-8")
        self.assertEqual(app.count("esp_app_get_description()"), 2)
        self.assertIn('"meshtrail-gateway %.32s"', link)
        self.assertIn("esp_app_get_description()", link)
        self.assertLessEqual(len("meshtrail-gateway ") + 32, 64)


class Rule(unittest.TestCase):
    """The rule itself, on a small made-up repository."""

    def setUp(self) -> None:
        temporary = tempfile.TemporaryDirectory(prefix="part-version-", ignore_cleanup_errors=True)
        self.addCleanup(temporary.cleanup)
        self.folder = Path(temporary.name)
        self.repo = self.folder / "repo"
        self.repo.mkdir()
        self.write("2.10.3")

    def write(self, number: str) -> None:
        (self.repo / "versions.json").write_text(json.dumps({"firmware": {"b": number}}), encoding="utf-8")

    def commit(self) -> str:
        git(self.repo, "init", "-q")
        git(self.repo, "add", "-A")
        git(self.repo, "commit", "-qm", "x")
        return git(self.repo, "rev-parse", "HEAD")[:8]

    def version(self, generation: int = 0, force_dev: str = "OFF", board: str = "b") -> str | None:
        script = self.folder / "run.cmake"
        script.write_text(f'include("{(ROOT / "firmware/cmake/part_version.cmake").as_posix()}")\n'
                          f'opentrail_part_version("{self.repo.as_posix()}" firmware {board} {generation} {force_dev} v)\n'
                          'message(STATUS "got ${v}")\n', encoding="utf-8")
        # Never a repository above the made-up one.
        done = subprocess.run([cmake_command(), "-P", str(script)], capture_output=True, text=True, timeout=30,
                              env={**os.environ, "GIT_CEILING_DIRECTORIES": str(self.folder)})
        return done.stdout.strip().removeprefix("-- got ") if done.returncode == 0 else None

    def test_release_and_development(self) -> None:
        head = self.commit()
        self.assertEqual(self.version(), f"2.10.3-dev-{head}")
        self.assertEqual(self.version(7), "2.10.3")
        self.assertEqual(self.version(7, "ON"), f"2.10.3-dev-{head}")
        self.write("2.10.4")
        self.assertEqual(self.version(7), f"2.10.4-dev-{head}-dirty")

    def test_without_git_it_is_never_a_release(self) -> None:
        self.assertEqual(self.version(7), "2.10.3-dev-unknown")

    def test_wrong_numbers_stop_the_build(self) -> None:
        for number in ("1.0", "1.0.0.0", "01.0.0", "v1.0.0", "1.0.0-dev", "", "1.0.0 ", "1000000.1000000.1000000"):
            self.write(number)
            self.assertIsNone(self.version(), number)
        self.write("1.0.0")
        self.assertIsNone(self.version(board="other"))


if __name__ == "__main__":
    unittest.main()
