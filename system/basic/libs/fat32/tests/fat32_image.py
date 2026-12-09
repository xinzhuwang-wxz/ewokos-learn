#!/usr/bin/env python3
import argparse
import hashlib
import json
import struct
import zlib
from pathlib import Path

SECTOR = 512
DISK_SECTORS = 69666
PARTITION_LBA = 2048
PARTITION_SECTORS = 67584
RESERVED_SECTORS = 32
FAT_SECTORS = 520
FAT_COUNT = 2
DATA_START = RESERVED_SECTORS + FAT_COUNT * FAT_SECTORS
ROOT_CLUSTER = 2
ANCHOR_CLUSTER = 3
ANCHOR_PAYLOAD = b"ticket-108-anchor\n" + bytes(range(256))
ANCHOR_SHA256 = hashlib.sha256(ANCHOR_PAYLOAD).hexdigest()
GPT_ENTRY_COUNT = 128
GPT_ENTRY_SIZE = 128
GPT_ENTRY_SECTORS = GPT_ENTRY_COUNT * GPT_ENTRY_SIZE // SECTOR


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def crc32(data):
    return zlib.crc32(data) & 0xFFFFFFFF


def sector(image, lba):
    return image[lba * SECTOR:(lba + 1) * SECTOR]


def put_sector(image, lba, data):
    assert len(data) == SECTOR
    image[lba * SECTOR:(lba + 1) * SECTOR] = data


def gpt_header(my_lba, backup_lba, entries_lba, entries, first_usable, last_usable):
    header = bytearray(SECTOR)
    header[:8] = b"EFI PART"
    struct.pack_into("<IIII", header, 8, 0x00010000, 92, 0, 0)
    struct.pack_into("<QQQQ", header, 24, my_lba, backup_lba, first_usable, last_usable)
    header[56:72] = bytes.fromhex("10810810810810810810810810810810")
    struct.pack_into("<QIII", header, 72, entries_lba, GPT_ENTRY_COUNT,
                     GPT_ENTRY_SIZE, crc32(entries))
    struct.pack_into("<I", header, 16, crc32(header[:92]))
    return header


def make_image():
    image = bytearray(DISK_SECTORS * SECTOR)
    mbr = bytearray(SECTOR)
    mbr[446 + 4] = 0xEE
    struct.pack_into("<II", mbr, 446 + 8, 1, DISK_SECTORS - 1)
    mbr[510:512] = b"\x55\xaa"
    put_sector(image, 0, mbr)

    entries = bytearray(GPT_ENTRY_COUNT * GPT_ENTRY_SIZE)
    entries[0:16] = bytes.fromhex("a2a0d0ebe5b9334487c068b6b72699c7")
    entries[16:32] = bytes.fromhex("10810810810810810810810810810810")
    struct.pack_into("<QQQ", entries, 32, PARTITION_LBA,
                     PARTITION_LBA + PARTITION_SECTORS - 1, 0)
    partition_name = "EWOK108 FAT32".encode("utf-16le")
    entries[56:56 + len(partition_name)] = partition_name
    first_usable = PARTITION_LBA
    last_usable = DISK_SECTORS - GPT_ENTRY_SECTORS - 2
    backup_entries_lba = DISK_SECTORS - GPT_ENTRY_SECTORS - 1
    put_sector(image, 1, gpt_header(1, DISK_SECTORS - 1, 2, entries,
                                    first_usable, last_usable))
    put_sector(image, DISK_SECTORS - 1,
               gpt_header(DISK_SECTORS - 1, 1, backup_entries_lba, entries,
                          first_usable, last_usable))
    image[2 * SECTOR:2 * SECTOR + len(entries)] = entries
    image[backup_entries_lba * SECTOR:backup_entries_lba * SECTOR + len(entries)] = entries

    bpb = bytearray(SECTOR)
    bpb[:3] = b"\xeb\x58\x90"
    bpb[3:11] = b"EWOK108 "
    struct.pack_into("<H", bpb, 11, SECTOR)
    bpb[13] = 1
    struct.pack_into("<H", bpb, 14, RESERVED_SECTORS)
    bpb[16] = FAT_COUNT
    struct.pack_into("<HH", bpb, 17, 0, 0)
    bpb[21] = 0xF8
    struct.pack_into("<HHH", bpb, 22, 0, 32, 16)
    struct.pack_into("<II", bpb, 28, PARTITION_LBA, PARTITION_SECTORS)
    struct.pack_into("<I", bpb, 36, FAT_SECTORS)
    struct.pack_into("<HHI", bpb, 40, 0, 0, ROOT_CLUSTER)
    struct.pack_into("<HH", bpb, 48, 1, 6)
    bpb[64] = 0x80
    bpb[66] = 0x29
    struct.pack_into("<I", bpb, 67, 0x108FA732)
    bpb[71:82] = b"EWOK108    "
    bpb[82:90] = b"FAT32   "
    bpb[510:512] = b"\x55\xaa"
    put_sector(image, PARTITION_LBA, bpb)
    put_sector(image, PARTITION_LBA + 6, bpb)

    fsinfo = bytearray(SECTOR)
    struct.pack_into("<I", fsinfo, 0, 0x41615252)
    struct.pack_into("<I", fsinfo, 484, 0x61417272)
    struct.pack_into("<II", fsinfo, 488, 0xFFFFFFFF, 0xFFFFFFFF)
    struct.pack_into("<I", fsinfo, 508, 0xAA550000)
    put_sector(image, PARTITION_LBA + 1, fsinfo)
    put_sector(image, PARTITION_LBA + 7, fsinfo)

    fat = bytearray(FAT_SECTORS * SECTOR)
    struct.pack_into("<IIII", fat, 0, 0x0FFFFFF8, 0xFFFFFFFF,
                     0x0FFFFFFF, 0x0FFFFFFF)
    for copy in range(FAT_COUNT):
        start = (PARTITION_LBA + RESERVED_SECTORS + copy * FAT_SECTORS) * SECTOR
        image[start:start + len(fat)] = fat

    root = bytearray(SECTOR)
    root[:11] = b"ANCHOR  TXT"
    root[11] = 0x20
    struct.pack_into("<H", root, 14, 0x5A00)
    struct.pack_into("<H", root, 16, 0x5A21)
    struct.pack_into("<H", root, 18, 0x5A21)
    struct.pack_into("<H", root, 20, 0)
    struct.pack_into("<H", root, 22, 0x5A00)
    struct.pack_into("<H", root, 24, 0x5A21)
    struct.pack_into("<H", root, 26, ANCHOR_CLUSTER)
    struct.pack_into("<I", root, 28, len(ANCHOR_PAYLOAD))
    put_sector(image, PARTITION_LBA + DATA_START, root)
    anchor = bytearray(SECTOR)
    anchor[:len(ANCHOR_PAYLOAD)] = ANCHOR_PAYLOAD
    put_sector(image, PARTITION_LBA + DATA_START + 1, anchor)
    return image


