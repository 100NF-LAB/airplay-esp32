"""Build/flash orchestration tests. Serial operations are always substituted."""
import contextlib
import io
import json
import os
from pathlib import Path
import shlex
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import firmware


class FirmwareFlowTests(unittest.TestCase):
    def setUp(self):
        self.chain = firmware.Toolchain(Path(sys.executable), Path("idf with space"), Path("tools"), {})

    def args(self, action="build-flash", *extra):
        args = firmware.parser().parse_args(["--product", "anyplay-cube", "--action", action,
                                            "--port", "COM12", "--baud", "460800", *extra])
        return args

    def test_interactive_model_action_port_and_build_mode(self):
        args = firmware.parser().parse_args([])
        with patch.object(firmware, "serial_ports", return_value=[{"device": "COM12", "description": "S3"}]), \
                patch("builtins.input", side_effect=["9", "2", "2", "2", "1", "bad", "115200"]), \
                contextlib.redirect_stdout(io.StringIO()):
            firmware.interactive(args, self.chain)
        self.assertEqual((args.product, args.action, args.fresh, args.port, args.baud),
                         ("dspbox-pro", "build-flash", True, "COM12", 115200))

    def test_interactive_no_ports_allows_explicit_manual_port(self):
        args = firmware.parser().parse_args([])
        with patch.object(firmware, "serial_ports", return_value=[]), \
                patch("builtins.input", side_effect=["1", "3", "1", "/dev/ttyUSB0", ""]), \
                contextlib.redirect_stdout(io.StringIO()):
            firmware.interactive(args, self.chain)
        self.assertEqual((args.port, args.baud), ("/dev/ttyUSB0", 460800))

    def test_no_arguments_enters_menu_and_prints_reusable_command(self):
        with patch.object(firmware.sys.stdin, "isatty", return_value=True), \
                patch.object(firmware, "prepare_toolchain", return_value=self.chain), \
                patch("builtins.input", side_effect=["2", "1", "1"]), \
                patch.object(firmware, "run_action") as execute, \
                contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(firmware.main([]), 0)
        self.assertEqual(execute.call_args.args[0].product, "dspbox-pro")
        self.assertIn("--product dspbox-pro --action build", output.getvalue())

    def test_reusable_posix_command_roundtrips_special_paths(self):
        args = self.args("build-flash", "--fresh")
        self.chain.idf_path = Path("folder with 'quotes' and $(anything)")
        command = shlex.split(firmware.reusable_command(args, self.chain, windows=False))
        self.assertEqual(command[command.index("--idf-path") + 1], str(self.chain.idf_path))
        self.assertIn("--fresh", command)
        self.assertEqual(command[command.index("--port") + 1], "COM12")
        windows = firmware.reusable_command(args, self.chain, windows=True)
        self.assertTrue(windows.startswith("& "))
        self.assertIn("'folder with ''quotes'' and $(anything)'", windows)

    def test_dry_run_never_builds_or_opens_a_device(self):
        with patch.object(firmware, "invoke") as run, \
                patch.object(firmware.product, "verified_flash_build") as verify, \
                contextlib.redirect_stdout(io.StringIO()):
            firmware.run_action(self.args("build-flash", "--dry-run"), self.chain)
        run.assert_not_called()
        verify.assert_not_called()

    def test_failed_build_cannot_reach_flash(self):
        with patch.object(firmware, "invoke", side_effect=subprocess.CalledProcessError(2, "build")) as run, \
                patch.object(firmware.product, "verified_flash_build") as verify, \
                contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaises(subprocess.CalledProcessError):
                firmware.run_action(self.args(), self.chain)
        self.assertEqual(run.call_count, 1)
        verify.assert_not_called()

    def test_flash_probe_rejection_and_verify_rejection_cannot_write(self):
        metadata = {"product_version": "0.1.0", "source": {"commit": "a" * 40, "dirty": True}}
        for failure in [subprocess.CalledProcessError(2, "wrong chip"), "Detected flash size: 4MB\n", "unknown"]:
            with self.subTest(failure=failure), \
                    patch.object(firmware.product, "verified_flash_build", return_value=(metadata, [])), \
                    patch.object(firmware, "invoke", side_effect=[failure] if isinstance(failure, Exception) else None,
                                 return_value=failure) as run, contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaises((ValueError, subprocess.CalledProcessError)):
                    firmware.run_action(self.args("flash"), self.chain)
                self.assertEqual(run.call_count, 1)
                self.assertEqual(run.call_args.args[0][-1], "flash_id")
        with patch.object(firmware.product, "verified_flash_build", side_effect=ValueError("changed")), \
                patch.object(firmware, "invoke") as run, contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaises(ValueError):
                firmware.run_action(self.args("flash"), self.chain)
        run.assert_not_called()

    def test_flash_revalidates_after_probe_and_writes_exact_segments(self):
        segments = [(0x20000, Path("model image.bin")), (0x620000, Path("paired storage.bin"))]
        metadata = {"product_version": "0.1.0", "source": {"commit": "a" * 40, "dirty": False}}
        with patch.object(firmware.product, "verified_flash_build", return_value=(metadata, segments)) as verify, \
                patch.object(firmware, "invoke", side_effect=["Chip is ESP32-S3\nDetected flash size: 16MB\n", None]) as run, \
                contextlib.redirect_stdout(io.StringIO()):
            firmware.run_action(self.args("flash"), self.chain)
        self.assertEqual(verify.call_count, 2)
        command = run.call_args.args[0]
        self.assertEqual(command[-4:], ["0x20000", segments[0][1], "0x620000", segments[1][1]])
        self.assertIn("hard_reset", command)
        self.assertNotIn("erase_flash", command)

    def test_failure_prints_replay_and_nonzero_exit(self):
        with patch.object(firmware, "prepare_toolchain", return_value=self.chain), \
                patch.object(firmware, "run_action", side_effect=ValueError("test error")), \
                contextlib.redirect_stdout(io.StringIO()) as output, contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(firmware.main(["--product", "anyplay-cube", "--action", "build"]), 1)
        self.assertIn("--action build", output.getvalue())

    def test_flash_requires_port_before_toolchain_or_device_access(self):
        with patch.object(firmware, "prepare_toolchain") as prepare, contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(firmware.main(["--product", "anyplay-cube", "--action", "flash"]), 1)
        prepare.assert_not_called()

    def test_changed_build_after_probe_cannot_write(self):
        metadata = {"product_version": "0.1.0", "source": {"commit": "a" * 40, "dirty": True}}
        with patch.object(firmware.product, "verified_flash_build", side_effect=[(metadata, []), ValueError("changed")]), \
                patch.object(firmware, "invoke", return_value="Chip is ESP32-S3\nDetected flash size: 16MB\n") as run, \
                contextlib.redirect_stdout(io.StringIO()):
            with self.assertRaisesRegex(ValueError, "changed"):
                firmware.run_action(self.args("flash"), self.chain)
        self.assertEqual(run.call_count, 1)

    def test_c5_build_probe_write_and_reusable_command(self):
        args = self.args("build-flash", "--chip", "esp32c5", "--fresh")
        metadata = {"product_version": "0.1.0", "source": {"commit": "a" * 40, "dirty": False}}
        segments = [(0x2000, Path("boot.bin")), (0x20000, Path("app.bin"))]
        probe = "Chip type:          ESP32-C5 (revision v1.0)\nDetected flash size: 16MB\n"
        with patch.object(firmware.product, "verified_flash_build", return_value=(metadata, segments)) as verify, \
                patch.object(firmware, "invoke", side_effect=[None, probe, None]) as run, \
                contextlib.redirect_stdout(io.StringIO()):
            firmware.run_action(args, self.chain)
        self.assertEqual(verify.call_count, 2)
        verify.assert_called_with("anyplay-cube", chip="esp32c5")
        for call in run.call_args_list:
            command = call.args[0]
            self.assertEqual(command[command.index("--chip") + 1], "esp32c5")
        self.assertEqual(command[-4:], ["0x2000", segments[0][1], "0x20000", segments[1][1]])
        self.assertIn("--chip esp32c5", firmware.reusable_command(args, self.chain))

    def test_c5_rejects_wrong_chip_and_small_flash(self):
        args = self.args("flash", "--chip", "esp32c5")
        metadata = {"product_version": "0.1.0", "source": {"commit": "a" * 40, "dirty": False}}
        for probe in ("Chip type: ESP32-S3\nDetected flash size: 16MB",
                      "Chip type: ESP32-C5\nDetected flash size: 8MB"):
            with self.subTest(probe=probe), patch.object(firmware.product, "verified_flash_build",
                                                         return_value=(metadata, [])), \
                    patch.object(firmware, "invoke", return_value=probe) as run, \
                    contextlib.redirect_stdout(io.StringIO()), self.assertRaises(ValueError):
                firmware.run_action(args, self.chain)
            self.assertEqual(run.call_count, 1)

    def test_c5_cannot_enter_manufacturing(self):
        for arguments in (["--target", "pair"], ["--security-profile", "security-test"],
                          ["--security-profile", "production"], ["--auto-detect"]):
            with self.subTest(arguments=arguments), patch.object(firmware, "prepare_toolchain") as prepare, \
                    contextlib.redirect_stderr(io.StringIO()):
                result = firmware.main(["--product", "anyplay-cube", "--action", "build",
                                        "--chip", "esp32c5", "--dry-run", *arguments])
                self.assertEqual(result, 1)
                prepare.assert_not_called()

    def test_explicit_wrong_idf_is_rejected(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            version = directory / "tools/cmake/version.cmake"
            version.parent.mkdir(parents=True)
            version.write_text("set(IDF_VERSION_MAJOR 6)\nset(IDF_VERSION_MINOR 1)\nset(IDF_VERSION_PATCH 0)\n")
            with self.assertRaisesRegex(ValueError, "5.5.5"):
                firmware.find_idf(directory)

    def test_nonterminal_menu_fails_without_starting_work(self):
        with patch.object(firmware.sys.stdin, "isatty", return_value=False), \
                patch.object(firmware, "prepare_toolchain") as prepare, contextlib.redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit) as caught:
                firmware.main([])
        self.assertEqual(caught.exception.code, 2)
        prepare.assert_not_called()


class FlashArtifactTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        patcher = patch.object(firmware.product, "ROOT", self.root)
        patcher.start()
        self.addCleanup(patcher.stop)
        self.snapshot = {"commit": "a" * 40, "dirty": True, "inputs_sha256": "b" * 64, "submodules": []}
        patcher = patch.object(firmware.product, "source_snapshot", return_value=self.snapshot)
        patcher.start()
        self.addCleanup(patcher.stop)
        self.build = self.root / "build/products/anyplay-cube"
        self.build.mkdir(parents=True)
        versions = self.root / "products/anyplay-cube"
        versions.mkdir(parents=True)
        (versions / "version.txt").write_text("0.1.0")
        (self.root / "dependencies.lock").write_text("pinned")
        (self.build / "sdkconfig").write_text("config")
        rows = [("nvs", 1, 2, 0x9000, 0x10000), ("otadata", 1, 0, 0x19000, 0x2000),
                ("phy_init", 1, 1, 0x1B000, 0x1000), ("nvs_key", 1, 4, 0x1C000, 0x1000),
                ("ota_0", 0, 0x10, 0x20000, 0x300000), ("ota_1", 0, 0x11, 0x320000, 0x300000),
                ("storage", 1, 0x82, 0x620000, 0x1E0000)]
        (self.build / "partitions.bin").write_bytes(b"".join(
            struct.pack("<HBBII16sI", 0x50AA, kind, subtype, offset, size, name.encode(), 0)
            for name, kind, subtype, offset, size in rows))
        raw = bytearray(112)
        raw[0] = 0xE9
        struct.pack_into("<H", raw, 12, 0x09)
        struct.pack_into("<I", raw, 32, 0xABCD5432)
        raw[48:53], raw[80:112] = b"0.1.0", b"anyplay-cube".ljust(32, b"\0")
        (self.build / "app.bin").write_bytes(raw)
        (self.build / "boot.bin").write_bytes(raw[:24])
        for name in ("ota.bin", "storage.bin"):
            (self.build / name).write_bytes(b"image")
        self.flash = {"flash_settings": {"flash_mode": "dio", "flash_size": "16MB", "flash_freq": "80m"},
                      "flash_files": {"0x0": "boot.bin", "0x8000": "partitions.bin", "0x19000": "ota.bin",
                                      "0x20000": "app.bin", "0x620000": "storage.bin"}}
        firmware.product.write_json(self.build / "flasher_args.json", self.flash)
        self.metadata = {"product_id": "anyplay-cube", "product_version": "0.1.0", "idf_version": "5.5.5",
                         "source": self.snapshot, "sdkconfig_sha256": firmware.product.sha256(self.build / "sdkconfig"),
                         "dependencies_lock_sha256": firmware.product.sha256(self.root / "dependencies.lock"),
                         "flasher_args_sha256": firmware.product.sha256(self.build / "flasher_args.json"),
                         "flash_artifacts": [{"address": hex(address), "file": path.name, "bytes": path.stat().st_size,
                                              "sha256": firmware.product.sha256(path)}
                                             for address, path in firmware.product.flash_segments("anyplay-cube")]}
        self.save_metadata()

    def save_metadata(self):
        firmware.product.write_json(self.build / "product-build.json", self.metadata)

    def test_valid_current_build_and_paired_images(self):
        metadata, segments = firmware.product.verified_flash_build("anyplay-cube")
        self.assertEqual(metadata["source"], self.snapshot)
        self.assertEqual([offset for offset, _ in segments], [0, 0x8000, 0x19000, 0x20000, 0x620000])

    def test_c5_uses_separate_build_and_validates_both_chip_headers(self):
        c5 = firmware.product.build_dir("anyplay-cube", chip="esp32c5")
        self.assertEqual(c5, self.root / "build/products/anyplay-cube-esp32c5")
        self.assertNotEqual(c5, self.build)
        c5.mkdir()
        for path in self.build.iterdir():
            (c5 / path.name).write_bytes(path.read_bytes())
        self.flash["flash_files"]["0x2000"] = self.flash["flash_files"].pop("0x0")
        self.flash["extra_esptool_args"] = {"chip": "esp32c5"}
        firmware.product.write_json(c5 / "flasher_args.json", self.flash)
        for name in ("boot.bin", "app.bin"):
            with self.assertRaisesRegex(ValueError, "esp32c5 image"):
                firmware.product.flash_segments("anyplay-cube", chip="esp32c5")
            image = bytearray((c5 / name).read_bytes())
            struct.pack_into("<H", image, 12, 0x17)
            (c5 / name).write_bytes(image)
        (self.root / "version.txt").write_text("0.3.0")
        lock = self.root / "config/dependencies.esp32c5.lock"
        lock.parent.mkdir()
        lock.write_text("C5 lock")
        with patch.object(firmware.product, "idf_tool", return_value=Path("idf.py")), \
                patch.object(firmware.product, "run") as build:
            firmware.product.build("anyplay-cube", chip="esp32c5")
            self.assertIn("IDF_TARGET=esp32c5", build.call_args.args[0])
            self.assertIn("AIRPLAY_PRODUCT=anyplay-cube", build.call_args.args[0])
        metadata, segments = firmware.product.verified_flash_build("anyplay-cube", chip="esp32c5")
        self.assertEqual((metadata["chip"], metadata["idf_version"]), ("esp32c5", "6.1.0"))
        self.assertEqual([addr for addr, _ in segments], [0x2000, 0x8000, 0x19000, 0x20000, 0x620000])
        lock.write_text("other lock")
        with self.assertRaisesRegex(ValueError, "configuration changed"):
            firmware.product.verified_flash_build("anyplay-cube", chip="esp32c5")
        self.assertEqual(firmware.product.verified_flash_build("anyplay-cube")[1][0][0], 0)

    def test_modified_image_or_config_is_rejected(self):
        for file in ("app.bin", "storage.bin", "boot.bin", "sdkconfig"):
            with self.subTest(file=file):
                path = self.build / file
                original = path.read_bytes()
                path.write_bytes(original + b"changed")
                with self.assertRaises(ValueError):
                    firmware.product.verified_flash_build("anyplay-cube")
                path.write_bytes(original)

    def test_old_unhashed_or_stale_source_build_is_rejected(self):
        del self.metadata["flash_artifacts"]
        self.save_metadata()
        with self.assertRaisesRegex(ValueError, "rebuild"):
            firmware.product.verified_flash_build("anyplay-cube")
        self.metadata["source"] = dict(self.snapshot, inputs_sha256="changed")
        self.save_metadata()
        with self.assertRaisesRegex(ValueError, "rebuild"):
            firmware.product.verified_flash_build("anyplay-cube")

    def test_cross_product_image_and_path_escape_are_rejected(self):
        self.flash["flash_files"]["0x0"] = "../outside.bin"
        firmware.product.write_json(self.build / "flasher_args.json", self.flash)
        with self.assertRaisesRegex(ValueError, "outside"):
            firmware.product.flash_segments("anyplay-cube")
        self.flash["flash_files"]["0x0"] = "boot.bin"
        firmware.product.write_json(self.build / "flasher_args.json", self.flash)
        path = self.build / "app.bin"
        raw = bytearray(path.read_bytes())
        raw[80:112] = b"dspbox-pro".ljust(32, b"\0")
        path.write_bytes(raw)
        with self.assertRaisesRegex(ValueError, "descriptor"):
            firmware.product.flash_segments("anyplay-cube")


if __name__ == "__main__":
    unittest.main()
