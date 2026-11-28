#!/usr/bin/env python3
"""Verify ESP32-S31 EspHub application binary headers and slot limits."""

import hashlib
from pathlib import Path
import struct
import sys

ESP_IMAGE_MAGIC = 0xE9
ESP32S31_CHIP_ID = 32
ESP_APP_DESC_MAGIC = 0xABCD5432
MAX_APP_BYTES = 0x800000  # 8 MiB app slot in partitions.csv


def main() -> None:
    if len(sys.argv) < 2:
        raise SystemExit("Usage: verify_image.py <app.bin> [expected_version]")
    path = Path(sys.argv[1])
    expected_version = sys.argv[2] if len(sys.argv) > 2 else None
    image = path.read_bytes()

    if len(image) < 288:
        raise SystemExit(f"Image too small: {len(image)} bytes")
    if image[0] != ESP_IMAGE_MAGIC:
        raise SystemExit(f"Invalid ESP image magic: 0x{image[0]:02x}")
    if len(image) > MAX_APP_BYTES:
        raise SystemExit(f"Image ({len(image)} bytes) exceeds 8 MiB app slot ({MAX_APP_BYTES})")

    chip_id = struct.unpack_from("<H", image, 12)[0]
    if chip_id != ESP32S31_CHIP_ID:
        raise SystemExit(f"Unexpected chip_id {chip_id} (expected {ESP32S31_CHIP_ID} for esp32s31)")

    desc_magic = struct.unpack_from("<I", image, 32)[0]
    if desc_magic != ESP_APP_DESC_MAGIC:
        raise SystemExit(f"Invalid esp_app_desc_t magic: 0x{desc_magic:08x}")

    version = image[48:80].split(b"\0", 1)[0].decode("ascii")
    project_name = image[80:112].split(b"\0", 1)[0].decode("ascii")
    idf_version = image[144:176].split(b"\0", 1)[0].decode("ascii")
    elf_sha256 = image[176:208].hex()
    if elf_sha256 == "0" * 64:
        raise SystemExit("Empty app_elf_sha256")
    if expected_version and version != expected_version:
        raise SystemExit(f"Embedded version {version!r} != expected {expected_version!r}")

    sha256 = hashlib.sha256(image).hexdigest()
    print(
        f"Verified {path.name}: project={project_name} ver={version} idf={idf_version} "
        f"chip=esp32s31 size={len(image):,d}/{MAX_APP_BYTES:,d} sha256={sha256[:16]}"
    )


if __name__ == "__main__":
    main()
