#!/usr/bin/env python3
"""Build and audit the PuddingWatchdog ARM64/iOS 17 kernel archive."""
import hashlib
import json
from pathlib import Path
import subprocess
import struct

SELECTOR_ABI = [
    {"selector": 0, "scalar_input_count": 0, "structure_input_size": 0,
     "scalar_output_count": 1, "structure_output_size": 0},
    {"selector": 1, "scalar_input_count": 0, "structure_input_size": 0,
     "scalar_output_count": 0, "structure_output_size": 0},
    {"selector": 2, "scalar_input_count": 0, "structure_input_size": 2048,
     "scalar_output_count": 0, "structure_output_size": 0},
    {"selector": 3, "scalar_input_count": 0, "structure_input_size": 0,
     "scalar_output_count": 0, "structure_output_size": 0},
    {"selector": 4, "scalar_input_count": 0, "structure_input_size": 0,
     "scalar_output_count": 0, "structure_output_size": 0},
    {"selector": 5, "scalar_input_count": 0, "structure_input_size": 0,
     "scalar_output_count": 1, "structure_output_size": 0},
    {"selector": 6, "scalar_input_count": 0, "structure_input_size": 0,
     "scalar_output_count": 0, "structure_output_size": 0},
    {"selector": 7, "scalar_input_count": 1, "structure_input_size": 0,
     "scalar_output_count": 0, "structure_output_size": 0},
    {"selector": 8, "scalar_input_count": 0, "structure_input_size": 0,
     "scalar_output_count": 0, "structure_output_size": 0},
    {"selector": 9, "scalar_input_count": 0, "structure_input_size": 0,
     "scalar_output_count": 0, "structure_output_size": 2},
]

# UniXNU runs archive recipes from the assembled tree. Its board kit
# symlink points at the selected device repository's package directory.
tree = Path.cwd().resolve()
kit = tree / "kits" / "pudding"
if not (tree / "scripts" / "build-xnu-4k-baseline.sh").is_file() or not kit.is_symlink():
    raise SystemExit("Run this recipe from the assembled pudding UniXNU tree")
source = kit.resolve(strict=True).parent / "drivers" / "PuddingWatchdog.cpp"
if not source.is_file():
    raise SystemExit(f"PuddingWatchdog source is missing: {source}")
record_path = tree / "build" / "xnu" / "ios-obj" / "DEVELOPMENT_ARM64_BCM2837" / "iokit" / "DEVELOPMENT" / "IOPlatformExpert.cpo.json"
out = tree / "build" / "pudding-watchdog"
record = json.loads(record_path.read_text(encoding="utf-8").strip().rstrip(","))
args = record["arguments"]
command = []
i = 0
while i < len(args):
    arg = args[i]
    if arg == record["file"]:
        command.append(str(source))
    elif arg == "-o":
        command.extend(("-o", str(out / "PuddingWatchdog.o")))
        i += 1
    elif arg in ("-MF", "-MJ", "-MT", "-MQ"):
        i += 1
    elif arg in ("-MD", "-MMD", "-MP"):
        pass
    elif arg == "-Xclang" and i + 1 < len(args) and args[i + 1].startswith("-W"):
        i += 1
    elif not arg.startswith("-W"):
        command.append(arg)
    i += 1
command += ["-Wall", "-Wextra", "-Werror", "-Wno-missing-designated-field-initializers",
            "-Wno-unused-parameter",
            "-Wno-c99-designator", "-Wno-reorder-init-list",
            "-Wno-deprecated-enum-enum-conversion", "-Wno-unnecessary-virtual-specifier",
            "-I", str(tree / ".cache" / "xnu-work" / "osfmk")]
out.mkdir(parents=True, exist_ok=True)
(out / "compile-command.json").write_text(json.dumps(command, indent=2) + "\n", encoding="utf-8")
result = subprocess.run(command, cwd=record["directory"], stdout=subprocess.PIPE,
                        stderr=subprocess.STDOUT, text=True)
(out / "compile.log").write_text(result.stdout, encoding="utf-8")
if result.returncode:
    raise SystemExit(result.stdout[-4000:])
obj = out / "PuddingWatchdog.o"
data = obj.read_bytes()
magic, cpu, subtype, kind, ncmds, _ = struct.unpack_from("<6I", data)
if (magic, cpu, subtype, kind) != (0xfeedfacf, 0x100000c, 0, 1):
    raise SystemExit("Unexpected PuddingWatchdog object architecture")
offset = 32
deployment = None
for _ in range(ncmds):
    cmd, size = struct.unpack_from("<II", data, offset)
    if cmd == 0x32:
        deployment = struct.unpack_from("<II", data, offset + 8)
    offset += size
if deployment != (2, 0x110000):
    raise SystemExit(f"Unexpected deployment target: {deployment}")
archive = out / "libPuddingWatchdog.a"
archive.unlink(missing_ok=True)
subprocess.run(["xcrun", "ar", "rcs", str(archive), str(obj)], check=True)
symbols = subprocess.check_output(["llvm-nm-18", "--defined-only", str(obj)], text=True)
for name in ("PuddingWatchdog", "PuddingWatchdogUserClient"):
    if name not in symbols:
        raise SystemExit(f"Compiled object is missing class symbols: {name}")
report = {"source_sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
          "object_sha256": hashlib.sha256(data).hexdigest(),
          "archive_sha256": hashlib.sha256(archive.read_bytes()).hexdigest(),
          "architecture": "arm64-apple-ios17.0", "deployment_target": "17.0",
          "service_class": "PuddingWatchdog", "user_client_class": "PuddingWatchdogUserClient",
          "selector_abi": SELECTOR_ABI,
          "selector_behavior": "Known selectors require exact shapes, zero outputs, and return success; unknown selectors are unsupported",
          "monitoring_mode": "disabled (selector 0 scalar output is zero)",
          "IOPMUPrimary": {"type": "OSNumber", "value": 1, "bits": 32},
          "hardware_watchdog": False, "hardware_pmu": False,
          "caller_authorization": "Current task must be administrator and hold com.apple.private.iowatchdog.user-access; Sandbox remains enforced",
          "pmu_stage": "An authorized IOPMUBootStage OSNumber write updates the IORegistry in RAM",
          "hardware_tested": False}
(out / "build-report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
print("PASS: PuddingWatchdog ARM64/iOS 17 -Werror object and archive audit")