def read_partition(image):
    if len(image) != DISK_SECTORS * SECTOR:
        raise ValueError("image size")
    return memoryview(image)[PARTITION_LBA * SECTOR:
                             (PARTITION_LBA + PARTITION_SECTORS) * SECTOR]


def parse_bpb(image):
    boot = sector(image, PARTITION_LBA)
    geometry = {
        "bytes_per_sector": struct.unpack_from("<H", boot, 11)[0],
        "sectors_per_cluster": boot[13],
        "reserved": struct.unpack_from("<H", boot, 14)[0],
        "fats": boot[16],
        "total": struct.unpack_from("<I", boot, 32)[0],
        "fat_size": struct.unpack_from("<I", boot, 36)[0],
        "root": struct.unpack_from("<I", boot, 44)[0],
    }
    expected = {"bytes_per_sector": SECTOR, "sectors_per_cluster": 1,
                "reserved": RESERVED_SECTORS, "fats": FAT_COUNT,
                "total": PARTITION_SECTORS, "fat_size": FAT_SECTORS,
                "root": ROOT_CLUSTER}
    if boot[510:512] != b"\x55\xaa" or geometry != expected:
        raise ValueError("fat_bpb")
    return geometry


def primary_fat(image):
    start = (PARTITION_LBA + RESERVED_SECTORS) * SECTOR
    return image[start:start + FAT_SECTORS * SECTOR]


def fat_entry(image, cluster):
    return struct.unpack_from("<I", primary_fat(image), cluster * 4)[0] & 0x0FFFFFFF


def cluster_bytes(image, cluster):
    lba = PARTITION_LBA + DATA_START + cluster - 2
    return sector(image, lba)


def anchor_bytes(image):
    parse_bpb(image)
    root = cluster_bytes(image, ROOT_CLUSTER)
    for offset in range(0, SECTOR, 32):
        entry = root[offset:offset + 32]
        if entry[0] == 0:
            break
        if entry[:11] == b"ANCHOR  TXT" and entry[11] != 0x0F:
            cluster = struct.unpack_from("<H", entry, 20)[0] << 16
            cluster |= struct.unpack_from("<H", entry, 26)[0]
            size = struct.unpack_from("<I", entry, 28)[0]
            if cluster != ANCHOR_CLUSTER or size > SECTOR:
                raise ValueError("anchor_directory")
            data = cluster_bytes(image, cluster)[:size]
            if len(data) != size:
                raise ValueError("anchor_directory")
            return data
    raise ValueError("anchor_directory")


