#!/usr/bin/env python3
"""Build and audit the board-owned offline AppleKeyStore state callbacks (arm64 & arm64e)."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess

tree = Path.cwd().resolve()
if not (tree / "scripts" / "build-xnu-4k-baseline.sh").is_file():
    raise SystemExit("Run this recipe from the assembled pudding UniXNU tree")

device_env = os.environ.get("UNIXNU_DEVICE")
candidates = []
if device_env:
    candidates.append(Path(device_env).resolve() / "drivers" / "PuddingAksCallbacks.cpp")
kit = tree / "kits" / "pudding"
if kit.exists():
    candidates.append(kit.resolve(strict=True).parent / "drivers" / "PuddingAksCallbacks.cpp")
source = next((p for p in candidates if p.is_file()), None)
if source is None:
    raise SystemExit(f"Pudding AKS callback source is missing; checked {candidates}")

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
if (magic, cpu, kind) != (0xfeedfacf, 0x100000c, 1) or (subtype & 0x00ffffff) not in (0, 2):
    raise SystemExit(f"Unexpected Pudding AKS callback object architecture: magic=0x{magic:x} cpu=0x{cpu:x} subtype=0x{subtype:x} kind={kind}")
arch_name = "arm64e" if (subtype & 0x00ffffff) == 2 else "arm64"
offset = 32
deployment = None
for _ in range(ncmds):
    cmd, size = struct.unpack_from("<II", object_bytes, offset)
    if cmd == 0x32:
        deployment = struct.unpack_from("<II", object_bytes, offset + 8)
    offset += size
if deployment is None or deployment[0] != 2:
    raise SystemExit(f"Unexpected deployment platform: {deployment}")

archive = output / "libPuddingAksCallbacks.a"
archive.unlink(missing_ok=True)
subprocess.run(["xcrun", "ar", "rcs", str(archive), str(object_path)], check=True)

nm_cmd = ["llvm-nm-18"] if shutil.which("llvm-nm-18") else ["xcrun", "nm"]
symbols = subprocess.check_output(nm_cmd + ["-g", "-U", str(object_path)] if nm_cmd[0] == "xcrun" else nm_cmd + ["--defined-only", str(object_path)], text=True)
required = ("native_aks_state_enabled", "native_aks_lock_state", "native_aks_device_id",
            "native_keyevents_open_refused", "native_aks_call", "native_aks_opened")
if any(name not in symbols for name in required):
    raise SystemExit(f"Compiled callback object is missing an AppleKeyStoreState callback:\n{symbols}")
undefined = subprocess.check_output(nm_cmd + ["-u", str(object_path)] if nm_cmd[0] == "xcrun" else nm_cmd + ["--undefined-only", str(object_path)], text=True)
if "AppleSEPKeyStore" in undefined or "loadKextWithIdentifier" in undefined:
    raise SystemExit("Offline AppleKeyStore callbacks must not load SEP software")
report = {
    "source_sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
    "object_sha256": hashlib.sha256(object_bytes).hexdigest(),
    "archive_sha256": hashlib.sha256(archive.read_bytes()).hexdigest(),
    "architecture": arch_name,
    "deployment": list(deployment),
    "sep_loader_references": False,
    "enable_policy": ["aks=1|sheng-aks=1", "offline-key-events=1", "offline-keystore!=1"],
    "default_enabled": False,
}
(output / "build-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
print(json.dumps(report, indent=2))
