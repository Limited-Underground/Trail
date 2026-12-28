#!/usr/bin/env python3
"""I-536: compile commands stay under the Windows limit, and the build says so before it breaks."""

from __future__ import annotations

from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

import check_command_length as check  # noqa: E402


def entry(command: str, file: str = "a.c") -> dict:
    return {"directory": "D:/build", "command": command, "file": file}


class CommandLength(unittest.TestCase):
    def test_short_commands_pass(self) -> None:
        found = check.lengths([entry("gcc @a.rsp -c a.c")], [entry("gcc -ID:/x -O2 -c a.c")])
        self.assertIsNone(check.problem(found))

    def test_ninjas_own_command_counts_in_full(self) -> None:
        long = "gcc " + "-ID:/include/folder " * 1600 + "-c a.c"
        self.assertGreater(len(long), check.LIMIT)
        said = check.problem(check.lengths([entry(long, "long.c")], []))
        self.assertIn("Command too long for Windows: Ninja's command for long.c", said)
        self.assertIn(f"{len(long):,} characters", said)

    def test_include_folders_do_not_count_for_the_compiler(self) -> None:
        folders = '-ID:/include/folder "-ID:/with space/x" -I "D:/a b" ' * 1000
        self.assertIsNone(check.problem(check.lengths([], [entry(f"gcc {folders}-O2 -c a.c")])))
        maps = "-fdebug-prefix-map=D:/component=/COMPONENT_DIR " * 700
        said = check.problem(check.lengths([], [entry("gcc -O2 -c b.c"), entry(f"gcc {folders}{maps}-c a.c", "maps.c")]))
        self.assertIn("the compiler's own command for maps.c", said)
        self.assertIn("1 command(s)", said)

    def test_the_limit_itself(self) -> None:
        at = "x" * check.LIMIT
        self.assertIsNone(check.problem(check.lengths([entry(at)], [])))
        self.assertIsNotNone(check.problem(check.lengths([entry(at + "x")], [])))
        self.assertLess(check.LIMIT, check.WINDOWS_LIMIT)

    def test_the_build_uses_both(self) -> None:
        cmake = (ROOT / "firmware/targets/heltec_v4_bench/CMakeLists.txt").read_text(encoding="utf-8")
        self.assertLess(cmake.index("set(CMAKE_NINJA_FORCE_RESPONSE_FILE ON)"),
                        cmake.index("project(opentrail_heltec_v4_bench)"))
        self.assertIn("tools/check_command_length.py", cmake)
        self.assertIn("add_dependencies(${OPENTRAIL_MAIN_LIB} opentrail_command_length)", cmake)


if __name__ == "__main__":
    unittest.main()
