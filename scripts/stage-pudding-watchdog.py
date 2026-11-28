#!/usr/bin/env python3
"""Stage the board watchdog compatibility source into the selected XNU tree."""
from pathlib import Path
import shutil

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
