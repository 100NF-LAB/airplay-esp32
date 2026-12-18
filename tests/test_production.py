"""Security boundaries and wire compatibility; no serial device or cloud is used."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import firmware
import manufacturing
import production


class ManufacturingSafetyTests(unittest.TestCase):
    def test_profiles_reject_automatic_efuse_in_development(self):
        for flag in ("CONFIG_SECURE_BOOT", "CONFIG_SECURE_FLASH_ENC_ENABLED", "CONFIG_SECURE_DISABLE_ROM_DL_MODE",
                     "CONFIG_SECURE_ENABLE_SECURE_ROM_DL_MODE"):
            with self.subTest(flag=flag), self.assertRaisesRegex(ValueError, "Development"):
                production.validate_profile("development", flag + "=y\n")
        with self.assertRaises(ValueError):
            production.validate_profile("production", "CONFIG_SECURE_BOOT=y\nCONFIG_SECURE_FLASH_ENC_ENABLED=y")

    def test_security_gate_requires_every_selected_mac_and_literal_confirmation(self):
        devices = [{"mac": "aa:00:00:00:00:01"}, {"mac": "aa:00:00:00:00:02"}]
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "allow.json"
            path.write_text(json.dumps({"macs": [devices[0]["mac"]]}))
            with self.assertRaisesRegex(ValueError, "Every selected"):
                production.authorize_security("production", devices, path, "SECURE " + devices[0]["mac"])
            path.write_text(json.dumps({"macs": [d["mac"] for d in devices]}))
            with self.assertRaisesRegex(ValueError, "exactly"):
                production.authorize_security("production", devices, path, "yes")
            production.authorize_security("production", devices, path, "SECURE aa:00:00:00:00:01 aa:00:00:00:00:02")

    def test_probe_selects_original_esp32_and_s3_and_rejects_ambiguity(self):
        s3 = manufacturing.parse_probe("COM12", "Chip is ESP32-S3 (revision v0.2)\nMAC: aa:00:00:00:00:01\nDetected flash size: 16MB")
        tx = manufacturing.parse_probe("COM3", "Chip is ESP32-D0WD-V3 (revision v3.1)\nMAC: aa:00:00:00:00:02\nDetected flash size: 4MB")
        self.assertEqual((s3["role"], tx["role"], tx["revision"]), ("s3", "wroom", 301))
        self.assertEqual(len(manufacturing.select_devices([s3, tx], "pair")), 2)
        with self.assertRaisesRegex(ValueError, "exactly one"):
            manufacturing.select_devices([s3, dict(s3, port="COM13"), tx], "pair")
        with self.assertRaises(ValueError):
            manufacturing.parse_probe("COM2", "ESP32-C3\nMAC: aa:00:00:00:00:03\nDetected flash size: 4MB")

    def test_presecured_chip_cannot_be_reflashed_even_in_development(self):
        base = {"SECURE_BOOT_EN": {"raw_value": "0x0"}, "SPI_BOOT_CRYPT_CNT": {"raw_value": "0x0"}}
        manufacturing.validate_blank_security_summary("logs\n" + json.dumps(base), "s3")
        base["SPI_BOOT_CRYPT_CNT"]["raw_value"] = "0x2"
        with self.assertRaisesRegex(ValueError, "already"):
            manufacturing.validate_blank_security_summary(json.dumps(base), "s3")
        with self.assertRaisesRegex(ValueError, "Incomplete"):
            manufacturing.validate_blank_security_summary("{}", "wroom")

    def test_dry_run_has_no_build_probe_key_or_network_effects(self):
        args = firmware.parser().parse_args(["--product", "anyplay-cube", "--action", "build-flash",
                                             "--target", "pair", "--security-profile", "production", "--dry-run"])
        with patch.object(firmware, "prepare_toolchain") as toolchain, patch.object(firmware, "invoke") as invoke, \
                patch.object(production, "new_identity") as identity, patch.object(manufacturing, "api_post") as network:
            manufacturing.run(args, firmware)
        for function in (toolchain, invoke, identity, network):
            function.assert_not_called()

    def test_signed_first_boot_security_readback_is_mandatory(self):
        good = {"profile": "production", "secure_boot": True, "flash_encryption": True,
                "download_disabled": True, "jtag_disabled": True}
        manufacturing.verify_receipt_state(good, "production")
        for flag in ("secure_boot", "flash_encryption", "download_disabled", "jtag_disabled"):
            with self.subTest(flag=flag), self.assertRaises(ValueError):
                manufacturing.verify_receipt_state(dict(good, **{flag: False}), "production")

    def test_factory_wire_preserves_authorization_journal_area(self):
        identity = {"device_id": "test", "auth_key": "test-only"}
        blob = production.identity_image(identity, 0x6000)
        self.assertEqual(blob[:8], b"NFID1\r\n\0")
        size, = struct.unpack_from("<I", blob, 8)
        self.assertEqual(json.loads(blob[12:12 + size]), identity)
        self.assertEqual(blob[0x4000:], b"\xff" * 0x2000)
        with self.assertRaises(ValueError):
            production.identity_image({"key": "x" * 0x4000}, 0x6000)


try:
    production.crypto()
    HAS_CRYPTO = True
except ValueError:
    HAS_CRYPTO = False


@unittest.skipUnless(HAS_CRYPTO, "Run with ESP-IDF Python or install requirements-production.txt")
class EncryptedDistributionTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.identity = production.new_identity("s3", "aa:00:00:00:00:01")
        cls.wrong = production.new_identity("wroom", "aa:00:00:00:00:02")
        cls.meta = {"product_id": "anyplay-cube", "chip": "esp32s3", "version": "1.2.3", "security_profile": "production"}
        cls.payload = b"signed ESP test image" * 1024

    def encrypt(self):
        return production.encrypt_envelope(self.payload, self.meta,
                                             {self.identity["device_id"]: self.identity["decrypt_public_key"].encode()})

    def test_rsa_oaep_gcm_roundtrip_and_recipient_isolation(self):
        envelope = self.encrypt()
        header, plaintext = production.decrypt_envelope(envelope, self.identity["device_id"], self.identity["decrypt_key"].encode())
        self.assertEqual(plaintext, self.payload)
        self.assertEqual(header["plaintext_sha256"], production.digest(self.payload))
        self.assertNotIn(self.payload, envelope)
        with self.assertRaises(ValueError):
            production.decrypt_envelope(envelope, self.wrong["device_id"], self.wrong["decrypt_key"].encode())
        with self.assertRaises(Exception):
            production.decrypt_envelope(envelope, self.identity["device_id"], self.wrong["decrypt_key"].encode())

    def test_tamper_header_ciphertext_and_tag_are_rejected(self):
        original = self.encrypt()
        _, offset = production.envelope_header(original)
        for position in (4, 8, original.index(b"1.2.3"), offset, len(original) - 1):
            changed = bytearray(original)
            changed[position] ^= 1
            with self.subTest(position=position), self.assertRaises(Exception):
                production.decrypt_envelope(bytes(changed), self.identity["device_id"], self.identity["decrypt_key"].encode())

    def test_der_p256_wrapper_and_wrong_key(self):
        wrapper = production.signed_wrapper({"nonce": "test", "device_id": "test"}, self.identity["auth_key"].encode())
        self.assertEqual(production.verify_wrapper(wrapper, self.identity["auth_public_key"].encode())["nonce"], "test")
        with self.assertRaises(Exception):
            production.verify_wrapper(wrapper, self.wrong["auth_public_key"].encode())

    def test_release_bundle_contains_only_encrypted_payload_and_signed_manifest(self):
        spec = {"release_id": "test", "product_id": "anyplay-cube", "version": "1.2.3",
                "channel": "stable", "security_profile": "production"}
        bundle = production.release_bundle(spec, {"s3": {"image": self.payload}},
                                            self.identity["decrypt_public_key"].encode(), self.identity["auth_key"].encode())
        manifest = production.verify_wrapper(bundle["manifest"], self.identity["auth_public_key"].encode())
        envelope = production.unb64(bundle["artifacts"][0]["data"])
        self.assertEqual(manifest["artifacts"][0]["sha256"], production.digest(envelope))
        _, plaintext = production.decrypt_envelope(envelope, "cloud-ingest", self.identity["decrypt_key"].encode())
        self.assertEqual(plaintext, self.payload)
        with self.assertRaises(ValueError):
            production.release_bundle(dict(spec, security_profile="development"), {"s3": {"image": self.payload}},
                                      self.identity["decrypt_public_key"].encode(), self.identity["auth_key"].encode())


if __name__ == "__main__":
    unittest.main()