def audit_gpt(image):
    errors = []
    entries = image[2 * SECTOR:2 * SECTOR + GPT_ENTRY_COUNT * GPT_ENTRY_SIZE]
    for name, lba in (("header_crc", 1), ("backup_header_crc", DISK_SECTORS - 1)):
        header = sector(image, lba)
        if header[:8] != b"EFI PART":
            errors.append("backup_signature" if lba != 1 else "header_signature")
            continue
        expected = struct.unpack_from("<I", header, 16)[0]
        actual = crc32(header[:16] + b"\0\0\0\0" + header[20:92])
        if expected != actual:
            errors.append(name)
    header = sector(image, 1)
    if header[:8] == b"EFI PART":
        if struct.unpack_from("<I", header, 88)[0] != crc32(entries):
            errors.append("entries_crc")
        if struct.unpack_from("<I", header, 84)[0] != GPT_ENTRY_SIZE:
            errors.append("entry_size")
    backup_entries_lba = DISK_SECTORS - GPT_ENTRY_SECTORS - 1
    backup_entries = image[backup_entries_lba * SECTOR:
                           backup_entries_lba * SECTOR + GPT_ENTRY_COUNT * GPT_ENTRY_SIZE]
    if entries != backup_entries:
        errors.append("entries_mirror")
    backup_header = sector(image, DISK_SECTORS - 1)
    if backup_header[:8] == b"EFI PART" and \
            struct.unpack_from("<I", backup_header, 88)[0] != crc32(backup_entries):
        errors.append("backup_entries_crc")
    return errors


def audit(path):
    image = Path(path).read_bytes()
    errors = []
    if len(image) != DISK_SECTORS * SECTOR:
        return ["image_size"]
    mbr = sector(image, 0)
    if mbr[510:512] != b"\x55\xaa":
        errors.append("mbr_signature")
    partition_type = mbr[446 + 4]
    if partition_type == 0xEE:
        errors.extend(audit_gpt(image))
    elif partition_type == 0x0C:
        first, count = struct.unpack_from("<II", mbr, 446 + 8)
        if first != PARTITION_LBA or count != PARTITION_SECTORS:
            errors.append("mbr_partition")
    else:
        errors.append("partition_type")
    try:
        parse_bpb(image)
    except ValueError as exc:
        errors.append(str(exc))
    else:
        first = primary_fat(image)
        second_start = (PARTITION_LBA + RESERVED_SECTORS + FAT_SECTORS) * SECTOR
        second = image[second_start:second_start + FAT_SECTORS * SECTOR]
        if first != second:
            errors.append("fat_mirror")
        try:
            if hashlib.sha256(anchor_bytes(image)).hexdigest() != ANCHOR_SHA256:
                errors.append("anchor_data")
        except ValueError as exc:
            errors.append(str(exc))
    return errors


def make_mbr_image():
    image = make_image()
    image[SECTOR:(GPT_ENTRY_SECTORS + 2) * SECTOR] = bytes((GPT_ENTRY_SECTORS + 1) * SECTOR)
    backup_entries_lba = DISK_SECTORS - GPT_ENTRY_SECTORS - 1
    image[backup_entries_lba * SECTOR:] = bytes((GPT_ENTRY_SECTORS + 1) * SECTOR)
    mbr = bytearray(SECTOR)
    mbr[446 + 4] = 0x0C
    struct.pack_into("<II", mbr, 446 + 8, PARTITION_LBA, PARTITION_SECTORS)
    mbr[510:512] = b"\x55\xaa"
    put_sector(image, 0, mbr)
    return image


DAMAGE_OFFSETS = {
    "gpt-header-crc": SECTOR + 16,
    "gpt-entries-crc": 2 * SECTOR + 56,
    "gpt-backup-header": (DISK_SECTORS - 1) * SECTOR,
    "fat-mirror": (PARTITION_LBA + RESERVED_SECTORS + FAT_SECTORS) * SECTOR + 12,
    "directory": (PARTITION_LBA + DATA_START) * SECTOR,
    "data": (PARTITION_LBA + DATA_START + 1) * SECTOR,
    "bpb": PARTITION_LBA * SECTOR + 510,
}


def corrupt(valid, kind):
    image = bytearray(Path(valid).read_bytes())
    if kind not in DAMAGE_OFFSETS:
        raise ValueError(f"unknown corruption: {kind}")
    image[DAMAGE_OFFSETS[kind]] ^= 1
    return image


