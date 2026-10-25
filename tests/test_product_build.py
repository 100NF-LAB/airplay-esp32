"""Exercise product isolation and release safety without an ESP-IDF installation."""

import importlib.util
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

SPEC = importlib.util.spec_from_file_location("product_build", Path(__file__).resolve().parents[1] / "scripts" / "product.py")
product = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(product)


class ProductBuildTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.root = Path(self.temporary.name)
        self.root_patch = patch.object(product, "ROOT", self.root)
        self.root_patch.start()

    def tearDown(self):
        self.root_patch.stop()
        self.temporary.cleanup()

    def test_clean_cannot_delete_parent_or_source(self):
        parent = self.root / "build" / "products"
        directory = parent / "anyplay-cube"
        directory.mkdir(parents=True)
        with self.assertRaises(ValueError):
            product.remove_generated(parent, parent)
        with self.assertRaises(ValueError):
            product.remove_generated(self.root, parent)
        product.remove_generated(directory, parent)
        self.assertFalse(directory.exists())
        self.assertTrue(parent.exists())

    def test_product_staging_switch_removes_old_assets_and_keeps_source(self):
        source = self.root / "data" / "www"
        source.mkdir(parents=True)
        (source / "anyplay.js").write_text("scan();", encoding="utf-8")
        for asset in ("software-eq.html", "software-eq.js", "software-eq.css"):
            (source / asset).write_text("Cube software EQ", encoding="utf-8")
        (source / "index.html").write_text("shared", encoding="utf-8")
        (self.root / "version.txt").write_text("1.2.3\n")
        for name, version in (("anyplay-cube", "0.1.0"), ("dspbox-pro", "0.7.8")):
            directory = self.root / "products" / name
            directory.mkdir(parents=True)
            (directory / "version.txt").write_text(version)
        target = self.root / "build" / "product-data"
        product.stage_assets("anyplay-cube", target)
        self.assertTrue((target / "www" / "anyplay.js").exists())
        self.assertTrue((target / "www" / "software-eq.js").exists())
        (target / "www" / "old.txt").write_text("stale")
        product.stage_assets("dspbox-pro", target)
        self.assertFalse((target / "www" / "anyplay.js").exists())
        for asset in ("software-eq.html", "software-eq.js", "software-eq.css"):
            self.assertFalse((target / "www" / asset).exists())
        self.assertFalse((target / "www" / "old.txt").exists())
        metadata = json.loads((target / "www" / "product-manifest.json").read_text())
        self.assertEqual(metadata["product_id"], "dspbox-pro")
        self.assertEqual(metadata["product_version"], "0.7.8")
        self.assertEqual(metadata["webui_schema"], 3)
        self.assertTrue((source / "anyplay.js").exists())

    def test_staging_rejects_unrecognized_nonempty_directory(self):
        target = self.root / "product-data"
        target.mkdir()
        (target / "valuable.txt").write_text("preserve")
        with self.assertRaises(ValueError):
            product.stage_assets("anyplay-cube", target)
        self.assertTrue((target / "valuable.txt").exists())

    def test_segments_must_skip_nvs_keys_and_cannot_overlap(self):
        small = self.root / "segment.bin"
        small.write_bytes(b"\xff" * 4096)
        product.validate_flash_segments([(0, small), (0x8000, small), (0x20000, small), (0x620000, small)])
        for segments in ([(0x9000, small)], [(0x1C000, small)], [(0, small), (0x100, small)], [(0x1000000, small)]):
            with self.subTest(segments=segments), self.assertRaises(ValueError):
                product.validate_flash_segments(segments)

    def test_app_identity_checks_binary_descriptor(self):
        firmware = self.root / "app.bin"
        raw = bytearray(112)
        raw[0] = 0xE9
        struct.pack_into("<I", raw, 32, 0xABCD5432)
        raw[48:53] = b"0.7.8"
        raw[80:90] = b"dspbox-pro"
        firmware.write_bytes(raw)
        self.assertEqual(product.app_identity(firmware), ("dspbox-pro", "0.7.8"))
        firmware.write_bytes(raw[:111])
        with self.assertRaises(ValueError):
            product.app_identity(firmware)

    def test_partition_table_preserves_exact_migration_layout(self):
        rows = [("nvs", 1, 2, 0x9000, 0x10000), ("otadata", 1, 0, 0x19000, 0x2000),
                ("phy_init", 1, 1, 0x1B000, 0x1000), ("nvs_key", 1, 4, 0x1C000, 0x1000),
                ("ota_0", 0, 0x10, 0x20000, 0x300000), ("ota_1", 0, 0x11, 0x320000, 0x300000),
                ("storage", 1, 0x82, 0x620000, 0x1E0000)]
        raw = b"".join(struct.pack("<HBBII16sI", 0x50AA, kind, subtype, address, size, name.encode(), 0)
                       for name, kind, subtype, address, size in rows)
        table = self.root / "partition-table.bin"
        table.write_bytes(raw + b"\xff" * 32)
        product.validate_partition_table(table)
        corrupt = bytearray(raw)
        struct.pack_into("<I", corrupt, 4, 0xA000)
        table.write_bytes(corrupt)
        with self.assertRaises(ValueError):
            product.validate_partition_table(table)

    def test_transmitter_provenance_and_hash_are_required(self):
        tx = self.root / "tx"
        tx.mkdir()
        binary = tx / "tx.bin"
        binary.write_bytes(b"transmitter")
        manifest_path = tx / "source.json"
        manifest = {"version": "1.2.0", "protocol": "A2DP-UART/1.2",
                    "source": {"commit": "a" * 40, "dirty": False},
                    "artifacts": [{"file": "tx.bin", "sha256": product.sha256(binary)}]}
        product.write_json(manifest_path, manifest)
        product.copy_transmitter(manifest_path, self.root / "combined")
        self.assertEqual((self.root / "combined" / "tx.bin").read_bytes(), b"transmitter")
        manifest["source"]["dirty"] = True
        product.write_json(manifest_path, manifest)
        with self.assertRaises(ValueError):
            product.copy_transmitter(manifest_path, self.root / "dirty")
        manifest["source"]["dirty"] = False
        manifest["artifacts"][0]["sha256"] = "0" * 64
        product.write_json(manifest_path, manifest)
        with self.assertRaises(ValueError):
            product.copy_transmitter(manifest_path, self.root / "corrupt")

    def test_transmitter_paths_cannot_escape_bundle(self):
        tx = self.root / "tx"
        tx.mkdir()
        binary = self.root / "outside.bin"
        binary.write_bytes(b"outside")
        manifest_path = tx / "source.json"
        product.write_json(manifest_path, {
            "version": "1.2.0", "protocol": "A2DP-UART/1.2",
            "source": {"commit": "b" * 40, "dirty": False},
            "artifacts": [{"file": "../outside.bin", "sha256": product.sha256(binary)}],
        })
        with self.assertRaises(ValueError):
            product.copy_transmitter(manifest_path, self.root / "escape")


if __name__ == "__main__":
    unittest.main()
