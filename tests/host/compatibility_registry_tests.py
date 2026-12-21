"""D-353: docs/protocol/COMPATIBILITY.md and companion_compatibility.hpp agree.

The feature registry table (bit, feature) must name the same bits as the
firmware's Feature enum, in order, with none missing or extra; the V1 steps and
the compatibility frame kinds must match the page.
"""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
PAGE = ROOT / "docs/protocol/COMPATIBILITY.md"
HEADER = ROOT / "firmware/components/companion/include/opentrail/companion_compatibility.hpp"


def require(ok, message):
    if not ok:
        print("FAIL:", message)
        sys.exit(1)


def main():
    page = PAGE.read_text(encoding="utf-8")
    code = HEADER.read_text(encoding="utf-8")

    table = page[page.index("## Feature registry"):page.index("## Board and board")]
    rows = re.findall(r"^\| (\d+) \| ([^|]+) \|$", table, re.M)
    require(rows, "no registry rows found")
    bits = [int(b) for b, _ in rows]
    require(bits == list(range(len(bits))), "registry bits must run 0..n-1 in order")

    enum = code[code.index("enum class Feature"):code.index("};", code.index("enum class Feature"))]
    entries = re.findall(r"(\w+) = (\d+),", enum)
    require([int(v) for _, v in entries] == bits, "the Feature enum must have exactly the registry's bits")
    count = re.search(r"kFeatureCount = (\d+);", code)
    require(count and int(count.group(1)) == len(bits), "kFeatureCount must match the registry")
    free = re.search(r"Bits (\d+)–63 are free", page)
    require(free and int(free.group(1)) == len(bits), "the page must name the first free bit")

    require("kProtocolStep = 1;" in code and "kOldestAppStep = 1;" in code, "V1 steps are 1")
    require("kConfigurationCompatibilityKind = 0x0d;" in code and "`0x0d`" in page, "request kind 0x0d")
    require("kConfigurationCompatibilityResultKind = 0x91;" in code and "`0x91`" in page, "response kind 0x91")
    require("{'O', 'T', 'C', 'V'}" in code and "'OTCV'" in page, "the OTCV header")
    for status, value in (("ok", 0), ("app_update_needed", 1), ("device_update_needed", 2)):
        require(f"{status} = {value}," in code and f"{value} {status}" in page, f"status {status}")
    print(f"PASS: compatibility registry and page agree ({len(bits)} feature bits)")


if __name__ == "__main__":
    main()
