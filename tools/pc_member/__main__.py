"""Run as `python tools/pc_member ...` from the repository root, or `python -m pc_member ...` from tools/."""
import os
import sys

if __package__ in (None, ''):
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from pc_member.cli import main
else:
    from .cli import main

sys.exit(main())
