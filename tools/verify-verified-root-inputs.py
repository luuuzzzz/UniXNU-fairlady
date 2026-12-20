#!/usr/bin/env python3
"""Fail-closed verification of the v38 owner-signed VerifiedRoot policy inputs.

This tool checks only public inputs: the RSA-3072 public key anchor, the three
manifest envelopes (OS, SystemOS, AppOS), their header/signature/hash-table
construction, and their agreement with the committed metadata in
v38/verified-root/verification.json.  The private owner key is never needed and
must never be present in the repository or CI workspace.
"""
import argparse
import hashlib
import json
import re
import struct
import subprocess
import sys
import tempfile
import uuid
from pathlib import Path

REPO = Path(__file__).resolve().parents[1]
HEADER = struct.Struct("<8s4I2Q16s32s32s32sQ")
MAGIC = b"VROOT01\0"
KEY_MAGIC = b"VROOTKEY"
BLOCK_BYTES = 4096
HEADER_BYTES = 160
KEY_BYTES = 395
SIGNATURE_BYTES = 384
SCHEMA = "fairlady-v38-verified-root-owner-policy/v1"
WINDOWS = ("os", "systemos", "appos")


def fail(message):
    print(f"error: {message}", file=sys.stderr)
    raise SystemExit(1)


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def public_anchor(public_key):
    info = subprocess.check_output(
        ["openssl", "rsa", "-pubin", "-in", str(public_key), "-text", "-noout"], text=True)
    if not re.search(r"(?:Exponent|exponent): 65537\b", info):
        fail("owner public key exponent is not 65537")
    line = subprocess.check_output(
        ["openssl", "rsa", "-pubin", "-in", str(public_key), "-modulus", "-noout"], text=True)
    modulus = bytes.fromhex(line.strip().split("=", 1)[1])
    if len(modulus) != 384 or not modulus[0] & 0x80 or not modulus[-1] & 1:
        fail("owner public key is not an RSA-3072 modulus")
    return KEY_MAGIC + modulus + b"\x01\x00\x01"


