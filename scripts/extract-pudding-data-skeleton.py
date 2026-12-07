#!/usr/bin/env python3
"""Extract a reviewed 21H461 system Data skeleton without staged applications."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess

SYSTEM_IMAGE_SHA256 = "3f99b859c9728379110b66657c7b15285bcb1925ad8b5726542e2cdcf8b1028d"
SYSTEM_VOLUME_UUID = "04769d26-2ca0-4825-b443-e2e5f88300f2"
SYSTEM_VOLUME_PATH = "/private/var"
SOURCE_PREFIX = "private/var"
EXCLUDED_PATH = "private/var/staged_system_apps"
SYNTHETIC_DIRECTORIES = ("keybags", "mobile/tmp")
SYNTHETIC_TIME = datetime(2026, 4, 30, 19, 54, 11, tzinfo=timezone.utc)


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as source:
        while chunk := source.read(1024 * 1024):
            digest.update(chunk)
    return digest.hexdigest()


def regex_literal(value):
    special = frozenset("\\.^$|?*+()[]{}")
    return "".join("\\" + character if character in special else character for character in value)


def mapped_path(value):
    if value == "var":
        return "."
    if value.startswith("var/"):
        return value[4:]
    return None


def validate_relative(value):
    path = PurePosixPath(value)
    if path.is_absolute() or not path.parts or any(part in ("", ".", "..") for part in path.parts):
        raise ValueError(f"invalid inventory path: {value!r}")
    if "\\" in value or "\x00" in value:
        raise ValueError(f"invalid inventory path: {value!r}")
    return path.as_posix()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apfs-tool", type=Path, required=True)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--inventory", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    tool = args.apfs_tool.resolve(strict=True)
    image = args.image.resolve(strict=True)
    inventory_path = args.inventory.resolve(strict=True)
    output = args.output.resolve()
    if output.exists():
        raise SystemExit(f"Refuse to overwrite existing output: {output}")
    if sha256(image) != SYSTEM_IMAGE_SHA256:
        raise SystemExit("Input OS image does not match the pinned 21H461 profile digest")

    inventory = json.loads(inventory_path.read_text(encoding="utf-8"))
    if inventory.get("input_profile_sha256") != SYSTEM_IMAGE_SHA256:
        raise SystemExit("Inventory is not tied to the pinned OS image")
    if inventory.get("input_volume_uuid", "").lower() != SYSTEM_VOLUME_UUID:
        raise SystemExit("Inventory is not tied to the expected 21H461 System volume")
    entries = inventory.get("entries")
    if not isinstance(entries, list) or not entries:
        raise SystemExit("Inventory has no reviewed entries")

    allowed = {}
    for entry in entries:
        source_path = validate_relative(entry.get("path", ""))
        if not source_path.startswith(SOURCE_PREFIX + "/") or source_path == EXCLUDED_PATH or source_path.startswith(EXCLUDED_PATH + "/"):
            raise SystemExit(f"Inventory path is outside the allowed System var tree: {source_path}")
        relative = validate_relative(source_path[len(SOURCE_PREFIX) + 1:])
        kind = entry.get("type")
        if kind not in ("dir", "file", "symlink") or relative in allowed:
            raise SystemExit(f"Unsupported or duplicate inventory entry: {source_path}")
        allowed[relative] = kind
    if not any(kind == "file" for kind in allowed.values()) or not any(kind == "symlink" for kind in allowed.values()):
        raise SystemExit("Inventory does not contain the expected regular-file and symlink samples")

    info = json.loads(subprocess.check_output([str(tool), "info", "-o", "json", str(image)], text=True))
    volumes = [volume for volume in info.get("volumes", []) if volume.get("uuid", "").lower() == SYSTEM_VOLUME_UUID]
    if len(volumes) != 1 or volumes[0].get("role") != "system":
        raise SystemExit("Expected exactly one 21H461 System-role volume")

    output.mkdir(parents=True)
    payload = output / "payload"
    metadata = output / "metadata"
    payload.mkdir()
    metadata.mkdir()
    files = sorted(path for path, kind in allowed.items() if kind in ("file", "symlink"))
    pattern = "^(" + "|".join(regex_literal(path) for path in files) + ")$"
    command = [
        str(tool), "extract", "-v", SYSTEM_VOLUME_UUID, str(image), SYSTEM_VOLUME_PATH,
        "-r", "-C", str(payload), "--pattern", pattern, "--xattrs", "--preserve-meta",
        "--metadata-root", str(metadata), "--verify", "--symlinks", "file",
    ]
    log_path = output / "extract.log"
    with log_path.open("x", encoding="utf-8", newline="\n") as log:
        log.write("COMMAND " + json.dumps(command, ensure_ascii=False) + "\n")
        result = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, text=True)
    if result.returncode:
        raise SystemExit(f"APFS extraction failed ({result.returncode}); see {log_path}")

    source_tree = payload / "var"
    if not source_tree.is_dir() or source_tree.is_symlink():
        raise SystemExit("Extractor did not produce the expected var source directory")
    allowed_directories = {"."} | {path for path, kind in allowed.items() if kind == "dir"}
    allowed_files = {path for path, kind in allowed.items() if kind in ("file", "symlink")}
    for current, directories, filenames in os.walk(source_tree, topdown=False, followlinks=False):
        current_path = Path(current)
        for name in filenames:
            child = current_path / name
            relative = child.relative_to(source_tree).as_posix()
            if relative not in allowed_files:
                if child.is_symlink() or child.is_file():
                    child.unlink()
                else:
                    raise SystemExit(f"Refuse to prune a non-file payload entry: {relative}")
        for name in directories:
            child = current_path / name
            relative = child.relative_to(source_tree).as_posix()
            if relative not in allowed_directories:
                if child.is_symlink() or not child.is_dir():
                    raise SystemExit(f"Refuse to prune a non-directory payload entry: {relative}")
                shutil.rmtree(child)

    for relative in files:
        if not (source_tree / relative).is_file():
            raise SystemExit(f"Expected extracted file is missing: {relative}")
    for relative, kind in allowed.items():
        path = source_tree / relative
        if kind == "dir" and not path.is_dir():
            raise SystemExit(f"Expected extracted directory is missing: {relative}")
        if kind in ("file", "symlink") and not path.is_file():
            raise SystemExit(f"Expected extracted file or materialized symlink is missing: {relative}")

    for relative in SYNTHETIC_DIRECTORIES:
        path = source_tree / relative
        if not path.exists():
            path.mkdir(parents=True, mode=0o755)
            os.chmod(path, 0o755)

    manifest_path = metadata / "manifest.json"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    transformed = []
    seen = set()
    for record in manifest.get("records", []):
        source_name = record.get("original", "")
        relative = mapped_path(source_name)
        if relative is None or (relative != "." and relative not in allowed):
            continue
        materialized = mapped_path(record.get("materialized", ""))
        if materialized is None or materialized != relative:
            raise SystemExit(f"Metadata path does not match its extracted entry: {source_name}")
        if relative in seen:
            raise SystemExit(f"Duplicate metadata path: {relative}")
        expected_kind = "directory" if relative == "." or allowed[relative] == "dir" else allowed[relative]
        expected_kind = {"dir": "directory", "file": "file", "symlink": "symlink"}.get(expected_kind, expected_kind)
        if record.get("kind") != expected_kind or not record.get("sourceAttributesCaptured"):
            raise SystemExit(f"Incomplete or mismatched source metadata: {source_name}")
        if not isinstance(record.get("darwin"), dict) or not all(name in record["darwin"] for name in ("uid", "gid", "mode", "flags", "birth", "modify", "change", "access")):
            raise SystemExit(f"Incomplete inode metadata: {source_name}")
        record["original"] = relative
        record["materialized"] = materialized
        transformed.append(record)
        seen.add(relative)
    if seen != {"."} | set(allowed):
        raise SystemExit("Metadata carrier entries do not exactly match the reviewed tree")

    for relative in SYNTHETIC_DIRECTORIES:
        if relative in seen:
            continue
        stamp = SYNTHETIC_TIME.isoformat().replace("+00:00", "Z")
        transformed.append({
            "original": relative,
            "materialized": relative,
            "kind": "directory",
            "materializedKind": "directory",
            "darwin": {
                "uid": 0,
                "gid": 0,
                "mode": 16877,
                "flags": 0,
                "birth": stamp,
                "modify": stamp,
                "change": stamp,
                "access": stamp,
            },
        })
    manifest["records"] = sorted(transformed, key=lambda record: record["original"])
    manifest_path.write_text(json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")

    report = {
        "source_image_sha256": SYSTEM_IMAGE_SHA256,
        "source_volume_uuid": SYSTEM_VOLUME_UUID,
        "source_volume_role": "system",
        "inventory_sha256": sha256(inventory_path),
        "apfs_tool_sha256": sha256(tool),
        "excluded_subtree": "/private/var/staged_system_apps",
        "source_entries": len(allowed),
        "source_regular_files": sum(kind == "file" for kind in allowed.values()),
        "source_symlinks": sum(kind == "symlink" for kind in allowed.values()),
        "synthetic_empty_directories": list(SYNTHETIC_DIRECTORIES),
        "seed_root": str(source_tree),
        "metadata_root": str(metadata),
        "metadata_records": len(transformed),
        "extracted_tree_sha256": {
            path: sha256(source_tree / path)
            for path, kind in sorted(allowed.items()) if kind in ("file", "symlink")
        },
        "content_verified_by_apfs_tool": "--verify passed for every selected file",
        "apfs_seed_created": False,
        "device_data_or_keybag_used": False,
    }
    report_path = output / "extraction-report.json"
    report_path.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8", newline="\n")
    print(json.dumps(report, indent=2, ensure_ascii=False))


if __name__ == "__main__":
    main()
