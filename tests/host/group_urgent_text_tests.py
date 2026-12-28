#!/usr/bin/env python3
"""D-481: the board knows an urgent group text by its words, so they must be the app's words."""

from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]
APP = ROOT / "android/app/src/main/kotlin/io/github/nbjelanovic/otclient/V1QuickStatusComposer.kt"
BOARD = ROOT / "firmware/components/delivery/include/opentrail/group_inbox.hpp"


class UrgentText(unittest.TestCase):
    def test_board_and_app_use_the_same_words(self) -> None:
        app = re.findall(r'CompanionQuickStatus\.NEED_ASSISTANCE -> "([^"]+)"', APP.read_text(encoding="utf-8"))
        board = re.findall(r'kGroupUrgentText = "([^"]+)";', BOARD.read_text(encoding="utf-8"))
        self.assertEqual(len(app), 1)
        self.assertEqual(app, board)


if __name__ == "__main__":
    unittest.main()
