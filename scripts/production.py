"""Offline identities, authenticated OTA envelopes and manufacturing safety helpers.

No import or offline command opens a serial port, contacts a server or burns eFuses.
Install scripts/requirements-production.txt in the selected Python environment.
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

MAGIC = b"NFOTA1\r\n"
MAX_HEADER = 16384
PROFILES = ("development", "security-test", "production")


def canonical(value):
    return json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(",", ":")).encode("utf-8")


def b64(value):
    return base64.urlsafe_b64encode(value).rstrip(b"=").decode("ascii")


def unb64(value):
    if not isinstance(value, str) or not re.fullmatch(r"[A-Za-z0-9_-]*", value):
        raise ValueError("Invalid base64url")
    return base64.b64decode(value + "=" * (-len(value) % 4), altchars=b"-_", validate=True)


def digest(value):
    return hashlib.sha256(value).hexdigest()


def crypto():
    try:
        from cryptography.hazmat.primitives import hashes, serialization
        from cryptography.hazmat.primitives.asymmetric import ec, padding, rsa
        from cryptography.hazmat.primitives.ciphers.aead import AESGCM
    except ImportError as error:
        raise ValueError("Install scripts/requirements-production.txt; IDF Python already includes cryptography") from error
    return hashes, serialization, ec, padding, rsa, AESGCM


def private_key(pem):
    return crypto()[1].load_pem_private_key(pem, password=None)


def public_key(pem):
    return crypto()[1].load_pem_public_key(pem)


def pem_private(key):
    serialization = crypto()[1]
    return key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                             serialization.NoEncryption())


def pem_public(key):
    serialization = crypto()[1]
    return key.public_bytes(serialization.Encoding.PEM, serialization.PublicFormat.SubjectPublicKeyInfo)


def require_p256(key, private=False):
    ec = crypto()[2]
    expected = ec.EllipticCurvePrivateKey if private else ec.EllipticCurvePublicKey
    if not isinstance(key, expected) or not isinstance(key.curve, ec.SECP256R1):
        raise ValueError("Identity and manifest authentication require P-256 keys")


def signed_wrapper(payload, pem):
    hashes, _, ec, _, _, _ = crypto()
    key = private_key(pem)
    require_p256(key, True)
    encoded = canonical(payload)
    return {"payload": b64(encoded), "signature": b64(key.sign(encoded, ec.ECDSA(hashes.SHA256())))}


def verify_wrapper(wrapper, pem):
    hashes, _, ec, _, _, _ = crypto()
    key = public_key(pem)
    require_p256(key)
    encoded = unb64(wrapper["payload"])
    key.verify(unb64(wrapper["signature"]), encoded, ec.ECDSA(hashes.SHA256()))
    return json.loads(encoded)


def encrypt_envelope(plaintext, metadata, recipients):
    """Encrypt a signed ESP image; recipients maps device_id to RSA-3072 public PEM.

    Wire: NFOTA1\r\n | uint32LE(header bytes) | JSON | AES256GCM(ciphertext+tag).
    AAD is the exact magic, length and JSON bytes. RSA OAEP uses SHA256/MGF1-SHA256.
    """
    hashes, _, _, padding, rsa, AESGCM = crypto()
    if not plaintext or not recipients:
        raise ValueError("A nonempty image and recipients are required")
    required = {"product_id", "chip", "version", "security_profile"}
    if not required <= metadata.keys() or metadata["security_profile"] not in PROFILES:
        raise ValueError("Missing OTA product/chip/version/security profile")
    if metadata["chip"] not in ("esp32", "esp32s3"):
        raise ValueError("Unsupported OTA chip")
    key, nonce = os.urandom(32), os.urandom(12)
    wrapped = []
    for device_id, pem in sorted(recipients.items()):
        if not isinstance(device_id, str) or not device_id or len(device_id) > 96:
            raise ValueError("Invalid recipient device_id")
        recipient = public_key(pem)
        if not isinstance(recipient, rsa.RSAPublicKey) or recipient.key_size != 3072:
            raise ValueError("OTA recipients require RSA-3072 public keys")
        ciphertext = recipient.encrypt(key, padding.OAEP(mgf=padding.MGF1(hashes.SHA256()),
                                                         algorithm=hashes.SHA256(), label=None))
        wrapped.append({"device_id": device_id, "wrapped_key": b64(ciphertext)})
    header = dict(metadata, schema=1, plaintext_size=len(plaintext), plaintext_sha256=digest(plaintext),
                  nonce=b64(nonce), wrapped_keys=wrapped)
    encoded = canonical(header)
    if len(encoded) > MAX_HEADER:
        raise ValueError("OTA header exceeds 16 KiB; issue recipient-specific downloads")
    prefix = MAGIC + struct.pack("<I", len(encoded)) + encoded
    return prefix + AESGCM(key).encrypt(nonce, plaintext, prefix)


def envelope_header(blob):
    if len(blob) < 12 or blob[:8] != MAGIC:
        raise ValueError("Invalid NFOTA envelope magic")
    length, = struct.unpack_from("<I", blob, 8)
    if not 1 <= length <= MAX_HEADER or len(blob) < 12 + length + 16:
        raise ValueError("Truncated or oversized NFOTA header")
    header = json.loads(blob[12:12 + length])
    if (header.get("schema") != 1 or header.get("chip") not in ("esp32", "esp32s3")
            or header.get("security_profile") not in PROFILES
            or not isinstance(header.get("plaintext_size"), int) or header["plaintext_size"] < 1
            or not re.fullmatch(r"[0-9a-f]{64}", header.get("plaintext_sha256", ""))
            or len(unb64(header.get("nonce"))) != 12
            or len(blob) - 12 - length != header["plaintext_size"] + 16):
        raise ValueError("Invalid NFOTA header or ciphertext length")
    return header, 12 + length


def decrypt_envelope(blob, device_id, pem):
    hashes, _, _, padding, rsa, AESGCM = crypto()
    header, offset = envelope_header(blob)
    recipients = [r for r in header.get("wrapped_keys", []) if r.get("device_id") == device_id]
    if len(recipients) != 1:
        raise ValueError("Recipient is absent or duplicated")
    recipient = private_key(pem)
    if not isinstance(recipient, rsa.RSAPrivateKey) or recipient.key_size != 3072:
        raise ValueError("OTA decryption requires an RSA-3072 private key")
    key = recipient.decrypt(unb64(recipients[0]["wrapped_key"]),
                            padding.OAEP(mgf=padding.MGF1(hashes.SHA256()),
                                         algorithm=hashes.SHA256(), label=None))
    plaintext = AESGCM(key).decrypt(unb64(header["nonce"]), blob[offset:], blob[:offset])
    if digest(plaintext) != header["plaintext_sha256"]:
        raise ValueError("Decrypted OTA image hash mismatch")
    return header, plaintext


def normalize_mac(value):
    if not isinstance(value, str) or not re.fullmatch(r"(?:[0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}", value):
        raise ValueError("MAC must use six colon-separated hexadecimal bytes")
    return value.lower()


def new_identity(role, mac):
    _, _, ec, _, rsa, _ = crypto()
    if role not in ("s3", "wroom"):
        raise ValueError("Unknown device role")
    mac = normalize_mac(mac)
    auth = ec.generate_private_key(ec.SECP256R1())
    decrypt = rsa.generate_private_key(public_exponent=65537, key_size=3072)
    return {"device_id": role + "-" + mac.replace(":", ""), "role": role, "mac": mac,
            "auth_key": pem_private(auth).decode(), "auth_public_key": pem_public(auth.public_key()).decode(),
            "decrypt_key": pem_private(decrypt).decode(), "decrypt_public_key": pem_public(decrypt.public_key()).decode()}


def identity_image(identity, partition_size):
    encoded = canonical(identity)
    if len(encoded) + 12 > 0x4000 or partition_size < 0x4000:
        raise ValueError("Factory identity exceeds the protected identity area")
    return b"NFID1\r\n\0" + struct.pack("<I", len(encoded)) + encoded + b"\xff" * (partition_size - 12 - len(encoded))


def authorize_security(profile, devices, allowlist, confirmation, hardware_effects=None):
    """Must run BEFORE flash/reset; a secure bootloader can burn on first boot."""
    if profile == "development" or (profile == "security-test" and hardware_effects is False):
        return
    if profile not in PROFILES or not allowlist:
        raise ValueError("Security effects require a MAC allowlist")
    document = json.loads(Path(allowlist).read_text(encoding="utf-8"))
    allowed = {normalize_mac(mac) for mac in document.get("macs", [])}
    actual = [normalize_mac(d["mac"]) for d in devices]
    if not actual or len(actual) != len(set(actual)) or any(mac not in allowed for mac in actual):
        raise ValueError("Every selected chip must appear in the security MAC allowlist")
    expected = "SECURE " + " ".join(actual)
    if confirmation != expected:
        raise ValueError("Security confirmation must exactly equal: " + expected)


def config_security(text):
    enabled = {line.split("=", 1)[0] for line in text.splitlines() if line.endswith("=y")}
    sb = "CONFIG_SECURE_BOOT" in enabled
    fe = bool({"CONFIG_SECURE_FLASH_ENC_ENABLED", "CONFIG_FLASH_ENCRYPTION_ENABLED"} & enabled)
    dl = "CONFIG_SECURE_DISABLE_ROM_DL_MODE" in enabled
    auto = bool({"CONFIG_SECURE_ENABLE_SECURE_ROM_DL_MODE", "CONFIG_SECURE_BOOT",
                 "CONFIG_SECURE_FLASH_ENC_ENABLED", "CONFIG_SECURE_DISABLE_ROM_DL_MODE"} & enabled)
    return {"secure_boot": sb, "flash_encryption": fe, "download_disabled": dl, "auto_burn": auto}


def validate_profile(profile, text):
    state = config_security(text)
    if profile == "development" and any(state.values()):
        raise ValueError("Development build contains security/eFuse enablement; refusing it")
    if profile == "production" and not (state["secure_boot"] and state["flash_encryption"]):
        raise ValueError("Security profile requires Secure Boot and Flash Encryption")
    if profile == "production":
        required = {"CONFIG_SECURE_FLASH_ENCRYPTION_MODE_RELEASE=y", "CONFIG_SECURE_DISABLE_ROM_DL_MODE=y"}
        if not required <= set(text.splitlines()):
            raise ValueError("Production requires release encryption and disabled ROM download")
        for flag in ("CONFIG_SECURE_BOOT_ALLOW_JTAG=y", "CONFIG_SECURE_BOOT_INSECURE=y",
                     "CONFIG_SECURE_INSECURE_ALLOW_DL_MODE=y"):
            if flag in text.splitlines():
                raise ValueError("Production config permits an insecure debug/download option")
    return state


def verified_artifacts(manifest_path, profile=None):
    """Read an immutable local manufacturing manifest, with no source-tree guessing."""
    manifest_path = Path(manifest_path).resolve()
    data = json.loads(manifest_path.read_text(encoding="utf-8"))
    selected = profile or data.get("profile")
    if (selected not in PROFILES or data.get("profile") != selected or data.get("schema") != 1
            or data.get("role") not in ("s3", "wroom") or not data.get("artifacts")):
        raise ValueError("Invalid manufacturing artifact manifest")
    expected_chip = "esp32s3" if data["role"] == "s3" else "esp32"
    if data.get("chip") != expected_chip:
        raise ValueError("Manifest role/chip mismatch")
    config = manifest_path.parent / data.get("sdkconfig", "sdkconfig")
    if not config.resolve().is_relative_to(manifest_path.parent) or digest(config.read_bytes()) != data.get("sdkconfig_sha256"):
        raise ValueError("Manufacturing sdkconfig hash/path mismatch")
    security = validate_profile(selected, config.read_text(encoding="utf-8"))
    if any(data.get("security", {}).get(k) != value for k, value in security.items()):
        raise ValueError("Manifest security status disagrees with sdkconfig")
    if data["role"] == "wroom" and data.get("min_revision", 0) < 300 and selected != "development":
        raise ValueError("Secure Boot V2 WROOM requires ESP32 ECO3 or newer")
    checked, previous = [], 0
    for row in sorted(data["artifacts"], key=lambda r: int(str(r["offset"]), 0)):
        offset = int(str(row["offset"]), 0)
        path = (manifest_path.parent / row["path"]).resolve()
        if not path.is_relative_to(manifest_path.parent):
            raise ValueError("Manufacturing artifact path escapes manifest directory")
        content = path.read_bytes()
        if not content or len(content) != row["size"] or digest(content) != row["sha256"]:
            raise ValueError("Manufacturing artifact hash/size mismatch")
        if offset < previous or offset + len(content) > data["flash_size"]:
            raise ValueError("Overlapping or oversized manufacturing image")
        previous = offset + len(content)
        checked.append((offset, path))
    return data, checked


def sign_esp_image(source, output, signing_key, *, python=sys.executable, idf_env=None):
    """Use Espressif's verifier as well as signer; keys never enter release packages."""
    key = private_key(Path(signing_key).read_bytes())
    rsa = crypto()[4]
    if not isinstance(key, rsa.RSAPrivateKey) or key.key_size != 3072:
        raise ValueError("Secure Boot V2 requires an RSA-3072 signing key")
    output = Path(output)
    if output.resolve() == Path(source).resolve():
        raise ValueError("Offline signing must preserve the source image")
    subprocess.run([str(python), "-m", "espsecure", "sign_data", "--version", "2", "--keyfile",
                    str(signing_key), "--output", str(output), str(source)], check=True, env=idf_env)
    subprocess.run([str(python), "-m", "espsecure", "verify_signature", "--version", "2", "--keyfile",
                    str(signing_key), str(output)], check=True, env=idf_env)


