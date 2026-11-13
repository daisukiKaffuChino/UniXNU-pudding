#!/usr/bin/env python3
"""Install the pudding RAM root block device into the XNU work tree.

The work tree is the one the kernel step keeps at
<tree>/.cache/xnu-work; patches.prepare() only re-clones it when a patch
signature changes, so editing it in place survives incremental builds.

What this does (idempotent):
  * bsd/dev/pudding_rd.c           - the driver, from scripts/pudding_rd.c.txt
  * bsd/conf/files                 - one `standard` line, next to memdev
  * iokit/bsddev/IOKitBSDInit.cpp  - handle rd=puddingrd0 in IOFindBSDRoot()
"""
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
SOURCE = REPO / "scripts" / "pudding_rd.c.txt"

HOOK = """
	//
	//	PUDDING: root on the RAM image the boot shim staged (bsd/dev/pudding_rd.c)
	//
	if (strcmp(rdBootVar, "puddingrd0") == 0) {
		extern int pudding_rd_rootdev(dev_t *dev);
		int rd_error = pudding_rd_rootdev(root);
		if (rd_error) {
			panic("IOFindBSDRoot: pudding RAM root unavailable: %d", rd_error);
		}
		strlcpy(rootName, rdBootVar, rootNameSize);
		*oflags = 0;
		IOLog("BSD root: %s, major %d, minor %d\\n", rootName, major(*root), minor(*root));
		goto iofrootx;
	}

"""

ANCHOR = "//\tNow check if we are trying to root on a memory device"


def find_work_tree():
    candidates = sorted(Path("/mnt/c/Users/Konoh/Documents/unixnu-research/UniXNU/out").rglob("xnu-work"))
    candidates = [c for c in candidates if (c / "bsd" / "dev").is_dir()]
    if not candidates:
        sys.exit("no xnu-work tree found under UniXNU/out")
    # the newest one wins when more than one device/profile is checked out
    return max(candidates, key=lambda p: (p / "bsd" / "dev").stat().st_mtime)


def install_driver(work):
    target = work / "bsd" / "dev" / "pudding_rd.c"
    text = SOURCE.read_text()
    if target.exists() and target.read_text() == text:
        print(f"driver unchanged: {target}")
    else:
        target.write_text(text)
        print(f"driver written: {target} ({len(text)} bytes)")


def install_conf_files(work):
    path = work / "bsd" / "conf" / "files"
    text = path.read_text()
    if "bsd/dev/pudding_rd.c" in text:
        print("conf/files already lists pudding_rd.c")
        return
    match = re.search(r"^bsd/dev/memdev\.c\t\t\tstandard$", text, re.M)
    if not match:
        sys.exit("bsd/conf/files: memdev.c anchor not found")
    insert = match.end()
    text = text[:insert] + "\nbsd/dev/pudding_rd.c\t\t\tstandard" + text[insert:]
    path.write_text(text)
    print("conf/files: pudding_rd.c added")


def install_hook(work):
    path = work / "iokit" / "bsddev" / "IOKitBSDInit.cpp"
    text = path.read_text()
    if "pudding_rd_rootdev" in text:
        print("IOKitBSDInit.cpp already carries the hook")
        return
    if ANCHOR not in text:
        sys.exit("IOKitBSDInit.cpp: memory-device anchor not found")
    text = text.replace(ANCHOR, HOOK.lstrip("\n") + ANCHOR, 1)
    path.write_text(text)
    print("IOKitBSDInit.cpp: rd=puddingrd0 hook added")


if __name__ == "__main__":
    work_tree = find_work_tree()
    print(f"work tree: {work_tree}")
    install_driver(work_tree)
    install_conf_files(work_tree)
    install_hook(work_tree)
