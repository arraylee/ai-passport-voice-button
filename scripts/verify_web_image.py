#!/usr/bin/env python3
"""Validate an AI PASSPORT voice-button web BIN without writing any device."""
import argparse
import hashlib
import json
from pathlib import Path
import struct

FLASH_BYTES = 0x800000
VOICE_NVS_START = 0x310000
IDENTITY_START = 0x356000
IDENTITY_SIZE = 0x4000
PARTITION_OFFSET = 0x8000
APP_OFFSET = 0x10000
EXPECTED_PARTITIONS = {
    "nvs": (1, 2, 0x310000, 0x6000),
    "phy_init": (1, 1, 0xF000, 0x1000),
    "factory": (0, 0, 0x10000, 0x300000),
    "legacy_cardid": (1, 2, IDENTITY_START, IDENTITY_SIZE),
}


class VerificationError(ValueError):
    pass


def verify_esp_image(data, label="ESP image"):
    if len(data) < 24 or data[0] != 0xE9:
        raise VerificationError(f"{label}: 缺少 ESP 镜像头")
    count = data[1]
    if not 1 <= count <= 16:
        raise VerificationError(f"{label}: 无效段数量 {count}")
    chip = struct.unpack_from("<H", data, 12)[0]
    if chip != 5:
        raise VerificationError(f"{label}: 芯片不是 ESP32-C3 (id={chip})")
    if data[23] not in (0, 1):
        raise VerificationError(f"{label}: 无效 SHA256 标记")
    cursor = 24
    checksum = 0xEF
    segments = []
    for _ in range(count):
        if cursor + 8 > len(data):
            raise VerificationError(f"{label}: 段头被截断")
        address, size = struct.unpack_from("<II", data, cursor)
        cursor += 8
        if size > FLASH_BYTES or cursor + size > len(data):
            raise VerificationError(f"{label}: 段数据越界或被截断")
        for value in data[cursor : cursor + size]:
            checksum ^= value
        segments.append({"load_address": address, "size": size})
        cursor += size
    checksum_offset = cursor + (15 - cursor % 16)
    if checksum_offset >= len(data) or data[checksum_offset] != checksum:
        raise VerificationError(f"{label}: ESP XOR 校验失败或校验字节缺失")
    end = checksum_offset + 1
    appended = bool(data[23])
    if appended:
        if end + 32 > len(data) or data[end : end + 32] != hashlib.sha256(data[:end]).digest():
            raise VerificationError(f"{label}: ESP SHA256 校验失败或摘要被截断")
        end += 32
    return {
        "chip": "esp32c3",
        "segments": segments,
        "image_bytes": end,
        "sha256_appended": appended,
        "checksum_valid": True,
        "sha256_valid": True if appended else None,
    }


def parse_partitions(data):
    if len(data) < 32 or data[:2] != b"\xaa\x50":
        raise VerificationError("0x8000 缺少分区表魔数 aa50")
    parts = []
    raw = bytearray()
    digest_seen = False
    ended = False
    for offset in range(0, min(len(data), 0x1000), 32):
        entry = data[offset : offset + 32]
        if len(entry) != 32:
            raise VerificationError("分区记录被截断")
        if entry == b"\xff" * 32:
            ended = True
            break
        if entry[:2] == b"\xeb\xeb":
            if digest_seen or entry[2:16] != b"\xff" * 14 or entry[16:] != hashlib.md5(raw).digest():
                raise VerificationError("分区表 MD5 校验失败")
            digest_seen = True
            continue
        if digest_seen:
            raise VerificationError("MD5 记录后出现分区")
        magic, kind, subtype, start, size, label, flags = struct.unpack("<2sBBII16sI", entry)
        if magic != b"\xaa\x50":
            raise VerificationError("分区记录魔数无效")
        name = label.split(b"\0", 1)[0].decode("ascii")
        if not name or name in {p["name"] for p in parts}:
            raise VerificationError("分区名称为空或重复")
        if size == 0 or start < 0x9000 or start + size > FLASH_BYTES:
            raise VerificationError(f"分区 {name} 超出 8MB Flash 或覆盖引导区域")
        parts.append({"name": name, "type": kind, "subtype": subtype, "offset": start, "size": size, "flags": flags})
        raw.extend(entry)
    if not ended or not digest_seen:
        raise VerificationError("分区表缺少结束标记或 MD5")
    ordered = sorted(parts, key=lambda p: p["offset"])
    for prev, curr in zip(ordered, ordered[1:]):
        if prev["offset"] + prev["size"] > curr["offset"]:
            raise VerificationError("Flash 分区重叠")
    if set(p["name"] for p in parts) != set(EXPECTED_PARTITIONS):
        raise VerificationError("分区集合与约定布局不符")
    for p in parts:
        expected = EXPECTED_PARTITIONS[p["name"]]
        if (p["type"], p["subtype"], p["offset"], p["size"]) != expected or p["flags"] != 0:
            raise VerificationError(f"分区 {p['name']} 与受保护布局不符")
    return parts


def verify_web_image(path):
    data = Path(path).read_bytes()
    if not data or len(data) > VOICE_NVS_START:
        raise VerificationError("Web BIN 为空或触及专用 NVS / 身份区")
    if len(data) <= APP_OFFSET:
        raise VerificationError("不是完整 Web BIN：缺少 0x10000 应用")
    boot = verify_esp_image(data[:PARTITION_OFFSET], "0x0 引导程序")
    if (data[3] >> 4) != 3:
        raise VerificationError("引导头未配置为 8MB Flash")
    parts = parse_partitions(data[PARTITION_OFFSET:0x9000])
    app = verify_esp_image(data[APP_OFFSET:], "0x10000 应用")
    expected_len = APP_OFFSET + app["image_bytes"]
    if len(data) != expected_len:
        raise VerificationError(f"Web BIN 含多余尾填充: {len(data)} != {expected_len}")
    if any(v != 0xFF for v in data[boot["image_bytes"] : PARTITION_OFFSET]):
        raise VerificationError("引导程序与分区表之间出现非空填充")
    if any(v != 0xFF for v in data[0x9000:APP_OFFSET]):
        raise VerificationError("合并镜像在 0x9000..0xFFFF 范围包含非 0xFF 数据")
    erase_end = (len(data) + 4095) // 4096 * 4096
    if erase_end > VOICE_NVS_START or erase_end > IDENTITY_START:
        raise VerificationError("擦除边界触及 NVS 或身份区")
    return {
        "size": len(data),
        "end": len(data),
        "erase_end": erase_end,
        "sha256": hashlib.sha256(data).hexdigest(),
        "voice_nvs_start": VOICE_NVS_START,
        "identity_start": IDENTITY_START,
        "identity_size": IDENTITY_SIZE,
        "identity_gap": IDENTITY_START - erase_end,
        "flash_bytes": FLASH_BYTES,
        "bootloader": boot,
        "app": app,
        "partitions": parts,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    args = parser.parse_args()
    try:
        report = verify_web_image(args.image)
    except (OSError, ValueError) as error:
        parser.error(str(error))
    print(json.dumps(report, ensure_ascii=False, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
