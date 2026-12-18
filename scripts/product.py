#!/usr/bin/env python3
"""Reproducible product builds and offline release packages (Python 3.10+).

Use ESP-IDF 5.5.5 for S3 or 6.1 for C5. No command flashes or publishes.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
from datetime import datetime, timezone
from typing import NamedTuple

if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
import production

ROOT = Path(__file__).resolve().parents[1]
PRODUCTS = {"anyplay-cube": "ANYPLAY Cube", "dspbox-pro": "DSPBOX Pro"}
IDF_VERSION = "5.5.5"
PROTOCOL = "A2DP-UART/1.2"


class Chip(NamedTuple):
    idf_version: str
    image_id: int
    bootloader_offset: int
    lock: str


CHIPS = {
    "esp32s3": Chip(IDF_VERSION, 0x09, 0, "dependencies.lock"),
    "esp32c5": Chip("6.1.0", 0x17, 0x2000, "config/dependencies.esp32c5.lock"),
}


def run(args, *, cwd=ROOT, capture=False):
    return subprocess.run(
        [str(x) for x in args], cwd=cwd, check=True,
        stdout=subprocess.PIPE if capture else None,
        text=True, encoding="utf-8", errors="replace",
    ).stdout


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def write_json(path, value):
    Path(path).write_text(json.dumps(value, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")


def product_version(product):
    version = (ROOT / "products" / product / "version.txt").read_text().strip()
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        raise ValueError(f"Invalid product version: {version!r}")
    return version


def build_dir(product, profile="development", chip="esp32s3"):
    if chip not in CHIPS or (chip == "esp32c5" and profile != "development"):
        raise ValueError("Unsupported chip/security profile; C5 supports development only")
    name = product if chip == "esp32s3" else f"{product}-{chip}"
    base = ROOT / "build" / "products" / name
    return base if profile == "development" else base / profile


def remove_generated(path, parent):
    """Delete only a verified descendant of the explicitly generated directory."""
    path, parent = Path(path).resolve(), Path(parent).resolve()
    if path == parent or not path.is_relative_to(parent):
        raise ValueError(f"Refusing to remove outside generated directory: {path}")
    if path.exists():
        shutil.rmtree(path)


def check_idf_version(version, chip):
    expected = CHIPS[chip].idf_version
    # idf.py reports an exact .0 release without its patch number.
    match = re.fullmatch(r"ESP-IDF v?(\d+\.\d+)(\.\d+)?", version)
    if not match or match[1] + (match[2] or ".0") != expected:
        raise ValueError(f"Expected ESP-IDF {expected} for {chip}; got {version}")


def idf_tool(chip="esp32s3"):
    idf_path = os.environ.get("IDF_PATH")
    if not idf_path:
        raise ValueError(f"Export ESP-IDF {CHIPS[chip].idf_version} first (IDF_PATH is not set)")
    idf_py = Path(idf_path) / "tools" / "idf.py"
    version = run([sys.executable, idf_py, "--version"], capture=True).strip()
    check_idf_version(version, chip)
    return idf_py


def source_snapshot():
    """Identify actual build inputs, including uncommitted and untracked source."""
    commit = run(["git", "rev-parse", "HEAD"], capture=True).strip()
    status = run(["git", "status", "--porcelain", "--untracked-files=all"], capture=True)
    names = run(["git", "ls-files", "--cached", "--others", "--exclude-standard", "-z"], capture=True)
    digest = hashlib.sha256()
    for name in sorted(set(names.split("\0")) - {""}):
        path = ROOT / name
        # Gitlink contents are represented by the recursive status below.
        if path.is_file():
            digest.update(name.encode("utf-8") + b"\0" + bytes.fromhex(sha256(path)))
        elif not path.exists():
            digest.update(name.encode("utf-8") + b"\0deleted")
    submodules = run(["git", "submodule", "status", "--recursive"], capture=True).strip()
    if any(line.startswith(("-", "+", "U")) for line in submodules.splitlines()):
        raise ValueError("Initialize pinned submodules before building: git submodule update --init --recursive")
    # A dirty submodule cannot be described by its gitlink SHA alone.
    submodule_status = run(
        ["git", "submodule", "foreach", "--quiet", "--recursive", "git status --porcelain --untracked-files=all"],
        capture=True,
    ).strip()
    if submodule_status:
        raise ValueError("Product builds require clean, pinned submodule worktrees")
    digest.update(submodules.encode("utf-8"))
    return {"commit": commit, "dirty": bool(status.strip()), "inputs_sha256": digest.hexdigest(),
            "submodules": submodules.splitlines()}


def stage_assets(product, destination):
    destination = Path(destination).resolve()
    # CMake may select any build directory, but staging can never replace source data.
    if destination.name != "product-data" or destination == ROOT / "data" or ROOT.is_relative_to(destination):
        raise ValueError("Asset staging destination must be a generated product-data directory")
    if destination.exists() and not (destination / ".product-stage").exists() and any(destination.iterdir()):
        raise ValueError("Refusing to replace an unrecognized nonempty staging directory")
    destination.mkdir(parents=True, exist_ok=True)
    # Remove stale assets when changing products or deleting upstream source files.
    for entry in destination.iterdir():
        if entry.is_dir():
            shutil.rmtree(entry)
        else:
            entry.unlink()
    shutil.copytree(ROOT / "data", destination, dirs_exist_ok=True)
    if product != "anyplay-cube":
        (destination / "www" / "anyplay.js").unlink(missing_ok=True)
        for name in ("software-eq.html", "software-eq.js", "software-eq.css"):
            (destination / "www" / name).unlink(missing_ok=True)
    (destination / ".product-stage").touch()
    (destination / "www").mkdir(exist_ok=True)
    write_json(destination / "www" / "product-manifest.json", {
        "product_id": product, "product_version": product_version(product),
        "upstream_version": (ROOT / "version.txt").read_text().strip(),
        "webui_schema": 3,
    })


def build(product, fresh=False, profile="development", signing_key=None, flash_encryption=None,
          secure_boot=None, chip="esp32s3"):
    directory = build_dir(product, profile, chip)
    target = CHIPS[chip]
    if chip == "esp32c5" and (signing_key or flash_encryption or secure_boot):
        raise ValueError("C5 development builds do not accept manufacturing options")
    if profile not in production.PROFILES or (product != "anyplay-cube" and profile != "development"):
        raise ValueError("Unsupported product/security profile")
    if profile == "development" and (flash_encryption not in (None, "off") or secure_boot not in (None, "off")):
        raise ValueError("Development cannot enable hardware security; select security-test")
    if profile == "production" and (flash_encryption not in (None, "release") or secure_boot not in (None, "v2")):
        raise ValueError("Production requires release encryption and Secure Boot V2")
    if profile == "production" or secure_boot == "v2":
        if not signing_key or not Path(signing_key).is_file():
            raise ValueError("Security build requires an external RSA-3072 --signing-key")
        key = production.private_key(Path(signing_key).read_bytes())
        if not isinstance(key, production.crypto()[4].RSAPrivateKey) or key.key_size != 3072:
            raise ValueError("Secure Boot V2 signing key must be RSA-3072")
        if Path(signing_key).resolve().is_relative_to(ROOT):
            raise ValueError("Keep signing private keys outside the repository")
    idf_py = idf_tool(chip)
    if fresh:
        remove_generated(directory, ROOT / "build" / "products")
    directory.mkdir(parents=True, exist_ok=True)
    # Invalidate the old completion marker even when a new build fails early.
    (directory / "product-build.json").unlink(missing_ok=True)
    before = source_snapshot()
    command = [sys.executable, idf_py, "-B", directory, "-D", f"AIRPLAY_PRODUCT={product}",
               "-D", f"IDF_TARGET={chip}", "-D", f"SDKCONFIG={directory / 'sdkconfig'}",
               "-D", f"ANYPLAY_SECURITY_PROFILE={profile}"]
    command += ["-D", f"ANYPLAY_FLASH_ENCRYPTION={flash_encryption or 'default'}",
                "-D", f"ANYPLAY_SECURE_BOOT={secure_boot or 'default'}"]
    if signing_key:
        command += ["-D", f"ANYPLAY_SIGNING_KEY={Path(signing_key).resolve().as_posix()}"]
    run(command + ["build"])
    after = source_snapshot()
    if before != after:
        raise ValueError("Sources or dependency lock changed during build; review changes and rebuild")
    security = production.validate_profile(profile, (directory / "sdkconfig").read_text(encoding="utf-8"))
    expected_sb = secure_boot == "v2" if secure_boot is not None else profile == "production"
    expected_fe = flash_encryption != "off" if flash_encryption is not None else profile == "production"
    if security["secure_boot"] != expected_sb:
        raise ValueError("Reused sdkconfig disagrees with --secure-boot; rebuild --fresh")
    if security["flash_encryption"] != expected_fe:
        raise ValueError("Reused sdkconfig disagrees with --flash-encryption; rebuild --fresh")
    segments = flash_segments(product, profile, chip)
    write_json(directory / "product-build.json", {
        "product_id": product, "product_version": product_version(product),
        "security_profile": profile, "security": security,
        "webui_schema": 3,
        "upstream_version": (ROOT / "version.txt").read_text().strip(),
        "chip": chip, "idf_version": target.idf_version, "source": after,
        "fresh_defaults": fresh,
        "sdkconfig_sha256": sha256(directory / "sdkconfig"),
        "dependencies_lock_sha256": sha256(ROOT / target.lock),
        "flasher_args_sha256": sha256(directory / "flasher_args.json"),
        "flash_artifacts": [{"address": hex(address), "file": path.relative_to(directory).as_posix(),
                             "bytes": path.stat().st_size, "sha256": sha256(path)}
                            for address, path in segments],
        "built_at_utc": datetime.now(timezone.utc).isoformat(),
    })


def app_identity(path):
    with Path(path).open("rb") as image:
        header = image.read(112)
    if len(header) < 112 or header[0] != 0xE9 or struct.unpack_from("<I", header, 32)[0] != 0xABCD5432:
        raise ValueError(f"Invalid or truncated ESP application image: {path}")
    def field(start):
        return header[start:start + 32].split(b"\0", 1)[0].decode("utf-8")
    return field(80), field(48)


def validate_flash_segments(segments):
    """The migration images must preserve both user NVS and NVS key ranges."""
    protected = [(0x9000, 0x19000), (0x1C000, 0x1D000)]
    previous_end = 0
    for offset, path in sorted(segments):
        if not Path(path).stat().st_size:
            raise ValueError(f"Empty flash artifact: {path}")
        end = offset + Path(path).stat().st_size
        if offset < previous_end or end > 16 * 1024 * 1024:
            raise ValueError(f"Overlapping or out-of-flash segment at {offset:#x}")
        if any(offset < high and end > low for low, high in protected):
            raise ValueError(f"Flash segment overlaps preserved NVS at {offset:#x}")
        previous_end = end


def validate_partition_table(path, profile="development"):
    expected = {
        "nvs": (1, 2, 0x9000, 0x10000),
        "otadata": (1, 0, 0x19000, 0x2000),
        "phy_init": (1, 1, 0x1B000, 0x1000),
        "nvs_key": (1, 4, 0x1C000, 0x1000),
        "ota_0": (0, 0x10, 0x20000, 0x300000),
        "ota_1": (0, 0x11, 0x320000, 0x300000),
        "storage": (1, 0x82, 0x620000, 0x1E0000),
    }
    actual, actual_flags = {}, {}
    raw = Path(path).read_bytes()
    for position in range(0, len(raw) - 31, 32):
        magic, kind, subtype, offset, size, label, flags = struct.unpack_from("<HBBII16sI", raw, position)
        if magic != 0x50AA:
            break
        name = label.split(b"\0", 1)[0].decode("ascii")
        allowed_flags = 1 if name in ("nvs_key", "factory_id", "ota_cache") else 0
        if name in actual or flags & ~allowed_flags:
            raise ValueError("Unexpected duplicate or encrypted product partition")
        actual[name] = (kind, subtype, offset, size)
        actual_flags[name] = flags
    if "factory_id" in actual or "ota_cache" in actual:
        expected.update({"factory_id": (1, 0x40, 0x800000, 0x10000),
                         "ota_cache": (1, 0x41, 0x810000, 0x600000)})
    elif profile != "development":
        raise ValueError("Security build requires separate factory identity and encrypted OTA cache")
    if profile != "development" and any(actual_flags.get(name) != 1 for name in ("nvs_key", "factory_id", "ota_cache")):
        raise ValueError("Production keys and raw identity/cache partitions must be encrypted")
    if actual != expected:
        raise ValueError("Product partition table changed; migration requires the preserved NVS/OTA/SPIFFS layout")


def copy_transmitter(manifest_path, destination):
    """Accept an explicit, hash-verified external artifact; never infer TX provenance."""
    manifest_path = Path(manifest_path).resolve()
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    source = manifest.get("source", {})
    if (manifest.get("protocol") != PROTOCOL or source.get("dirty") is not False
            or not re.fullmatch(r"[0-9a-f]{40}", source.get("commit", ""))
            or not manifest.get("version") or not manifest.get("artifacts")):
        raise ValueError("TX manifest requires protocol 1.2, version, clean full source commit and hashed artifacts")
    checked = []
    for artifact in manifest["artifacts"]:
        relative = Path(artifact["file"])
        source_file = (manifest_path.parent / relative).resolve()
        if relative.is_absolute() or not source_file.is_relative_to(manifest_path.parent):
            raise ValueError("TX artifact must be inside the manifest directory")
        if sha256(source_file) != artifact["sha256"]:
            raise ValueError(f"TX artifact hash mismatch: {relative}")
        checked.append((relative, source_file))
    for relative, source_file in checked:
        target = destination / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source_file, target)
    shutil.copy2(manifest_path, destination / "manifest.json")
    return {"manifest_sha256": sha256(manifest_path), "version": manifest["version"], "source": source}


def verify_image_chip(path, chip):
    # esp_image_header_t precedes both bootloader and application segments.
    with Path(path).open("rb") as image:
        header = image.read(24)
    if len(header) != 24 or header[0] != 0xE9 or struct.unpack_from("<H", header, 12)[0] != CHIPS[chip].image_id:
        raise ValueError(f"Expected a {chip} image header: {path}")


def flash_segments(product, profile="development", chip="esp32s3"):
    """Validate the model, partition map and every segment before any flash."""
    directory = build_dir(product, profile, chip)
    target = CHIPS[chip]
    flash = json.loads((directory / "flasher_args.json").read_text(encoding="utf-8"))
    if flash.get("extra_esptool_args", {}).get("chip", chip) != chip:
        raise ValueError("Flasher chip differs from the selected target")
    if flash.get("flash_settings") != {"flash_mode": "dio", "flash_size": "16MB", "flash_freq": "80m"}:
        raise ValueError("Unexpected product flash settings")
    segments = []
    for address, name in flash["flash_files"].items():
        path = (directory / name).resolve()
        if not path.is_relative_to(directory.resolve()):
            raise ValueError("Flash artifact outside product build directory")
        segments.append((int(address, 0), path))
    validate_flash_segments(segments)
    by_offset = dict(segments)
    boot = target.bootloader_offset
    if set(by_offset) != {boot, 0x8000, 0x19000, 0x20000, 0x620000}:
        raise ValueError(f"Unexpected product flash layout: {[hex(x) for x in by_offset]}")
    limits = {boot: 0x8000 - boot, 0x8000: 0x1000, 0x19000: 0x2000, 0x20000: 0x300000, 0x620000: 0x1E0000}
    if any(path.stat().st_size > limits[address] for address, path in segments):
        raise ValueError("An artifact exceeds its reserved flash region")
    validate_partition_table(by_offset[0x8000], profile)
    verify_image_chip(by_offset[boot], chip)
    verify_image_chip(by_offset[0x20000], chip)
    if app_identity(by_offset[0x20000]) != (product, product_version(product)):
        raise ValueError("Application descriptor does not match package product/version")
    return sorted(segments)


def verified_flash_build(product, profile="development", chip="esp32s3"):
    """Require a successful current build and immutable paired flash artifacts."""
    directory = build_dir(product, profile, chip)
    target = CHIPS[chip]
    metadata = json.loads((directory / "product-build.json").read_text(encoding="utf-8"))
    if (metadata["product_id"] != product or metadata["product_version"] != product_version(product)
            or metadata.get("chip", "esp32s3") != chip or metadata["idf_version"] != target.idf_version):
        raise ValueError("Build identity/toolchain changed; rebuild before flashing")
    if metadata.get("security_profile", "development") != profile:
        raise ValueError("Build security profile mismatch; rebuild")
    production.validate_profile(profile, (directory / "sdkconfig").read_text(encoding="utf-8"))
    if (metadata["source"] != source_snapshot()
            or metadata["sdkconfig_sha256"] != sha256(directory / "sdkconfig")
            or metadata["dependencies_lock_sha256"] != sha256(ROOT / target.lock)):
        raise ValueError("Sources or configuration changed; rebuild before flashing")
    if (not metadata.get("flash_artifacts")
            or metadata.get("flasher_args_sha256") != sha256(directory / "flasher_args.json")):
        raise ValueError("Build lacks matching flash hashes; rebuild with the current script")
    segments = flash_segments(product, profile, chip)
    artifacts = [{"address": hex(address), "file": path.relative_to(directory).as_posix(),
                  "bytes": path.stat().st_size, "sha256": sha256(path)} for address, path in segments]
    if metadata["flash_artifacts"] != artifacts:
        raise ValueError("Firmware artifacts changed since build; rebuild before flashing")
    return metadata, segments


def package(product, transmitter_manifest=None, profile="development"):
    if profile != "development":
        raise ValueError("Security images are private manufacturing artifacts. Publish encrypted OTA with scripts/production.py release")
    idf_tool()
    directory = build_dir(product)
    metadata = json.loads((directory / "product-build.json").read_text(encoding="utf-8"))
    if metadata.get("security_profile", "development") != "development":
        raise ValueError("Production images cannot be exported by the public plaintext packager")
    production.validate_profile("development", (directory / "sdkconfig").read_text(encoding="utf-8"))
    if not metadata.get("fresh_defaults"):
        raise ValueError("Release packages require build --fresh to regenerate sdkconfig from reviewed defaults")
    if metadata["product_id"] != product or metadata["product_version"] != product_version(product):
        raise ValueError("Build identity/version changed; rebuild before packaging")
    if metadata["source"] != source_snapshot() or metadata["sdkconfig_sha256"] != sha256(directory / "sdkconfig"):
        raise ValueError("Sources or sdkconfig changed since the completed build; rebuild before packaging")
    segments = flash_segments(product)
    by_offset = dict(segments)
    flash = json.loads((directory / "flasher_args.json").read_text(encoding="utf-8"))
    usb_host_enabled = product == "anyplay-cube" and "CONFIG_ANYPLAY_CUBE_USB_HOST=y" in (
        directory / "sdkconfig").read_text(encoding="utf-8").splitlines()
    if transmitter_manifest and product != "anyplay-cube":
        raise ValueError("External transmitter bundles apply only to ANYPLAY Cube")
    output = ROOT / "dist" / f"{product}-{product_version(product)}"
    remove_generated(output, ROOT / "dist")
    images = output / "images"
    images.mkdir(parents=True)
    packaged_segments = []
    for address, source in sorted(segments):
        name = f"{address:06x}-{source.name}"
        target = images / name
        shutil.copy2(source, target)
        packaged_segments.append((address, target))
    shutil.copy2(by_offset[0x20000], output / f"{product}-ota.bin")
    shutil.copy2(by_offset[0x620000], output / "storage.bin")
    shutil.copy2(directory / "sdkconfig", output / "sdkconfig")
    shutil.copy2(ROOT / "dependencies.lock", output / "dependencies.lock")
    flash_args = ["--flash_mode dio", "--flash_freq 80m", "--flash_size 16MB"]
    flash_args.extend(f"{address:#x} {path.relative_to(output).as_posix()}" for address, path in packaged_segments)
    (output / "upgrade-flash-args.txt").write_text("\n".join(flash_args) + "\n", encoding="utf-8")
    merge_args = [sys.executable, "-m", "esptool", "--chip", "esp32s3", "merge_bin",
                  "--flash_mode", "dio", "--flash_freq", "80m", "--flash_size", "16MB",
                  "-o", output / "factory.bin"]
    for address, path in packaged_segments:
        merge_args.extend([hex(address), path])
    run(merge_args)
    metadata.update({"schema_version": 1, "webui_schema": 3, "display_name": PRODUCTS[product], "chip": "esp32s3",
                     "usb_host_enabled": usb_host_enabled,
                     "flash": flash["flash_settings"], "psram": "octal-80MHz",
                     "upgrade_preserves_nvs": True, "factory_overwrites_nvs": True,
                     "segments": [{"address": hex(address), "file": path.relative_to(output).as_posix()}
                                  for address, path in packaged_segments]})
    if product == "anyplay-cube":
        metadata["transmitter_protocol"] = PROTOCOL
    if transmitter_manifest:
        metadata["transmitter"] = copy_transmitter(transmitter_manifest, output / "transmitter")
    (output / "README.txt").write_text(
        f"{PRODUCTS[product]} {product_version(product)} / ESP-IDF {IDF_VERSION}\n\n"
        "WebUI schema 3: install the app AND matching SPIFFS for this upgrade.\n"
        + (("Cube USB Host is enabled on GPIO19/20; USB speakers require powered Host/OTG wiring.\n"
            if usb_host_enabled else
            "Cube USB Host is disabled in this build: no Host initialization, routing, API or WebUI controls.\n")
           + "The USB Serial/JTAG secondary console remains disabled; UART0 logging is available.\n\n"
           if product == "anyplay-cube" else "\n") +
        "FIRST MIGRATION / EXISTING DEVICE (keeps Wi-Fi, pairing and other NVS settings):\n"
        "  Run from this package directory, replacing PORT with the verified device port:\n"
        "  python -m esptool --chip esp32s3 --port PORT write_flash @upgrade-flash-args.txt\n"
        "  This writes the app AND matching SPIFFS, initializes OTA selection, and skips NVS.\n\n"
        "FACTORY / NEW DEVICE ONLY:\n"
        "  python -m esptool --chip esp32s3 --port PORT write_flash 0x0 factory.bin\n"
        "  WARNING: factory.bin includes blank gaps and overwrites existing NVS data.\n\n"
        f"LATER APP OTA: use {product}-ota.bin only for this product.\n"
        "  App OTA does not update SPIFFS; use the segmented package when WebUI resources change.\n"
        "  This package is software build evidence; hardware validation is recorded separately.\n",
        encoding="utf-8",
    )
    metadata["artifacts"] = [{"file": path.relative_to(output).as_posix(), "bytes": path.stat().st_size,
                               "sha256": sha256(path)} for path in sorted(output.rglob("*")) if path.is_file()]
    write_json(output / "manifest.json", metadata)
    archive = Path(shutil.make_archive(str(output), "zip", root_dir=output.parent, base_dir=output.name))
    archive.with_suffix(".zip.sha256").write_text(f"{sha256(archive)}  {archive.name}\n", encoding="ascii")
    print(output)
    print(archive)


def manufacturing_manifest(product, profile="development"):
    metadata, segments = verified_flash_build(product, profile)
    directory = build_dir(product, profile)
    text = (directory / "sdkconfig").read_text(encoding="utf-8")
    value = {"schema": 1, "role": "s3", "product_id": product, "project_name": product,
             "profile": profile, "chip": "esp32s3", "min_revision": 0,
             "version": metadata["product_version"], "source_commit": metadata["source"]["commit"],
             "source_dirty": metadata["source"]["dirty"], "toolchain": "idf5.5.5",
             "flash_size": 16 * 1024 * 1024, "partition_table_offset": 0x8000,
             "bootloader_offset": 0, "app_offset": 0x20000,
             "factory_id_offset": 0x800000, "factory_id_size": 0x10000,
             "sdkconfig": "sdkconfig", "sdkconfig_sha256": sha256(directory / "sdkconfig"),
             "security": production.validate_profile(profile, text), "keys_kept_external": True,
             "artifacts": [{"offset": hex(offset), "path": path.relative_to(directory).as_posix(),
                            "size": path.stat().st_size, "sha256": sha256(path)} for offset, path in segments]}
    path = directory / "manufacturing-manifest.json"
    write_json(path, value)
    print(path)
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)
    for command in ("build", "clean", "package", "stage-assets", "manifest"):
        child = subparsers.add_parser(command)
        child.add_argument("product", choices=PRODUCTS)
        if command != "stage-assets":
            child.add_argument("--profile", choices=production.PROFILES, default="development")
        if command in ("build", "clean"):
            child.add_argument("--chip", choices=CHIPS, default="esp32s3")
        if command == "build":
            child.add_argument("--fresh", action="store_true", help="recreate sdkconfig and the product build directory")
            child.add_argument("--signing-key", type=Path, help="external RSA-3072 private key; never packaged")
            child.add_argument("--flash-encryption", choices=("off", "development", "release"))
            child.add_argument("--secure-boot", choices=("off", "v2"))
        elif command == "package":
            child.add_argument("--transmitter-manifest", type=Path)
        elif command == "stage-assets":
            child.add_argument("--destination", type=Path, required=True)
    args = parser.parse_args()
    try:
        if args.command == "build":
            build(args.product, args.fresh, args.profile, args.signing_key, args.flash_encryption, args.secure_boot, args.chip)
        elif args.command == "clean":
            remove_generated(build_dir(args.product, args.profile, args.chip), ROOT / "build" / "products")
        elif args.command == "package":
            package(args.product, args.transmitter_manifest, args.profile)
        elif args.command == "manifest":
            manufacturing_manifest(args.product, args.profile)
        else:
            stage_assets(args.product, args.destination)
    except (ValueError, OSError, subprocess.CalledProcessError, KeyError) as error:
        parser.exit(1, f"product.py: {error}\n")


if __name__ == "__main__":
    main()