def make_fixtures(output):
    output.mkdir(parents=True)
    valid = output / "valid.img"
    valid.write_bytes(make_image())
    valid_mbr = output / "valid-mbr.img"
    valid_mbr.write_bytes(make_mbr_image())
    kinds = ("gpt-header-crc", "gpt-entries-crc", "gpt-backup-header",
             "fat-mirror", "directory", "data", "bpb")
    images = {"valid": {"file": valid.name, "sha256": sha256(valid), "errors": [], "layout": "gpt"},
              "valid-mbr": {"file": valid_mbr.name, "sha256": sha256(valid_mbr), "errors": [], "layout": "mbr"}}
    for kind in kinds:
        path = output / f"{kind}.img"
        path.write_bytes(corrupt(valid, kind))
        images[kind] = {"file": path.name, "sha256": sha256(path),
                        "errors": audit(path), "damage_offset": DAMAGE_OFFSETS[kind]}
        print(f"FAT32_108_CORRUPTION kind={kind} offset={DAMAGE_OFFSETS[kind]} "
              f"sha256={images[kind]['sha256']} errors={','.join(images[kind]['errors'])}")
    manifest = {
        "format": 1,
        "sector_size": SECTOR,
        "disk_sectors": DISK_SECTORS,
        "partition_lba": PARTITION_LBA,
        "partition_sectors": PARTITION_SECTORS,
        "fat_sectors": FAT_SECTORS,
        "fat_count": FAT_COUNT,
        "anchor_sha256": ANCHOR_SHA256,
        "anchor_bytes": len(ANCHOR_PAYLOAD),
        "images": images,
    }
    (output / "fixture-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    expected = {
        "gpt-header-crc": ["header_crc"],
        "gpt-entries-crc": ["entries_crc", "entries_mirror"],
        "gpt-backup-header": ["backup_signature"],
        "fat-mirror": ["fat_mirror"],
        "directory": ["anchor_directory"],
        "data": ["anchor_data"],
        "bpb": ["fat_bpb"],
    }
    if audit(valid) or audit(valid_mbr):
        raise ValueError(f"valid image rejected: gpt={audit(valid)} mbr={audit(valid_mbr)}")
    for kind, wanted in expected.items():
        if images[kind]["errors"] != wanted:
            raise ValueError(f"{kind}: expected {wanted}, got {images[kind]['errors']}")
    print(f"FAT32_108_FIXTURES_PASS cases={len(images)} valid_sha256={images['valid']['sha256']} "
          f"valid_mbr_sha256={images['valid-mbr']['sha256']} anchor_sha256={ANCHOR_SHA256}")


def verify_fixtures(directory):
    directory = Path(directory)
    manifest = json.loads((directory / "fixture-manifest.json").read_text())
    if manifest["anchor_sha256"] != ANCHOR_SHA256:
        raise ValueError("anchor reference changed")
    for name, record in manifest["images"].items():
        path = directory / record["file"]
        if sha256(path) != record["sha256"]:
            raise ValueError(f"{name}: image SHA mismatch")
        actual = audit(path)
        if actual != record["errors"]:
            raise ValueError(f"{name}: expected {record['errors']}, got {actual}")
        if name in DAMAGE_OFFSETS and record.get("damage_offset") != DAMAGE_OFFSETS[name]:
            raise ValueError(f"{name}: damage offset changed")
        if name == "valid" and record.get("layout") != "gpt":
            raise ValueError("valid GPT layout changed")
        if name == "valid-mbr" and record.get("layout") != "mbr":
            raise ValueError("valid MBR layout changed")
    print(f"FAT32_108_FIXTURE_VERIFY_PASS cases={len(manifest['images'])}")


def main():
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest="command", required=True)
    create = sub.add_parser("fixtures")
    create.add_argument("output", type=Path)
    verify = sub.add_parser("verify")
    verify.add_argument("directory", type=Path)
    check = sub.add_parser("check-image")
    check.add_argument("image", type=Path)
    extract = sub.add_parser("extract-anchor")
    extract.add_argument("image", type=Path)
    extract.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.command == "fixtures":
        make_fixtures(args.output)
    elif args.command == "verify":
        verify_fixtures(args.directory)
    elif args.command == "check-image":
        errors = audit(args.image)
        if errors:
            raise ValueError(f"image audit failed: {errors}")
        print(f"FAT32_108_IMAGE_AUDIT_PASS sha256={sha256(args.image)} "
              f"anchor_sha256={ANCHOR_SHA256}")
    else:
        payload = anchor_bytes(args.image.read_bytes())
        args.output.write_bytes(payload)
        print(f"FAT32_108_ANCHOR_EXTRACT_PASS bytes={len(payload)} "
              f"sha256={hashlib.sha256(payload).hexdigest()}")


if __name__ == "__main__":
    main()
