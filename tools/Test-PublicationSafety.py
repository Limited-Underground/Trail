#!/usr/bin/env python3
"""Fail closed when tracked publication content contains private operational data."""

from __future__ import annotations

import argparse
import hashlib
import re
import subprocess
import sys
from pathlib import Path

EMAIL = re.compile(r"(?<![A-Za-z0-9._%+-])[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}")
PATTERNS = (
    ("local Windows user path", re.compile(r"[A-Za-z]:\\Users\\[^\\\s]+", re.IGNORECASE)),
    ("private-key material", re.compile(r"-----BEGIN [A-Z0-9 ]*PRIVATE KEY-----")),
    ("GitHub access token", re.compile(r"\bgh[pousr]_[A-Za-z0-9]{20,}\b")),
    ("AWS access key", re.compile(r"\bAKIA[0-9A-Z]{16}\b")),
    ("device MAC address", re.compile(r"(?<![0-9A-Fa-f])(?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}(?![0-9A-Fa-f])")),
    ("private hosting provider", re.compile("Cloud" + "flare", re.IGNORECASE)),
    ("private registrar", re.compile("Pork" + "bun", re.IGNORECASE)),
    ("private hosted fallback", re.compile("chatgpt" + r"\.site", re.IGNORECASE)),
    ("private certificate state", re.compile("pending" + "_validation", re.IGNORECASE)),
)

ALLOWED_EMAIL_SUFFIXES = (
    "@users.noreply.github.com",
    "@example.com",
    "@example.org",
    "@example.net",
)

IMMUTABLE_UPSTREAM_ATTRIBUTION_PREFIX = (
    "tests/benchmarks/crypto/monocypher/4.0.3/source/"
)
IMMUTABLE_UPSTREAM_ATTRIBUTION_EMAIL_SHA256 = frozenset(
    {
        "3bff26f7a4ad40f95934aeb3d9eac41665fcad9d2f4f49f9c9f0d096ccdc947f",
        "f0763395c4ecb8b1ff85e30f6d78323b7a7c85a2bfd2f6d6e218f947c55dc734",
        "f6441ac86d8866cf684985666a9ee17251d99831528c677c79d6139f22039e83",
    }
)

# D-220 (owner, 2026-11-30): the public Limited Underground support address that
# testers' problem reports go to. Only this exact address, and only in the one app
# file that sends the report; documentation names it without writing the address.
APPROVED_PUBLIC_CONTACT_EMAIL_SHA256 = frozenset(
    {"9f0b365d1c05d6b5a121da15f8f31126e72ed8b1ee66d6c07ebcabcc5ce5a583"}
)
APPROVED_PUBLIC_CONTACT_PATHS = frozenset(
    {"android/app/src/main/kotlin/io/github/nbjelanovic/otclient/V1SupportScreen.kt"}
)

# Exact supplier-attribution aggregate pinned by the OT-209 SDK inventory.
# Only email findings are exempt; changed bytes or another path lose the exemption.
IMMUTABLE_UPSTREAM_NOTICE_SHA256 = {
    "tests/benchmarks/crypto/OT-209-CANDIDATE-NOTICES-2026-09-12.txt":
        "b3297ea5a6fada91dda74c1470d37c48a065695385c67fa5dfab8b51198fb6c3",
}


def scan_text(path: str, text: str) -> list[str]:
    findings: list[str] = []
    exact_upstream_notice = (
        path in IMMUTABLE_UPSTREAM_NOTICE_SHA256
        and hashlib.sha256(text.encode("utf-8")).hexdigest()
        == IMMUTABLE_UPSTREAM_NOTICE_SHA256[path]
    )
    for match in EMAIL.finditer(text):
        address = match.group(0).lower()
        exact_upstream_attribution = (
            path.startswith(IMMUTABLE_UPSTREAM_ATTRIBUTION_PREFIX)
            and hashlib.sha256(address.encode("utf-8")).hexdigest()
            in IMMUTABLE_UPSTREAM_ATTRIBUTION_EMAIL_SHA256
        )
        approved_public_contact = (
            path in APPROVED_PUBLIC_CONTACT_PATHS
            and hashlib.sha256(address.encode("utf-8")).hexdigest()
            in APPROVED_PUBLIC_CONTACT_EMAIL_SHA256
        )
        if (not address.endswith(ALLOWED_EMAIL_SUFFIXES)
                and not exact_upstream_attribution and not exact_upstream_notice
                and not approved_public_contact):
            line = text.count("\n", 0, match.start()) + 1
            findings.append(f"{path}:{line}: unmasked email address")
    for label, pattern in PATTERNS:
        for match in pattern.finditer(text):
            line = text.count("\n", 0, match.start()) + 1
            findings.append(f"{path}:{line}: {label}")
    return findings


def publication_files(root: Path) -> list[Path]:
    completed = subprocess.run(
        [
            "git",
            "-C",
            str(root),
            "ls-files",
            "-z",
            "--cached",
            "--others",
            "--exclude-standard",
        ],
        check=True,
        capture_output=True,
    )
    return [
        root / item.decode("utf-8", errors="strict")
        for item in completed.stdout.split(b"\0")
        if item
    ]


def scan_repository(root: Path) -> list[str]:
    findings: list[str] = []
    for path in publication_files(root):
        try:
            data = path.read_bytes()
        except FileNotFoundError:
            # A tracked path can be absent during an intentional move. Git still
            # lists the deleted index entry; its replacement is scanned as an
            # untracked path in the same snapshot.
            continue
        if b"\0" in data:
            continue
        text = data.decode("utf-8", errors="replace")
        findings.extend(scan_text(path.relative_to(root).as_posix(), text))
    return findings


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    args = parser.parse_args()
    root = args.root.resolve()
    findings = scan_repository(root)
    if findings:
        print("FAIL: publication-safety findings", file=sys.stderr)
        for finding in findings:
            print(f"  {finding}", file=sys.stderr)
        return 1
    print("PASS: publication-safety tracked-and-untracked-content scan")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
