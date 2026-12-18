"""One-pair manufacturing orchestration. Hardware writes happen only in run().

Serial operations are sequential; first-boot security is gated before either chip
is written. A durable private job records intent before every non-idempotent step.
"""
from __future__ import annotations

import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import urllib.error
import urllib.request
from urllib.parse import urlparse
import uuid

import production


def save_job(path, job):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(path.name + ".tmp")
    with temporary.open("w", encoding="utf-8") as stream:
        json.dump(job, stream, ensure_ascii=False, indent=2)
        stream.write("\n")
        stream.flush()
        os.fsync(stream.fileno())
    os.chmod(temporary, 0o600)
    os.replace(temporary, path)


def load_job(path):
    job = json.loads(Path(path).read_text(encoding="utf-8"))
    if job.get("schema") != 1 or not job.get("operation_id") or not isinstance(job.get("devices"), dict):
        raise ValueError("Invalid manufacturing job")
    return job


def api_post(base, path, payload, token):
    parsed = urlparse(base)
    if parsed.scheme != "https" and not (parsed.scheme == "http" and parsed.hostname in ("127.0.0.1", "localhost", "::1")):
        raise ValueError("Provisioning API requires HTTPS (HTTP allowed only for loopback tests)")
    request = urllib.request.Request(base.rstrip("/") + path, data=production.canonical(payload), method="POST",
                                     headers={"Content-Type": "application/json", "Authorization": "Bearer " + token})
    try:
        with urllib.request.urlopen(request, timeout=30) as response:
            return json.load(response)
    except urllib.error.HTTPError as error:
        raise ValueError(f"Provisioning request failed with HTTP {error.code}; job retained for resume") from error


def parse_probe(port, output):
    if re.search(r"ESP32-S3", output, re.I):
        role, chip = "s3", "esp32s3"
    elif re.search(r"\bESP32(?:-D0|[- ]|\b)", output, re.I) and not re.search(r"ESP32-[CSHP][0-9]", output, re.I):
        role, chip = "wroom", "esp32"
    else:
        raise ValueError(f"Unsupported chip on {port}; only S3 and original ESP32 are accepted")
    mac = re.search(r"\bMAC:\s*((?:[0-9a-f]{2}:){5}[0-9a-f]{2})", output, re.I)
    size = re.search(r"Detected flash size:\s*(\d+)\s*MB", output, re.I)
    revision = re.search(r"revision\s+v?(\d+)(?:\.(\d+))?", output, re.I)
    if not mac or not size:
        raise ValueError(f"Cannot identify chip MAC/Flash on {port}")
    return {"role": role, "chip": chip, "port": port, "mac": production.normalize_mac(mac[1]),
            "flash_size": int(size[1]) * 1024 * 1024,
            "revision": int(revision[1]) * 100 + int(revision[2] or 0) if revision else None}


def select_devices(probed, target, explicit=None):
    explicit = explicit or {}
    roles = ("s3", "wroom") if target == "pair" else (target,)
    selected = []
    for role in roles:
        candidates = [d for d in probed if d["role"] == role and
                      (not explicit.get(role) or d["port"] == explicit[role])]
        if len(candidates) != 1:
            raise ValueError(f"Expected exactly one {role}; found {len(candidates)}. Specify --{role}-port explicitly")
        selected.append(candidates[0])
    if len({d["port"] for d in selected}) != len(selected) or len({d["mac"] for d in selected}) != len(selected):
        raise ValueError("One physical port/MAC cannot occupy both roles")
    return selected


def validate_blank_security_summary(output, role):
    """Reject previously secured chips; never overwrite their encrypted identity."""
    begin = output.find("{")
    if begin < 0:
        raise ValueError("Cannot read pre-write eFuse security state")
    data, _ = json.JSONDecoder().raw_decode(output[begin:])
    required = ("SECURE_BOOT_EN", "SPI_BOOT_CRYPT_CNT") if role == "s3" else ("ABS_DONE_1", "FLASH_CRYPT_CNT")
    if any(name not in data for name in required):
        raise ValueError("Incomplete pre-write security summary")
    names = ("SECURE_BOOT_EN", "SPI_BOOT_CRYPT_CNT", "FLASH_CRYPT_CNT", "ABS_DONE_0", "ABS_DONE_1",
             "DIS_DOWNLOAD_MODE", "UART_DOWNLOAD_DIS", "ENABLE_SECURITY_DOWNLOAD",
             "DIS_PAD_JTAG", "DIS_USB_JTAG", "JTAG_DISABLE")
    for name in names:
        if name in data:
            raw = data[name].get("raw_value")
            if raw is None:
                raise ValueError("Missing raw eFuse readback for " + name)
            if int(str(raw), 0):
                raise ValueError("Chip already has irreversible security state; use app OTA/readback, never raw reflash")


