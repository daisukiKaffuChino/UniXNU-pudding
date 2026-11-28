#!/usr/bin/env python3
"""Check or explicitly install restricted tzramfs registration into XNU work.

Default behavior is read-only. Use --write only with a disposable or otherwise
intentionally selected XNU work tree; this tool does not activate mounting.
"""
import argparse
import hashlib
import sys
from pathlib import Path

SCRIPT_DIR = Path(__file__).resolve().parent
REPO_DIR = SCRIPT_DIR.parent
SOURCE = SCRIPT_DIR / "vendor" / "tzramfs" / "tzramfs.c"
EXPECTED_SHA256 = "8354a6fde491cb7779928f7024700a1e21d44a83feb5af18610df11db5266bc8"
DEFAULT_XNU_WORK = (REPO_DIR.parent / "UniXNU" / "out" / "pudding" /
                    "ipados-17.7.11-21H461" / "pudding" / "tree" / ".cache" / "xnu-work")

EXTERN = "extern  struct vfsops tzramfs_vfsops;\n"
TYPE = "\tFT_PUDDING_TZRAM = 0x70747a72\n"
ENTRY = '''\t{
\t\t.vfc_vfsops = &tzramfs_vfsops,
\t\t.vfc_name = "pudding_tzram",
\t\t.vfc_typenum = FT_PUDDING_TZRAM,
\t\t.vfc_refcount = 0,
\t\t.vfc_flags = MNT_LOCAL,
\t\t.vfc_mountroot = NULL,
\t\t.vfc_next = NULL,
\t\t.vfc_reserved1 = 0,
\t\t.vfc_reserved2 = 0,
\t\t.vfc_vfsflags = VFC_VFSGENERICARGS | VFC_VFS64BITREADY,
\t\t.vfc_descptr = NULL,
\t\t.vfc_descsize = 0,
\t\t.vfc_sysctl = NULL
\t},
'''
OPV_EXTERN = "extern const struct vnodeopv_desc tzramfs_vnodeop_opv_desc;\n"
OPV_REF = "\t&tzramfs_vnodeop_opv_desc,\n"
FILE_LINE = "bsd/miscfs/tzramfs/tzramfs.c\tstandard\n"

class Refusal(Exception):
    pass

def transform_vfs(text):
    # Reverse only exact, correctly located additions, then reapply the plan.
    edits = [
        ("extern  struct vfsops apfs_vfsops;\n", "extern  struct vfsops apfs_vfsops;\n" + EXTERN),
        ("\tFT_APFS    = 0x61706673\n", "\tFT_APFS    = 0x61706673,\n" + TYPE),
        ("static struct vfstable vfstbllist[] = {\n", "static struct vfstable vfstbllist[] = {\n" + ENTRY),
        ("extern const struct vnodeopv_desc apfs_vnodeop_opv_desc;\n", "extern const struct vnodeopv_desc apfs_vnodeop_opv_desc;\n" + OPV_EXTERN),
        ("\t&apfs_vnodeop_opv_desc,\n", "\t&apfs_vnodeop_opv_desc,\n" + OPV_REF),
    ]
    present = [text.count(new) for _, new in edits]
    installed = all(n == 1 for n in present)
    if any(present) and not installed:
        raise Refusal("partial or duplicate registration")
    base = text
    if installed:
        for old, new in edits:
            base = base.replace(new, old, 1)
    if any(t in base.lower() for t in ("tzramfs", "pudding_tzram")):
        raise Refusal("conflicting, duplicate, or altered registration")
    # Conservative collision check also accepts decimal spelling of the number.
    import re
    for literal in re.findall(r'\b(?:0[xX][0-9a-fA-F]+|[0-9]+)\b', base):
        if int(literal, 16 if literal.lower().startswith('0x') else 10) == 0x70747a72:
            raise Refusal("filesystem type number collision: 0x70747a72")
    result = base
    for old, new in edits:
        if result.count(old) != 1:
            raise Refusal("missing or ambiguous registration anchor")
        # All insertion points must be unconditional.
        depth = 0
        for line in result[:result.index(old)].splitlines():
            if re.match(r'\s*#\s*(if|ifdef|ifndef)\b', line):
                depth += 1
            elif re.match(r'\s*#\s*endif\b', line):
                depth -= 1
        if depth != 0:
            raise Refusal("conditional registration anchor")
        result = result.replace(old, new, 1)
    if installed and result != text:
        raise Refusal("noncanonical installed registration")
    return result

