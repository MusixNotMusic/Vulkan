#!/usr/bin/env python3
"""Fetch selected WDAS cloud dataset files from the public Disney archive.

The full wdas_cloud.zip is ~3 GB, so this helper reads the ZIP central
directory over HTTP range requests and downloads only the requested members.

    python tools/download_disney_cloud.py
    python tools/download_disney_cloud.py wdas_cloud_eighth.vdb wdas_cloud_quarter.vdb

Dataset: https://github.com/datalad-datasets/disneyanimation-cloud
Source:  https://assets.disneyanimation.com/wdas_cloud.zip
License: CC BY-SA 3.0, Copyright 2017 Disney Enterprises, Inc.
         Reference photograph by Kevin Udy, Colorado Clouds Blog (CC BY-SA 3.0).
"""
from __future__ import annotations

import struct
import sys
import urllib.request
import zlib
from pathlib import Path

URL = "https://assets.disneyanimation.com/wdas_cloud.zip"
DEFAULT_FILES = [
    "wdas_cloud_eighth.vdb",
    "wdas_cloud_hyperion_render.png",
    "wdas_cloud_mitsuba_scene.png",
    "wdas_cloud_mitsuba_scene.xml",
    "README.txt",
]


def head_size(url: str) -> int:
    request = urllib.request.Request(url, method="HEAD", headers={"User-Agent": "VulkanFramework-cloud-fetch"})
    with urllib.request.urlopen(request, timeout=60) as response:
        return int(response.headers["Content-Length"])


def fetch_range(url: str, start: int, end: int) -> bytes:
    request = urllib.request.Request(
        url,
        headers={"Range": f"bytes={start}-{end}", "User-Agent": "VulkanFramework-cloud-fetch"},
    )
    with urllib.request.urlopen(request, timeout=180) as response:
        data = response.read()
    expected = end - start + 1
    if len(data) != expected:
        raise RuntimeError(f"range {start}-{end}: got {len(data)} bytes, expected {expected}")
    return data


def read_central_directory(url: str, size: int):
    tail_size = min(size, 65_557)
    tail_start = size - tail_size
    tail = fetch_range(url, tail_start, size - 1)
    eocd = tail.rfind(b"PK\x05\x06")
    if eocd < 0:
        raise RuntimeError("ZIP end-of-central-directory record not found")
    _, _, _, _, entries, cd_size, cd_offset, comment_len = struct.unpack_from("<4sHHHHIIH", tail, eocd)
    if eocd + 22 + comment_len != len(tail):
        # Comment may be non-empty; the found record may not be the final one.
        eocd = tail.rfind(b"PK\x05\x06", 0, len(tail) - 22)
        _, _, _, _, entries, cd_size, cd_offset, comment_len = struct.unpack_from("<4sHHHHIIH", tail, eocd)
    if cd_offset == 0xFFFFFFFF or cd_size == 0xFFFFFFFF:
        raise RuntimeError("ZIP64 archives are not supported by this helper")
    cd = fetch_range(url, cd_offset, cd_offset + cd_size - 1)
    index = {}
    position = 0
    while position + 46 <= len(cd):
        fields = struct.unpack_from("<4sHHHHHHIIIHHHHHII", cd, position)
        if fields[0] != b"PK\x01\x02":
            raise RuntimeError(f"bad central directory signature at {position}")
        (_, _, _, flags, method, _, _, crc, comp_size, uncomp_size, name_len, extra_len, comment_len,
         _, _, _, local_offset) = fields
        name = cd[position + 46 : position + 46 + name_len].decode("utf-8", errors="replace")
        extra = cd[position + 46 + name_len : position + 46 + name_len + extra_len]
        # Parse ZIP64 extra field if needed (not expected for this archive).
        if comp_size == 0xFFFFFFFF or uncomp_size == 0xFFFFFFFF or local_offset == 0xFFFFFFFF:
            raise RuntimeError(f"ZIP64 entry not supported: {name}")
        index[name] = {
            "method": method,
            "flags": flags,
            "crc": crc,
            "comp_size": comp_size,
            "uncomp_size": uncomp_size,
            "local_offset": local_offset,
        }
        position += 46 + name_len + extra_len + comment_len
    return index


def download_member(url: str, entry: dict, destination: Path) -> None:
    local = fetch_range(url, entry["local_offset"], entry["local_offset"] + 29)
    if local[:4] != b"PK\x03\x04":
        raise RuntimeError("bad local file header")
    _, _, _, _, _, _, _, _, _, name_len, extra_len = struct.unpack_from("<4sHHHHHIIIHH", local, 0)
    data_start = entry["local_offset"] + 30 + name_len + extra_len
    compressed = fetch_range(url, data_start, data_start + entry["comp_size"] - 1)
    if entry["method"] == 0:
        data = compressed
    elif entry["method"] == 8:
        data = zlib.decompress(compressed, -15)
    else:
        raise RuntimeError(f"unsupported ZIP compression method {entry['method']}")
    if len(data) != entry["uncomp_size"]:
        raise RuntimeError(f"size mismatch: {len(data)} vs {entry['uncomp_size']}")
    if (zlib.crc32(data) & 0xFFFFFFFF) != entry["crc"]:
        raise RuntimeError("CRC mismatch")
    destination.parent.mkdir(parents=True, exist_ok=True)
    destination.write_bytes(data)
    print(f"wrote {destination} ({len(data) / 1024:.1f} KiB)")


def main() -> None:
    root = Path(__file__).resolve().parent.parent
    output_dir = root / "build" / "disney_cloud_src"
    members = sys.argv[1:] or DEFAULT_FILES
    print(f"HEAD {URL}")
    size = head_size(URL)
    print(f"archive size {size / (1024 * 1024):.1f} MiB; reading ZIP central directory...")
    index = read_central_directory(URL, size)
    for member in members:
        key = member if member in index else next((k for k in index if k.endswith("/" + member)), None)
        if key is None:
            print(f"skip  {member} (not found; candidates: {[k for k in index if k.endswith('.vdb')]})")
            continue
        destination = output_dir / Path(key).name
        if destination.exists() and destination.stat().st_size == index[key]["uncomp_size"]:
            print(f"skip  {destination} (already present)")
            continue
        download_member(URL, index[key], destination)


if __name__ == "__main__":
    main()