def verify_signature(public_key, header, signature):
    if len(signature) != SIGNATURE_BYTES:
        fail(f"signature length is {len(signature)}, expected {SIGNATURE_BYTES}")
    with tempfile.TemporaryDirectory(prefix="v38-vr-verify-") as tmp:
        header_path = Path(tmp) / "header.bin"
        signature_path = Path(tmp) / "signature.bin"
        header_path.write_bytes(header)
        signature_path.write_bytes(signature)
        result = subprocess.run(
            ["openssl", "dgst", "-sha256", "-verify", str(public_key), "-signature",
             str(signature_path), str(header_path)], capture_output=True, text=True)
        if result.returncode != 0:
            fail(f"owner RSA-3072 signature verification failed: {result.stderr.strip() or result.stdout.strip()}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--verification", type=Path,
                        default=REPO / "v38/verified-root/verification.json")
    parser.add_argument("--assets-dir", type=Path, required=True,
                        help="directory containing the three manifest-*.bin assets and trusted-key.bin")
    parser.add_argument("--quiet", action="store_true")
    args = parser.parse_args()

    verification = json.loads(args.verification.read_text(encoding="utf-8"))
    if verification.get("schema") != SCHEMA:
        fail(f"verification schema is {verification.get('schema')!r}, expected {SCHEMA!r}")
    base = args.verification.parent
    public_key = (base / verification["owner_key"]["public_key_pem_file"]).resolve()
    canonical_key = (base / verification["owner_key"]["trusted_key_anchor_file"]).resolve()
    if not public_key.is_file() or not canonical_key.is_file():
        fail("missing committed public key PEM or canonical trusted-key anchor")
    if sha256_file(public_key) != verification["owner_key"]["public_key_pem_sha256"]:
        fail("owner-public.pem SHA-256 does not match verification.json")
    anchor = public_anchor(public_key)
    if anchor != canonical_key.read_bytes():
        fail("committed trusted-key.bin is not derived from owner-public.pem")
    key_sha = sha256_bytes(anchor)
    if key_sha != verification["owner_key"]["trusted_key_sha256"]:
        fail("trusted-key anchor SHA-256 does not match verification.json")
    asset_key = args.assets_dir / "trusted-key.bin"
    if not asset_key.is_file() or asset_key.read_bytes() != anchor:
        fail("downloaded trusted-key.bin does not match the committed owner anchor")

    root_matching = verification["root_matching"]
    xml = root_matching["xml"].encode("utf-8") + (b"\0" if root_matching.get("xml_nul_terminated") else b"")
    if len(xml) != root_matching["xml_bytes"] or sha256_bytes(xml) != root_matching["xml_sha256"]:
        fail("root_matching XML metadata is inconsistent")
    expected_os_uuid = [entry for entry in verification["policies"] if entry["name"] == "os"][0]["volume_uuid"]
    if f"<string>{expected_os_uuid}</string>" not in root_matching["xml"]:
        fail("root_matching XML does not contain the uppercase OS volume UUID")
    if verification["root_matching"]["os_volume_uuid"] != expected_os_uuid.lower():
        fail("root_matching OS UUID metadata disagrees with policy metadata")

    seen_image_sizes = set()
    for window in WINDOWS:
        policy = [entry for entry in verification["policies"] if entry["name"] == window]
        if len(policy) != 1:
            fail(f"verification.json must contain exactly one policy for {window}")
        policy = policy[0]
        path = args.assets_dir / policy["asset_name"]
        if not path.is_file():
            fail(f"missing policy asset {path}")
        size = path.stat().st_size
        if size != policy["manifest_bytes"]:
            fail(f"{window} manifest size {size} != expected {policy['manifest_bytes']}")
        if sha256_file(path) != policy["manifest_sha256"]:
            fail(f"{window} manifest SHA-256 mismatch")
        if size < HEADER_BYTES + SIGNATURE_BYTES or size % 1:
            fail(f"{window} manifest is truncated")
        with open(path, "rb") as handle:
            header = handle.read(HEADER_BYTES)
            signature = handle.read(SIGNATURE_BYTES)
            if len(header) != HEADER_BYTES or len(signature) != SIGNATURE_BYTES:
                fail(f"{window} manifest header/signature is truncated")
        fields = HEADER.unpack(header)
        (magic, version, header_bytes, block_bytes, reserved, image_bytes, block_count,
         raw_uuid, image_sha, table_sha, key_digest, generation) = fields
        if magic != MAGIC or version != 1 or header_bytes != HEADER_BYTES or block_bytes != BLOCK_BYTES or reserved != 0:
            fail(f"{window} header format fields are invalid")
        if generation != policy["generation"] or generation < 1:
            fail(f"{window} header generation is invalid")
        if image_bytes != policy["image_bytes"] or block_bytes != policy["block_bytes"]:
            fail(f"{window} header image geometry mismatch")
        expected_count = image_bytes // BLOCK_BYTES + (1 if image_bytes % BLOCK_BYTES else 0)
        if block_count != policy["block_count"] or block_count != expected_count:
            fail(f"{window} header block count mismatch")
        if size != HEADER_BYTES + SIGNATURE_BYTES + block_count * 32:
            fail(f"{window} manifest length does not match declared hash table")
        if str(uuid.UUID(bytes=raw_uuid)).upper() != policy["volume_uuid"].upper():
            fail(f"{window} header volume UUID mismatch")
        if image_sha.hex() != policy["image_sha256"]:
            fail(f"{window} header image SHA-256 mismatch")
        if table_sha.hex() != policy["hash_table_sha256"]:
            fail(f"{window} header hash-table SHA-256 mismatch")
        if key_digest.hex() != key_sha:
            fail(f"{window} header trusted-key SHA-256 does not match owner anchor")
        if policy["trusted_key_sha256"] != key_sha:
            fail(f"{window} policy metadata trusted-key SHA-256 does not match owner anchor")
        with open(path, "rb") as handle:
            handle.seek(HEADER_BYTES + SIGNATURE_BYTES)
            table = handle.read()
        if sha256_bytes(table) != table_sha.hex():
            fail(f"{window} embedded hash table SHA-256 mismatch")
        verify_signature(public_key, header, signature)
        if image_bytes in seen_image_sizes:
            fail("two VerifiedRoot policies claim the same image size (ambiguous window match)")
        seen_image_sizes.add(image_bytes)
        if not args.quiet:
            print(f"OK {window}: uuid={policy['volume_uuid']} image_bytes={image_bytes} "
                  f"blocks={block_count} manifest_bytes={size} manifest_sha256={policy['manifest_sha256']}")

    if len(seen_image_sizes) != 3:
        fail("verification.json must describe exactly three distinct policy windows")
    if not args.quiet:
        print(f"OK owner RSA-3072 anchor sha256={key_sha}; root-matching XML sha256={root_matching['xml_sha256']}")


if __name__ == "__main__":
    main()