def serial_receipt(port, identity, nonce, timeout=45):
    try:
        import serial
    except ImportError as error:
        raise ValueError("Manufacturing readback requires pyserial (included in IDF Python)") from error
    request = production.canonical({"cmd": "factory.status", "nonce": nonce}) + b"\n"
    deadline = time.monotonic() + timeout
    # Do not assert DTR/RTS: app console readback must not trigger ROM download.
    handle = serial.Serial(port=None, baudrate=115200, timeout=1, write_timeout=3)
    handle.dtr = handle.rts = False
    handle.port = port
    with handle:
        sent_at = 0
        while time.monotonic() < deadline:
            if time.monotonic() - sent_at > 2:
                handle.write(request)
                sent_at = time.monotonic()
            line = handle.readline(8193)
            if not line or len(line) > 8192:
                continue
            try:
                wrapper = json.loads(line)
                payload = production.verify_wrapper(wrapper, identity["auth_public_key"].encode())
            except Exception:
                continue
            if (payload.get("type") == "factory_status" and payload.get("nonce") == nonce
                    and payload.get("device_id") == identity["device_id"]
                    and payload.get("pair_id") == identity["pair_id"]
                    and payload.get("mac") == identity["mac"] and payload.get("role") == identity["role"]):
                return dict(wrapper, device_id=identity["device_id"]), payload
    raise ValueError(f"Timed out waiting for authenticated first-boot status on {port}; resume the same job")


def verify_receipt_state(payload, profile, expected=None):
    if payload.get("profile") != profile:
        raise ValueError("First-boot receipt profile mismatch")
    if profile == "development":
        if payload.get("secure_boot") or payload.get("flash_encryption"):
            raise ValueError("Development chip unexpectedly has security enabled")
    elif profile == "production" and (not payload.get("secure_boot") or not payload.get("flash_encryption")):
        raise ValueError("First-boot receipt has not enabled the expected security features")
    if expected and any(bool(payload.get(k)) != bool(expected[k]) for k in ("secure_boot", "flash_encryption", "download_disabled")):
        raise ValueError("First-boot security readback differs from the selected artifact configuration")
    if profile == "production" and not (payload.get("download_disabled") and payload.get("jtag_disabled")):
        raise ValueError("Production chip download/debug lockdown is incomplete")


def prepare_wroom(args, firmware):
    registry = json.loads(Path(args.wroom_idf_registry).read_text(encoding="utf-8"))
    matches = [row for row in registry["idfInstalled"] if row["id"] == registry.get("idfSelectedId")]
    if len(matches) != 1:
        raise ValueError("Select the transmitter's ESP-IDF 6.1 EIM installation")
    row = matches[0]
    idf, python = Path(row["path"]), Path(row["python"])
    if not str(firmware.idf_version(idf)).startswith("6.1.") or not python.is_file():
        raise ValueError("Transmitter requires its own ESP-IDF 6.1 Python/toolchain")
    env = dict(os.environ, IDF_PATH=str(idf), IDF_TOOLS_PATH=row["idfToolsPath"], PYTHONUTF8="1")
    env.pop("PYTHONHOME", None)
    env.pop("PYTHONPATH", None)
    exported = subprocess.run([str(python), str(idf / "tools/idf_tools.py"), "export", "--format", "key-value"],
                              env=env, check=True, capture_output=True, text=True, encoding="utf-8").stdout
    for line in exported.splitlines():
        name, separator, value = line.partition("=")
        if separator and re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name):
            if name == "PATH":
                for placeholder in ("%PATH%", "${PATH}", "$PATH"):
                    value = value.replace(placeholder, env.get("PATH", ""))
            env[name] = value
    return firmware.Toolchain(python, idf, Path(row["idfToolsPath"]), env)