def transform_files(text):
    anchor = "bsd/miscfs/routefs/routefs_ops.c\toptional routefs\n"
    new = anchor + FILE_LINE
    base = text
    if text.count(new) == 1:
        base = text.replace(new, anchor, 1)
    if "tzramfs" in base.lower() or "pudding_tzram" in base.lower():
        raise Refusal("partial, duplicate, or conflicting compile source")
    if base.count(anchor) != 1:
        raise Refusal("missing or ambiguous compile source anchor")
    return base.replace(anchor, new, 1)

def validate_and_plan(xnu):
    if not SOURCE.is_file():
        raise Refusal(f"candidate source missing: {SOURCE}")
    source_bytes = SOURCE.read_bytes()
    digest = hashlib.sha256(source_bytes).hexdigest()
    if digest != EXPECTED_SHA256:
        raise Refusal(f"candidate source SHA-256 mismatch: {digest}")
    vfs = xnu / "bsd/vfs/vfs_conf.c"
    files = xnu / "bsd/conf/files"
    if not vfs.is_file() or not files.is_file():
        raise Refusal("required generated inputs missing: bsd/vfs/vfs_conf.c and/or bsd/conf/files")
    old_vfs_bytes = vfs.read_bytes()
    old_files_bytes = files.read_bytes()
    old_vfs = old_vfs_bytes.decode('utf-8')
    old_files = old_files_bytes.decode('utf-8')
    new_vfs = transform_vfs(old_vfs)
    new_files = transform_files(old_files)
    destination = xnu / "bsd/miscfs/tzramfs/tzramfs.c"
    old_source = destination.read_bytes() if destination.exists() else None
    if old_source is not None and old_source != source_bytes:
        raise Refusal(f"destination exists with different content: {destination}")
    states = [old_vfs == new_vfs, old_files == new_files, old_source is not None]
    if any(states) and not all(states):
        raise Refusal("partial installation across registration, build list, and source")
    return [(vfs, old_vfs_bytes, new_vfs.encode('utf-8')),
            (files, old_files_bytes, new_files.encode('utf-8')),
            (destination, old_source, source_bytes)]

def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--xnu-work", type=Path, default=DEFAULT_XNU_WORK)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="validate and report only (default)")
    mode.add_argument("--write", action="store_true", help="write validated changes")
    args = parser.parse_args(argv)
    xnu = args.xnu_work.expanduser()
    if not xnu.is_dir():
        print(f"error: XNU work tree not found: {xnu}", file=sys.stderr)
        return 2
    try:
        plan = validate_and_plan(xnu)
    except (OSError, UnicodeError, Refusal) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2
    changes = [(p, old, new) for p, old, new in plan if old != new]
    if args.write:
        for path, old, _ in plan:
            current = path.read_bytes() if path.exists() else None
            if current != old:
                print(f"error: input changed during preflight: {path}", file=sys.stderr)
                return 2
        try:
            for path, old, new in changes:
                path.parent.mkdir(parents=True, exist_ok=True)
                if isinstance(new, bytes):
                    path.write_bytes(new)
                else:
                    path.write_text(new, encoding="utf-8", newline="")
        except OSError as exc:
            print(f"error: write failed (earlier planned files may have been written): {exc}", file=sys.stderr)
            return 2
    action = "would change" if not args.write else "changed"
    for path, _, _ in changes:
        print(f"[{action}] {path}")
    if not changes:
        print("registration already exact; no changes needed")
    print("Note: registration only; no mount or prelaunch activation is installed.")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
