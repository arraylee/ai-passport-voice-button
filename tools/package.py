#!/usr/bin/env python3
"""Package voice-button v0.3.2 (CN or isolated EN) production -partitions.zip and safe web BIN."""
import argparse
from pathlib import Path
import hashlib
import json
import shutil
import sys
import zipfile

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "scripts"))
from verify_web_image import verify_web_image
from verify_partitions_zip import verify_zip

ap = argparse.ArgumentParser()
ap.add_argument("--lang", choices=["zh", "en"], default="zh")
args = ap.parse_args()

BASE_VERSION = "0.3.2"
VERSION = f"{BASE_VERSION}-en" if args.lang == "en" else BASE_VERSION
BUILD_DIR = root / ("build-en" if args.lang == "en" else "build")
RELEASE_NAME = f"voice-button-v{VERSION}"
out = root / "release" / RELEASE_NAME
if out.exists():
    shutil.rmtree(out)
out.mkdir(parents=True, exist_ok=True)

segments_spec = [
    (0x0, "bootloader.bin", BUILD_DIR / "bootloader/bootloader.bin"),
    (0x8000, "partition-table.bin", BUILD_DIR / "partition_table/partition-table.bin"),
    (0x10000, "passport_voice_button.bin", BUILD_DIR / "passport_voice_button.bin"),
]

seg_records = []
flash_files = {}
for offset, name, src in segments_spec:
    data = src.read_bytes()
    (out / name).write_bytes(data)
    erase_start = (offset // 4096) * 4096
    erase_end = ((offset + len(data) + 4095) // 4096) * 4096
    assert erase_end <= 0x310000
    assert erase_end <= 0x9000 or erase_start >= 0xF000
    flash_files[hex(offset)] = name
    seg_records.append({
        "file": name,
        "offset": hex(offset),
        "offset_int": offset,
        "size": len(data),
        "erase_start": hex(erase_start),
        "erase_end": hex(erase_end),
        "sha256": hashlib.sha256(data).hexdigest(),
    })

app_data = (out / "passport_voice_button.bin").read_bytes()
web_len = 0x10000 + len(app_data)
assert web_len <= 0x310000
web = bytearray(b"\xff" * web_len)
for offset, name, _ in segments_spec:
    d = (out / name).read_bytes()
    web[offset : offset + len(d)] = d

web_name = f"{RELEASE_NAME}-web-0x0.bin"
(out / web_name).write_bytes(web)
web_report = verify_web_image(out / web_name)
assert web_report["app"]["image_bytes"] == len(app_data)

flasher_args = {
    "write_flash_args": ["--flash_mode", "dio", "--flash_size", "8MB", "--flash_freq", "80m"],
    "flash_settings": {"flash_mode": "dio", "flash_size": "8MB", "flash_freq": "80m"},
    "flash_files": flash_files,
    "bootloader": {"offset": "0x0", "file": "bootloader.bin", "encrypted": "false"},
    "partition-table": {"offset": "0x8000", "file": "partition-table.bin", "encrypted": "false"},
    "app": {"offset": "0x10000", "file": "passport_voice_button.bin", "encrypted": "false"},
    "extra_esptool_args": {
        "after": "hard_reset",
        "before": "default_reset",
        "stub": True,
        "chip": "esp32c3",
    },
}

manifest = {
    "project": "ai-passport-voice-button",
    "version": VERSION,
    "default_language": args.lang,
    "chip": "esp32c3",
    "flash_bytes": 0x800000,
    "device_flashing_performed": False,
    "hardware_acceptance": "pending",
    "protected_range": {"start": "0x356000", "size": "0x4000"},
    "dedicated_nvs": {"start": "0x310000", "size": "0x6000"},
    "profiles": {
        "os": ["mac", "windows"],
        "ime": ["system", "wetype", "ai_voice"],
        "modes": ["hold_up", "toggle_up"],
        "send_keys": ["enter", "cmd_or_ctrl_enter", "off"],
        "brightness": ["low_20", "mid_50", "high_85"],
        "app_switcher": ["mac_cmd_tab_opt_restore", "win_alt_tab"],
        "power_saving": {"dim_sec": 15, "dim_percent": 8, "sleep_sec": 45, "ble_modem_sleep": True, "cpu_dfs_mhz": [40, 160]},
    },
    "segments": seg_records,
    "web_bin": {
        "file": web_name,
        "offset": "0x0",
        "size": len(web),
        "sha256": web_report["sha256"],
        "preserves_voice_nvs": True,
        "preserves_identity": True,
        "overwrites_ordinary_nvs": True,
    },
}

(out / "flasher_args.json").write_text(json.dumps(flasher_args, indent=2) + "\n", encoding="utf-8")
(out / "firmware-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
(out / "web-verification.json").write_text(json.dumps(web_report, indent=2) + "\n", encoding="utf-8")

preview_name = f"v{VERSION}-preview-sheet.png"
if (root / "assets" / preview_name).exists():
    shutil.copyfile(root / "assets" / preview_name, out / preview_name)
font_cov = "font-coverage-en.json" if args.lang == "en" else "font-coverage.json"
if (root / "evidence" / font_cov).exists():
    shutil.copyfile(root / "evidence" / font_cov, out / font_cov)

prod_files = [
    "bootloader.bin",
    "partition-table.bin",
    "passport_voice_button.bin",
    "flasher_args.json",
    "firmware-manifest.json",
]
sums_lines = []
for fn in sorted(prod_files):
    h = hashlib.sha256((out / fn).read_bytes()).hexdigest()
    sums_lines.append(f"{h}  {fn}")
(out / "SHA256SUMS").write_text("\n".join(sums_lines) + "\n", encoding="utf-8")

prod_zip = root / "release" / f"{RELEASE_NAME}-partitions.zip"
with zipfile.ZipFile(prod_zip, "w", zipfile.ZIP_DEFLATED) as zf:
    for fn in sorted(prod_files + ["SHA256SUMS"]):
        zf.write(out / fn, fn)

zip_report = verify_zip(prod_zip, BUILD_DIR)
(root / "evidence" / f"v{VERSION}-release-verification.json").write_text(
    json.dumps({"web": web_report, "partitions_zip": zip_report}, ensure_ascii=False, indent=2) + "\n",
    encoding="utf-8",
)
print(json.dumps({
    "version": VERSION,
    "lang": args.lang,
    "partitions_zip": str(prod_zip),
    "partitions_zip_sha256": zip_report["zip_sha256"],
    "web_bin": str(out / web_name),
    "web_bin_sha256": web_report["sha256"],
    "app_bytes": web_report["app"]["image_bytes"],
    "identity_gap_bytes": web_report["identity_gap"],
    "verified": True,
}, ensure_ascii=False, indent=2))