def run(args, firmware):
    target, profile = args.target or "s3", args.security_profile
    if profile == "development" and (args.flash_encryption not in (None, "off") or args.secure_boot not in (None, "off")):
        raise ValueError("Development cannot enable hardware security; select security-test")
    if profile == "production" and (args.flash_encryption not in (None, "release") or args.secure_boot not in (None, "v2")):
        raise ValueError("Production requires release encryption and Secure Boot V2")
    if args.product != "anyplay-cube" and (target != "s3" or profile != "development"):
        raise ValueError("Pair provisioning and security profiles currently apply only to ANYPLAY Cube")
    roles = ["s3", "wroom"] if target == "pair" else [target]
    if args.dry_run:
        print(f"DRY RUN: target={target}, profile={profile}, action={args.action}")
        print("No build, serial access, cloud request, key generation or security changes.")
        print("Production/security-test require every MAC in --security-allowlist and exact --confirm-security.")
        return
    chains = {}
    if "s3" in roles:
        chains["s3"] = firmware.prepare_toolchain(args)
    if "wroom" in roles:
        chains["wroom"] = prepare_wroom(args, firmware)
    manifests = {}
    if args.action != "flash":
        for role in roles:
            chain = chains[role]
            if role == "s3":
                command = [chain.python, firmware.ROOT / "scripts/product.py", "build", args.product,
                           "--profile", profile]
                if args.fresh:
                    command.append("--fresh")
                if args.signing_key:
                    command += ["--signing-key", args.signing_key]
                if args.flash_encryption:
                    command += ["--flash-encryption", args.flash_encryption]
                if args.secure_boot:
                    command += ["--secure-boot", args.secure_boot]
                firmware.invoke(command, chain.env)
                firmware.invoke([chain.python, firmware.ROOT / "scripts/product.py", "manifest", args.product,
                                 "--profile", profile], chain.env)
            else:
                command = [chain.python, args.wroom_repo / "scripts/production_adapter.py", "build",
                           "--profile", profile]
                if args.fresh:
                    command.append("--fresh")
                if args.signing_key:
                    command += ["--signing-key", args.signing_key]
                if args.flash_encryption:
                    command += ["--flash-encryption", args.flash_encryption]
                if args.secure_boot:
                    command += ["--secure-boot", args.secure_boot]
                subprocess.run([str(x) for x in command], cwd=args.wroom_repo, env=chain.env, check=True)
        if args.action == "build":
            return
    for role in roles:
        path = (args.s3_manifest or firmware.product.build_dir(args.product, profile) / "manufacturing-manifest.json") if role == "s3" else (
            args.wroom_manifest or args.wroom_repo / f"build-{profile}" / "production-manifest.json")
        data, segments = production.verified_artifacts(path, profile)
        if data["role"] != role:
            raise ValueError("Artifact manifest is for the other chip role")
        manifests[role] = (Path(path), data, segments)
    job_path = args.job
    job = load_job(job_path) if job_path and job_path.exists() else None
    if job and (job["profile"] != profile or (target == "pair" and set(job["devices"]) != set(roles))):
        raise ValueError("Job target/profile differs; never reuse a job for another pair")
    if job and all(job["devices"].get(role, {}).get("state") in ("booted", "verified") for role in roles):
        # ROM may already be permanently disabled: resume via app-signed receipts only.
        selected = [{"role": role, "port": getattr(args, role + "_port") or job["devices"][role]["port"],
                     "mac": job["devices"][role]["identity"]["mac"]} for role in roles]
    else:
        explicit = {role: getattr(args, role + "_port") or (args.port if len(roles) == 1 else None) for role in roles}
        ports = list(dict.fromkeys(p for p in explicit.values() if p))
        if len(ports) != len(roles):
            if not args.auto_detect:
                raise ValueError("Specify role ports or --auto-detect; no port is silently substituted")
            chain = chains[roles[0]]
            ports = sorted(set(ports + [row["device"] for row in firmware.serial_ports(chain)]))
        probe_chain = chains[roles[0]]
        probed = []
        resumed_ports = set()
        for role in roles:
            row = job.get("devices", {}).get(role, {}) if job else {}
            if row.get("state") in ("booted", "verified"):
                port = explicit.get(role) or row["port"]
                resumed_ports.add(port)
                probed.append({"role": role, "chip": "esp32s3" if role == "s3" else "esp32",
                               "port": port, "mac": row["identity"]["mac"], "already_booted": True})
        for port in ports:
            if port in resumed_ports:
                continue
            command = [probe_chain.python, "-m", "esptool", "--chip", "auto", "--port", port,
                       "--baud", str(args.baud or 460800), "--after", "no_reset", "flash_id"]
            try:
                output = firmware.invoke(command, probe_chain.env, capture=True)
                probed.append(parse_probe(port, output))
            except (ValueError, subprocess.CalledProcessError):
                if port in explicit.values():
                    raise
        selected = select_devices(probed, target, explicit)
        for device in selected:
            if device.get("already_booted"):
                continue
            manifest = manifests[device["role"]][1]
            if device["flash_size"] < manifest["flash_size"]:
                raise ValueError("Detected Flash is smaller than the verified image layout")
            if profile != "development" and device["role"] == "wroom" and (device["revision"] or 0) < 300:
                raise ValueError("Secure Boot V2 requires original ESP32 ECO3 or newer")
            chain = chains[device["role"]]
            summary = firmware.invoke([chain.python, "-m", "espefuse", "--chip", device["chip"],
                                       "--port", device["port"], "--before", "no_reset", "summary", "--format", "json"],
                                      chain.env, capture=True)
            validate_blank_security_summary(summary, device["role"])
        effects = any(any(manifests[role][1]["security"].get(k) for k in ("auto_burn", "secure_boot", "flash_encryption")) for role in roles)
        production.authorize_security(profile, selected, args.security_allowlist, args.confirm_security, effects)
    if target == "pair" and not (args.cloud_url and job_path and args.cloud_public_key):
        raise ValueError("Pair enrollment requires --job, --cloud-url and --cloud-public-key")
    if profile != "development" and not job_path:
        raise ValueError("Security operations require a durable --job for first-boot readback and resume")
    if job is None:
        job = {"schema": 1, "operation_id": str(uuid.uuid4()), "profile": profile, "devices": {}, "state": "created"}
        for device in selected:
            job["devices"][device["role"]] = {"identity": production.new_identity(device["role"], device["mac"]),
                                               "port": device["port"], "state": "identified"}
        if job_path:
            save_job(job_path, job)
    for device in selected:
        row = job["devices"].get(device["role"])
        if not row or row["identity"]["mac"] != device["mac"]:
            raise ValueError("Physical chip differs from the manufacturing job; explicit repair is required")
        row["port"] = device["port"]
        sha = production.digest(manifests[device["role"]][0].read_bytes())
        if row.get("manifest_sha256") not in (None, sha):
            raise ValueError("Job artifacts changed during manufacturing; use the original immutable manifest")
        row["manifest_sha256"] = sha
    token = os.environ.get(args.cloud_token_env, "")
    if target == "pair" and not job.get("reservation"):
        if not token:
            raise ValueError(f"Set scoped provisioning token environment variable {args.cloud_token_env}")
        request = {"operation_id": job["operation_id"], "security_profile": profile}
        for role in roles:
            identity = job["devices"][role]["identity"]
            request[role] = {key: identity[key] for key in ("device_id", "mac", "auth_public_key", "decrypt_public_key")}
        job["reservation"] = api_post(args.cloud_url, "/v1/admin/provision/reserve", request, token)
        job["state"] = "reserved"
        save_job(job_path, job)
    if len(roles) == 1 and not job.get("reservation") and profile != "development":
        raise ValueError("Single-chip secure repair requires the original reserved pair job; no implicit re-pairing")
    if job.get("reservation"):
        cloud_pub = args.cloud_public_key.read_text(encoding="utf-8") if args.cloud_public_key else job.get("cloud_public_key")
        if not cloud_pub:
            raise ValueError("Cloud lease verification public key is required")
        production.require_p256(production.public_key(cloud_pub.encode()))
        job["cloud_public_key"] = cloud_pub
        for role, row in job["devices"].items():
            peer = job["devices"]["wroom" if role == "s3" else "s3"]["identity"]
            row["identity"].update(pair_id=job["reservation"]["pair_id"], peer_id=peer["device_id"],
                                   peer_pub=peer["auth_public_key"], cloud_public_key=cloud_pub)
        save_job(job_path, job)
    for device in selected:
        role, chain = device["role"], chains[device["role"]]
        row = job["devices"][role]
        if row["state"] in ("written", "booted", "verified"):
            continue
        if row["state"] == "writing":
            raise ValueError("Previous write was interrupted. Inspect this chip manually before changing job state; automatic reflash is unsafe")
        # Recheck artifact bytes immediately before write. The entire pair gate ran above.
        manifest, segments = production.verified_artifacts(manifests[role][0], profile)
        if manifest["security"]["secure_boot"]:
            key = args.firmware_public_key or args.signing_key
            if not key:
                raise ValueError("Secure flash requires --firmware-public-key (or external --signing-key) to verify images")
            for offset, path in segments:
                if offset in (0, 0x1000) or offset >= 0x20000 and path.name.endswith(".bin") and "storage" not in path.name:
                    # Manifest explicitly identifies application and bootloader below.
                    if offset not in (manifest.get("bootloader_offset", 0 if role == "s3" else 0x1000),
                                      manifest.get("app_offset", 0x20000)):
                        continue
                    firmware.invoke([chain.python, "-m", "espsecure", "verify_signature", "--version", "2",
                                     "--keyfile", key, path], chain.env)
        row["state"] = "writing"
        if job_path:
            save_job(job_path, job)
        command = [chain.python, "-m", "esptool", "--chip", manifest["chip"], "--port", device["port"],
                   "--baud", str(args.baud or 460800), "--before", "no_reset", "--after", "no_reset", "write_flash"]
        if job.get("reservation"):
            identity_path = job_path.parent / (job_path.stem + "-" + role + "-identity.bin")
            partition = manifest.get("identity_partition", {})
            identity_size = manifest.get("factory_id_size", partition.get("size"))
            identity_offset = manifest.get("factory_id_offset", partition.get("offset"))
            if not isinstance(identity_size, int) or not isinstance(identity_offset, int):
                raise ValueError("Manifest is missing the factory identity partition")
            identity_path.write_bytes(production.identity_image(row["identity"], identity_size))
            os.chmod(identity_path, 0o600)
            segments = segments + [(identity_offset, identity_path)]
        for offset, path in sorted(segments):
            command += [hex(offset), path]
        firmware.invoke(command, chain.env)
        row["state"] = "written"
        if job_path:
            save_job(job_path, job)
    # Both identities and matching images are durable before either bootloader runs.
    for device in selected:
        role, chain = device["role"], chains[device["role"]]
        row = job["devices"][role]
        if row["state"] not in ("booted", "verified"):
            row["state"] = "booted"
            if job_path:
                save_job(job_path, job)
            firmware.invoke([chain.python, "-m", "esptool", "--chip", manifests[role][1]["chip"],
                             "--port", device["port"], "--before", "no_reset", "--after", "hard_reset", "run"], chain.env)
    if not job.get("reservation"):
        print("Development images flashed; no cloud pair was created.")
        return
    for device in selected:
        row = job["devices"][device["role"]]
        receipt, payload = serial_receipt(device["port"], row["identity"], job["reservation"]["nonce"])
        verify_receipt_state(payload, profile, manifests[device["role"]][1]["security"])
        row["receipt"], row["state"] = receipt, "verified"
        save_job(job_path, job)
    if all(row["state"] == "verified" for row in job["devices"].values()):
        if not token:
            raise ValueError(f"Set {args.cloud_token_env} to complete enrollment; signed receipts are retained")
        job["completion"] = api_post(args.cloud_url, "/v1/admin/provision/complete",
                                      {"operation_id": job["operation_id"], "pair_id": job["reservation"]["pair_id"],
                                       "receipts": [row["receipt"] for row in job["devices"].values()]}, token)
        job["state"] = "complete"
        save_job(job_path, job)
    print("Manufacturing job:", job_path, "state:", job["state"])