def release_bundle(spec, artifacts, ingest_public_key, manifest_private_key):
    """Return only encrypted public artifacts and their independently signed manifest."""
    if spec.get("security_profile") != "production":
        raise ValueError("Public OTA releases must use the production security profile")
    if spec.get("channel") not in ("stable", "public-beta", "developer-beta"):
        raise ValueError("Unknown OTA channel")
    manifest = dict(spec, schema=1, artifacts=[])
    upload = []
    for target, row in artifacts.items():
        if target not in ("s3", "wroom"):
            raise ValueError("Unknown release target")
        metadata = {"product_id": spec["product_id"], "chip": "esp32s3" if target == "s3" else "esp32",
                    "version": row.get("version", spec["version"]), "security_profile": "production"}
        envelope = encrypt_envelope(row["image"], metadata, {"cloud-ingest": ingest_public_key})
        manifest["artifacts"].append(dict(metadata, target=target, sha256=digest(envelope), bytes=len(envelope)))
        upload.append({"target": target, "data": b64(envelope)})
    return {"manifest": signed_wrapper(manifest, manifest_private_key), "artifacts": upload}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    identity = sub.add_parser("identity")
    identity.add_argument("--role", choices=("s3", "wroom"), required=True)
    identity.add_argument("--mac", required=True)
    identity.add_argument("--output", type=Path, required=True)
    package = sub.add_parser("release")
    package.add_argument("--release-id", required=True)
    package.add_argument("--product-id", default="anyplay-cube", choices=("anyplay-cube",))
    package.add_argument("--version", required=True)
    package.add_argument("--channel", choices=("stable", "public-beta", "developer-beta"), required=True)
    package.add_argument("--s3", type=Path)
    package.add_argument("--wroom", type=Path)
    package.add_argument("--wroom-version")
    package.add_argument("--ingest-public-key", type=Path, required=True)
    package.add_argument("--manifest-key", type=Path, required=True)
    package.add_argument("--firmware-public-key", type=Path, required=True)
    package.add_argument("--output", type=Path, required=True)
    args = parser.parse_args(argv)
    try:
        if args.output.exists():
            raise ValueError("Refusing to overwrite an existing identity/release file")
        if args.action == "identity":
            value = new_identity(args.role, args.mac)
        else:
            selected = {k: p for k, p in (("s3", args.s3), ("wroom", args.wroom)) if p}
            if not selected:
                raise ValueError("At least one signed firmware image is required")
            for path in selected.values():
                subprocess.run([sys.executable, "-m", "espsecure", "verify_signature", "--version", "2",
                                "--keyfile", str(args.firmware_public_key), str(path)], check=True)
            value = release_bundle({"release_id": args.release_id, "product_id": args.product_id,
                                    "version": args.version, "channel": args.channel,
                                    "security_profile": "production"},
                                   {k: {"image": p.read_bytes(), "version": args.wroom_version or args.version
                                        if k == "wroom" else args.version} for k, p in selected.items()},
                                   args.ingest_public_key.read_bytes(), args.manifest_key.read_bytes())
        args.output.parent.mkdir(parents=True, exist_ok=True)
        # Exclusive creation avoids accidentally replacing provisioned identities.
        with args.output.open("x", encoding="utf-8") as stream:
            json.dump(value, stream, ensure_ascii=False, indent=2)
            stream.write("\n")
        if args.action == "identity":
            os.chmod(args.output, 0o600)
        print(args.output)
        return 0
    except (ValueError, OSError, KeyError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"production.py: {error}\n")


if __name__ == "__main__":
    main()
