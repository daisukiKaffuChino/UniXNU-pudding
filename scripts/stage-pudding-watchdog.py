#!/usr/bin/env python3
"""Stage the board watchdog compatibility source into the selected XNU tree."""
from pathlib import Path
import shutil
import subprocess
import sys

# UniXNU runs archive recipes from the assembled tree. Its board kit
# symlink points at the selected device repository's package directory.
tree = Path.cwd().resolve()
kit = tree / "kits" / "pudding"
if not (tree / "scripts" / "build-xnu-4k-baseline.sh").is_file() or not kit.is_symlink():
    raise SystemExit("Run this recipe from the assembled pudding UniXNU tree")
source = kit.resolve(strict=True).parent / "drivers" / "PuddingWatchdog.cpp"
if not source.is_file():
    raise SystemExit(f"PuddingWatchdog source is missing: {source}")
target = tree / ".cache" / "xnu-work" / "iokit" / "Kernel" / "arm" / "PuddingWatchdog.cpp"
target.parent.mkdir(parents=True, exist_ok=True)
shutil.copyfile(source, target)
print(f"staged {source} -> {target}")

# These BSD sources are also named by XNU's build rules, so they must be
# installed before the bootstrap pass rather than by a later archive recipe.
repo = kit.resolve(strict=True).parent
ufs_stager = repo / "scripts" / "patch-pudding-ufs.py"
xnu_work = tree / ".cache" / "xnu-work"
subprocess.run([sys.executable, str(ufs_stager), "--work", str(xnu_work)], cwd=tree, check=True)

# The UFS/VerifiedRoot path also requires the board's real APFS and owner-crypto
# providers, plus the framebuffer-backed persistent log ring, before bootstrap.
for script, option in (
    ("patch-pudding-apfs.py", "--xnu-work"),
    ("patch-pudding-owner-manifest.py", "--xnu-work"),
    ("patch-pudding-fbcon-log-ring.py", "--xnu-work"),
):
    provider = repo / "scripts" / script
    subprocess.run([sys.executable, str(provider), option, str(xnu_work)], cwd=tree, check=True)
