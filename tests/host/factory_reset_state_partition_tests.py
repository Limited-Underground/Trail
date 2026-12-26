"""The factory-reset storage of every board, against that board's own partition table."""
from pathlib import Path
import re, shutil, subprocess, tempfile

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / "firmware/targets/heltec_v4_bench"
BOARDS = (
    ("heltec-v4.2", "partitions.csv", []),
    ("heltec-v4.3", "partitions.csv", ["-DOPENTRAIL_BOARD_HELTEC_V43=1"]),
    ("thinknode-g3", "partitions.thinknode-g3.csv", ["-DOPENTRAIL_BOARD_THINKNODE_G3=1"]),
)
# Where an ot_state address may be written out: the board description, and the
# unused store for a separate `ot_auth` partition that no table has.
ADDRESS_FILES = {"board_kind.hpp", "companion_authorization_nvs_context.cpp"}


def state_partition(table: str) -> tuple[int, int]:
    rows = [[cell.strip() for cell in line.split(",")]
            for line in (TARGET / table).read_text(encoding="utf-8").splitlines()
            if line.strip() and not line.startswith("#")]
    (row,) = [row for row in rows if row[0] == "ot_state"]
    assert row[1:3] == ["0x40", "0x00"], row
    return int(row[3], 0), int(row[4], 0)


def test_no_other_fixed_address() -> None:
    fixed = re.compile(r"\b0x0*(?:f|7)00000U?\b", re.IGNORECASE)
    found = {path.name for path in (TARGET / "main").rglob("*") if path.suffix in {".cpp", ".hpp", ".c", ".h"}
             and fixed.search(path.read_text(encoding="utf-8"))}
    assert found == ADDRESS_FILES, f"ot_state address written out in {sorted(found ^ ADDRESS_FILES)}"
    for table in TARGET.glob("partitions*.csv"):
        assert "ot_auth" not in table.read_text(encoding="utf-8"), table.name


def test_each_board() -> None:
    compiler = shutil.which("g++")
    if not compiler:
        raise RuntimeError("native g++ is required on PATH")
    includes = ["tests/host", "tests/host/fixtures/identity_nvs", "firmware/targets/heltec_v4_bench/main"] + [
        f"firmware/components/{name}/include" for name in
        ("persistence", "security_evaluation", "companion", "security", "radio", "protocol", "location", "time")]
    sources = ["tests/host/factory_reset_state_partition_tests.cpp",
               "tests/host/fixtures/identity_nvs/pairing_nvs_reset_stub.cpp",
               "firmware/targets/heltec_v4_bench/main/enrollment_identity_nvs_storage.cpp",
               "firmware/targets/heltec_v4_bench/main/heltec_v4_factory_reset_storage.cpp",
               "firmware/components/companion/src/device_factory_reset_executor.cpp"]
    (ROOT / "build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="reset-partition-", dir=ROOT / "build") as directory:
        for name, table, defines in BOARDS:
            address, size = state_partition(table)
            exe = Path(directory) / f"{name}.exe"
            subprocess.run([compiler, "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror", *defines,
                            f"-DOT_STATE_ADDRESS={address:#x}", f"-DOT_STATE_BYTES={size:#x}",
                            *[part for path in includes for part in ("-I", str(ROOT / path))],
                            *[str(ROOT / path) for path in sources], "-o", str(exe)], check=True, timeout=120)
            result = subprocess.run([str(exe)], text=True, capture_output=True, timeout=30)
            assert result.returncode == 0 and result.stdout.strip() == f"PASS {name}", result.stdout + result.stderr
            print(result.stdout.strip())


if __name__ == "__main__":
    test_each_board()
    test_no_other_fixed_address()
    print("PASS factory-reset state partition on every board")
