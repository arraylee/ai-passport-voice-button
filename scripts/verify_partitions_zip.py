#!/usr/bin/env python3
"""Independently verify an AI PASSPORT production -partitions.zip archive."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import sys
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from verify_web_image import parse_partitions, verify_esp_image

FLASH_BYTES = 0x800000
PRESERVED_RANGES = [
    ("legacy_ordinary_nvs", 0x9000, 0xF000),
    ("voice_nvs", 0x310000, 0x316000),
    ("legacy_cardid", 0x356000, 0x35A000),
]


def verify_zip(zip_path: Path, build_dir: Path | None = None):
    raw_zip = zip_path.read_bytes()
    zip_sha = hashlib.sha256(raw_zip).hexdigest()

    with zipfile.ZipFile(zip_path, "r") as zf:
        names = set(zf.namelist())
        for req in ("flasher_args.json", "firmware-manifest.json", "SHA256SUMS"):
            if req not in names:
                raise ValueError(f"ZIP 缺少必需文件: {req}")

        # Validate confinement of all archive entries
        for name in names:
            p = PurePosixPath(name)
            if p.is_absolute() or ".." in p.parts:
                raise ValueError(f"非法路径逃逸 ZIP 根目录: {name}")

        # Verify SHA256SUMS covers every non-SHA256SUMS file
        sums_lines = [ln.strip() for ln in zf.read("SHA256SUMS").decode("utf-8").splitlines() if ln.strip()]
        sums_map = {}
        for ln in sums_lines:
            parts = ln.split(None, 1)
            if len(parts) != 2:
                raise ValueError(f"SHA256SUMS 格式错误: {ln}")
            digest, fname = parts[0].lower(), parts[1].lstrip("*")
            if fname in sums_map:
                raise ValueError(f"SHA256SUMS 重复条目: {fname}")
            if fname not in names:
                raise ValueError(f"SHA256SUMS 引用不存在文件: {fname}")
            actual = hashlib.sha256(zf.read(fname)).hexdigest()
            if actual != digest:
                raise ValueError(f"SHA256 不匹配 ({fname}): {actual} != {digest}")
            sums_map[fname] = digest

        flasher = json.loads(zf.read("flasher_args.json").decode("utf-8"))
        manifest = json.loads(zf.read("firmware-manifest.json").decode("utf-8"))

        if flasher.get("extra_esptool_args", {}).get("chip") != "esp32c3":
            raise ValueError("flasher_args.json chip 不是 esp32c3")
        fs = flasher.get("flash_settings", {})
        if fs.get("flash_mode") != "dio" or fs.get("flash_freq") != "80m" or fs.get("flash_size") != "8MB":
            raise ValueError(f"flash_settings 异常: {fs}")

        flash_files = flasher.get("flash_files", {})
        if not flash_files:
            raise ValueError("flash_files 为空")

        # Parse addresses & reject duplicate numeric addresses
        parsed = []
        seen_addrs = set()
        for addr_str, rel_path in flash_files.items():
            addr = int(addr_str, 0)
            if addr < 0 or addr % 4096 != 0:
                raise ValueError(f"地址未 4KiB 对齐或为负: {addr_str}")
            if addr in seen_addrs:
                raise ValueError(f"重复地址键: {addr_str}")
            seen_addrs.add(addr)
            p = PurePosixPath(rel_path)
            if p.is_absolute() or ".." in p.parts or rel_path not in names:
                raise ValueError(f"flash_files 引用非法或缺失文件: {rel_path}")
            if rel_path not in sums_map:
                raise ValueError(f"flash_files 文件未包含在 SHA256SUMS 中: {rel_path}")
            blob = zf.read(rel_path)
            erase_start = (addr // 4096) * 4096
            erase_end = ((addr + len(blob) + 4095) // 4096) * 4096
            if erase_end > FLASH_BYTES:
                raise ValueError(f"段 {rel_path} 超出 8MB Flash")
            for pname, pstart, pend in PRESERVED_RANGES:
                if erase_start < pend and erase_end > pstart:
                    raise ValueError(f"段 {rel_path} 擦除范围 0x{erase_start:x}..0x{erase_end:x} 侵占保留区 {pname}")
            parsed.append({
                "offset": addr,
                "file": rel_path,
                "size": len(blob),
                "erase_start": erase_start,
                "erase_end": erase_end,
                "sha256": hashlib.sha256(blob).hexdigest(),
                "blob": blob,
            })

        parsed.sort(key=lambda s: s["offset"])
        for prev, curr in zip(parsed, parsed[1:]):
            if prev["erase_end"] > curr["erase_start"]:
                raise ValueError(f"段擦除范围重叠: {prev['file']} 与 {curr['file']}")

        # Required segments: 0x0 bootloader, 0x8000 partition table, 0x10000 app
        by_off = {s["offset"]: s for s in parsed}
        if set(by_off.keys()) != {0x0, 0x8000, 0x10000}:
            raise ValueError(f"段地址集合不符: {[hex(k) for k in by_off]}")

        verify_esp_image(by_off[0x0]["blob"], "ZIP bootloader")
        parts = parse_partitions(by_off[0x8000]["blob"])
        app_info = verify_esp_image(by_off[0x10000]["blob"], "ZIP app")
        app_part = next(p for p in parts if p["name"] == "factory")
        if by_off[0x10000]["erase_end"] > app_part["offset"] + app_part["size"]:
            raise ValueError("app 超出 factory 分区大小")

        # Cross-check manifest
        m_segs = {int(s["offset"], 0) if isinstance(s["offset"], str) else s["offset"]: s for s in manifest["segments"]}
        if set(m_segs.keys()) != set(by_off.keys()):
            raise ValueError("firmware-manifest.json 段集合与 flasher_args.json 不一致")
        for off, seg in by_off.items():
            ms = m_segs[off]
            if ms["file"] != seg["file"] or ms["size"] != seg["size"] or ms["sha256"] != seg["sha256"]:
                raise ValueError(f"manifest 段信息不匹配: {seg['file']}")

        # Optionally cross-check against build outputs
        if build_dir is not None:
            expected_build = {
                0x0: build_dir / "bootloader" / "bootloader.bin",
                0x8000: build_dir / "partition_table" / "partition-table.bin",
                0x10000: build_dir / "passport_voice_button.bin",
            }
            for off, bpath in expected_build.items():
                if hashlib.sha256(bpath.read_bytes()).hexdigest() != by_off[off]["sha256"]:
                    raise ValueError(f"ZIP 中的 {by_off[off]['file']} 与 build 产物 {bpath} 不一致")

    return {
        "zip": str(zip_path),
        "zip_size": len(raw_zip),
        "zip_sha256": zip_sha,
        "verified": True,
        "app_bytes": app_info["image_bytes"],
        "segments": [
            {k: v for k, v in s.items() if k != "blob"} for s in parsed
        ],
    }


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("zip_path", type=Path)
    ap.add_argument("--build-dir", type=Path, default=None)
    args = ap.parse_args()
    report = verify_zip(args.zip_path, args.build_dir)
    print(json.dumps(report, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
