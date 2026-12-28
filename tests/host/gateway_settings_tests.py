#!/usr/bin/env python3
"""Run the gateway build's settings step (gateway_settings.cmake) on made-up files."""

from __future__ import annotations

import base64
import datetime
from pathlib import Path
import re
import secrets
import subprocess
import tempfile
import unittest

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec, rsa

from heltec_v4_ble_stack_config_tests import cmake_command

ROOT = Path(__file__).resolve().parents[2]
TARGET = ROOT / "firmware/targets/heltec_v4_bench"
EXAMPLE_KEY = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f"
BASE = "wifi_ssid=example-network\nwifi_password=example-password\nserver_host=ts-002.lan\n"


def pem(private, kind=serialization.PrivateFormat.PKCS8) -> str:
    return private.private_bytes(serialization.Encoding.PEM, kind, serialization.NoEncryption()).decode("ascii")


def certificate(private) -> str:
    name = x509.Name([x509.NameAttribute(x509.NameOID.COMMON_NAME, "MeshTrail Server")])
    now = datetime.datetime(2026, 1, 1, tzinfo=datetime.timezone.utc)
    made = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(private.public_key())
            .serial_number(x509.random_serial_number()).not_valid_before(now)
            .not_valid_after(now + datetime.timedelta(days=7300)).sign(private, hashes.SHA256()))
    return made.public_bytes(serialization.Encoding.PEM).decode("ascii")


class GatewaySettings(unittest.TestCase):
    def generate(self, text: str, board: str = "thinknode_g3",
                 server_cert: str | None = None) -> tuple[subprocess.CompletedProcess, dict[str, str]]:
        with tempfile.TemporaryDirectory(prefix="gateway-settings-") as temporary:
            folder = Path(temporary)
            settings, output, script = folder / "made-up.settings", folder / "out.h", folder / "run.cmake"
            settings.write_text(text, encoding="utf-8", newline="\n")
            if server_cert is not None:
                (folder / "server-certificate.pem").write_bytes(server_cert.encode("utf-8"))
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

    def secure(self, server_cert: str, key: str | None = None, rest: str = "", cert_line: str | None = None):
        key = secrets.token_hex(32) if key is None else key
        text = BASE + (cert_line or "server_cert=server-certificate.pem") + f"\ngateway_key={key}\n" + rest
        done, made = self.generate(text, "heltec_v4_3", server_cert)
        said = done.stdout + done.stderr
        for secret in (key, "server-certificate", "example-password"):
            if secret:
                self.assertNotIn(secret, said)
        return done, made, key

    def refused(self, *arguments, **named) -> str:
        done, made, _ = self.secure(*arguments, **named)
        self.assertNotEqual(done.returncode, 0)
        self.assertEqual(made, {})
        return " ".join(done.stderr.split())

    def test_the_secure_link(self) -> None:
        current, following = (certificate(ec.generate_private_key(ec.SECP256R1())) for _ in range(2))
        for text in (current, current + following, "\n" + current + "\n\n" + following + "\n",
                     (current + following).replace("\n", "\r\n")):
            done, made, key = self.secure(text)
            self.assertEqual(done.returncode, 0, done.stderr)
            self.assertEqual(made["OPENTRAIL_GATEWAY_SECURE"], "1")
            self.assertEqual(made["OPENTRAIL_GATEWAY_KEY"], f'"{key}"')
            self.assertEqual(made["OPENTRAIL_GATEWAY_SERVER_PORT"], "8443")
            carried = made["OPENTRAIL_GATEWAY_SERVER_CERT"][1:-1].replace("\\n", "\n")
            self.assertEqual(carried, current + following if following in text.replace("\r", "") else current)
        self.assertEqual(self.secure(current, rest="server_port=9443\n")[1]["OPENTRAIL_GATEWAY_SERVER_PORT"], "9443")
        done, made, _ = self.secure(current, rest="server_port=80\n")
        self.assertEqual((done.returncode, made["OPENTRAIL_GATEWAY_SERVER_PORT"]), (0, "80"))
        self.assertIn("plain port", done.stderr)
        _, made, key = self.secure(current, key="AB" * 32)
        self.assertEqual(made["OPENTRAIL_GATEWAY_KEY"], '"' + "ab" * 32 + '"')

    def test_without_it_the_link_stays_plain(self) -> None:
        done, made = self.generate(BASE)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual((made["OPENTRAIL_GATEWAY_SECURE"], made["OPENTRAIL_GATEWAY_SERVER_CERT"],
                          made["OPENTRAIL_GATEWAY_KEY"], made["OPENTRAIL_GATEWAY_SERVER_PORT"]), ("0", '""', '""', "80"))

    def test_a_private_key_refuses_the_build(self) -> None:
        private = ec.generate_private_key(ec.SECP256R1())
        good = certificate(private)
        for kind in (serialization.PrivateFormat.PKCS8, serialization.PrivateFormat.TraditionalOpenSSL):
            for text in (pem(private, kind), good + pem(private, kind), pem(private, kind) + good):
                self.assertIn("private key", self.refused(text))
        # Also one that is labelled as a certificate.
        for other in (private, rsa.generate_private_key(65537, 2048)):
            for kind in (serialization.PrivateFormat.PKCS8, serialization.PrivateFormat.TraditionalOpenSSL):
                body = re.sub("-----(BEGIN|END) .*?-----", r"-----\1 CERTIFICATE-----", pem(other, kind))
                self.refused(body)
                self.refused(good + body)

    def test_anything_but_one_or_two_certificates_refuses_the_build(self) -> None:
        good = certificate(ec.generate_private_key(ec.SECP256R1()))
        raw = base64.b64decode("".join(good.split("\n")[1:-2])).decode("latin-1")
        for text in ("", "\n", "note\n" + good, good + "note\n", good * 3, good[:200], raw, good.replace("BEGIN", "END")):
            with self.subTest(text=text[:20]):
                self.refused(text)

    def test_the_key_and_the_certificate_go_together(self) -> None:
        good = certificate(ec.generate_private_key(ec.SECP256R1()))
        key = secrets.token_hex(32)
        for line in ("server_cert=server-certificate.pem\n", f"gateway_key={key}\n"):
            done, made = self.generate(BASE + line, "heltec_v4_3", good)
            self.assertNotEqual(done.returncode, 0)
            self.assertEqual(made, {})
            self.assertNotIn(key, done.stdout + done.stderr)
        for line in ("server_cert=", "server_cert=another.pem", "server_cert=."):
            self.assertIn("not found", self.refused(good, cert_line=line))

    def test_a_malformed_key_refuses_the_build(self) -> None:
        good = certificate(ec.generate_private_key(ec.SECP256R1()))
        key = secrets.token_hex(32)
        for wrong in ("", key[1:], key + "0", key[:-1] + "g", key[:32] + " " + key[33:], "0x" + key[2:], EXAMPLE_KEY):
            with self.subTest(size=len(wrong)):
                self.assertIn("gateway_key", self.refused(good, key=wrong))

    def test_the_template_builds(self) -> None:
        template = (TARGET / "gateway.settings.example").read_text(encoding="utf-8")
        self.assertEqual(self.region(template), "0")
        self.assertEqual(self.region(template.replace("# region=us915", "region=us915")), "1")


if __name__ == "__main__":
    unittest.main()
