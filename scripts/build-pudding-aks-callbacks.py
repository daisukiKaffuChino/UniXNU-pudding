#!/usr/bin/env python3
"""Build and audit the board-owned offline AppleKeyStore state callbacks."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess

tree = Path.cwd().resolve()
kit = tree / "kits" / "pudding"
if not (tree / "scripts" / "build-xnu-4k-baseline.sh").is_file() or not kit.is_symlink():
    raise SystemExit("Run this recipe from the assembled pudding UniXNU tree")
source = kit.resolve(strict=True).parent / "drivers" / "PuddingAksCallbacks.cpp"
if not source.is_file():
    raise SystemExit(f"Pudding AKS callback source is missing: {source}")
record_path = tree / "build" / "xnu" / "ios-obj" / "DEVELOPMENT_ARM64_BCM2837" / "iokit" / "DEVELOPMENT" / "IOPlatformExpert.cpo.json"
record = json.loads(record_path.read_text(encoding="utf-8").strip().rstrip(","))
output = tree / "build" / "pudding-aks-callbacks"
object_path = output / "PuddingAksCallbacks.o"
arguments = record["arguments"]
command = []
index = 0
while index < len(arguments):
    value = arguments[index]
    if value == record["file"]:
        command.append(str(source))
    elif value == "-o":
        command.extend(("-o", str(object_path)))
        index += 1
    elif value in ("-MF", "-MJ", "-MT", "-MQ"):
        index += 1
    elif value in ("-MD", "-MMD", "-MP"):
        pass
    elif value == "-Xclang" and index + 1 < len(arguments) and arguments[index + 1].startswith("-W"):
        index += 1
    elif not value.startswith("-W"):
        command.append(value)
    index += 1
command += ["-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
            "-Wno-missing-designated-field-initializers", "-Wno-c99-designator",
            "-Wno-reorder-init-list", "-Wno-deprecated-enum-enum-conversion",
            "-Wno-unnecessary-virtual-specifier",
            "-I", str(tree / ".cache" / "xnu-work" / "osfmk")]
output.mkdir(parents=True, exist_ok=True)
(output / "compile-command.json").write_text(json.dumps(command, indent=2) + "\n", encoding="utf-8")
result = subprocess.run(command, cwd=record["directory"], stdout=subprocess.PIPE,
                        stderr=subprocess.STDOUT, text=True)
(output / "compile.log").write_text(result.stdout, encoding="utf-8")
if result.returncode:
    raise SystemExit(result.stdout[-4000:])

object_bytes = object_path.read_bytes()
magic, cpu, subtype, kind, ncmds, _ = struct.unpack_from("<6I", object_bytes)
if (magic, cpu, subtype, kind) != (0xfeedfacf, 0x100000c, 0, 1):
    raise SystemExit("Unexpected Pudding AKS callback object architecture")
offset = 32
deployment = None
for _ in range(ncmds):
    cmd, size = struct.unpack_from("<II", object_bytes, offset)
    if cmd == 0x32:
        deployment = struct.unpack_from("<II", object_bytes, offset + 8)
    offset += size
if deployment != (2, 0x110000):
    raise SystemExit(f"Unexpected deployment target: {deployment}")

archive = output / "libPuddingAksCallbacks.a"
archive.unlink(missing_ok=True)
subprocess.run(["xcrun", "ar", "rcs", str(archive), str(object_path)], check=True)
symbols = subprocess.check_output(["llvm-nm-18", "--defined-only", str(object_path)], text=True)
required = ("native_aks_state_enabled", "native_aks_lock_state", "native_keyevents_open_refused",
            "native_aks_call", "native_aks_opened")
if any(name not in symbols for name in required):
    raise SystemExit("Compiled callback object is missing an AppleKeyStoreState callback")
undefined = subprocess.check_output(["llvm-nm-18", "--undefined-only", str(object_path)], text=True)
if "AppleSEPKeyStore" in undefined or "loadKextWithIdentifier" in undefined:
    raise SystemExit("Offline AppleKeyStore callbacks must not load SEP software")
report = {
    "source_sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
    "object_sha256": hashlib.sha256(object_bytes).hexdigest(),
    "archive_sha256": hashlib.sha256(archive.read_bytes()).hexdigest(),
    "architecture": "arm64-apple-ios17.0",
    "sep_loader_references": False,
    "enable_policy": ["sheng-aks=1", "offline-key-events=1", "offline-keystore!=1"],
    "default_enabled": False,
}
(output / "build-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
print(json.dumps(report, indent=2))
