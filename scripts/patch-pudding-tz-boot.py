#!/usr/bin/env python3
"""Fail-closed host-only boot integration proposal; default --check, never auto-apply."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

HERE = Path(__file__).resolve().parent
VENDOR = HERE / 'vendor/tzramfs'
DEFAULT = HERE.parent.parent / 'UniXNU/out/pudding/ipados-17.7.11-21H461/pudding/tree/.cache/xnu-work'
MANIFEST = VENDOR / 'boot-integration-preimages.json'
INIT = 'bsd/kern/bsd_init.c'
KERN_EXEC = 'bsd/kern/kern_exec.c'
EXEC_ANCHOR = b'#include <kern/boot_progress.h>\n\n'
EXEC_BEGIN = b'/* BEGIN PUDDING_TZ_BOOT EXEC CONFIG */\n'
EXEC_END = b'/* END PUDDING_TZ_BOOT EXEC CONFIG */\n'
APFS = 'bsd/miscfs/apfs/apfs_vfsops.c'
FILES = 'bsd/conf/files'
DEST = 'bsd/miscfs/tzramfs/pudding_tz_boot.c'
REG_LINE = b'bsd/miscfs/tzramfs/tzramfs.c\tstandard\n'
BOOT_LINE = b'bsd/miscfs/tzramfs/pudding_tz_boot.c\tstandard\n'
BOOTSTRAP = b'\tbsd_init_kprintf("calling bsd_utaskbootstrap\\n");\n\tbsd_utaskbootstrap();\n\n'
CRYPTEX = b'\t{\n\t\t/* PUDDING: bring up the SystemOS cryptex so dyld finds its cache. */\n\t\textern int pudding_ufs_mount_cryptex(void);\n\t\t(void)pudding_ufs_mount_cryptex();\n\t}\n'
CHECKED = b'''\t{
\t\t/* PUDDING_TZ_BOOT: finish synchronous SystemOS mount before init task. */
\t\textern int pudding_ufs_mount_cryptex(void);
\t\tint cryptex_error = pudding_ufs_mount_cryptex();
\t\tif (cryptex_error != 0) {
\t\t\tpanic("pudding SystemOS preparation failed: %d", cryptex_error);
\t\t}
\t}

''' + BOOTSTRAP.rstrip(b'\n') + b'\n'
DISABLED = tuple('XNU_OWNER_' + suffix for suffix in (
    'CACHE_MOUNT', 'CACHE_STARTUP', 'BOOT_MANIFEST', 'DATA_MOUNT',
    'CRYPTEX_FILES', 'UNION_SYSTEMOS'))
CONFIG_GUARD = ''.join(
    '#if defined({0}) && {0} != 0\n#error PUDDING_TZ_BOOT requires {0} disabled\n#endif\n'.format(name)
    for name in DISABLED).encode('ascii')
EXEC_CONFIG_GUARD = EXEC_BEGIN + ''.join(
    '#if !defined({0}) || {0} != 0\n#error PUDDING_TZ_BOOT requires {0} explicitly disabled\n#endif\n'.format(name)
    for name in DISABLED).encode('ascii') + EXEC_END
EXEC = b'\tload_init_program(p);\n'
GATE = b'''\t{
\t\t/* PUDDING_TZ_BOOT: error, including postmount error, forbids pid1 exec. */
''' + CONFIG_GUARD + b'''
\t\textern int pudding_tz_boot_prepare(void);
\t\tint timezone_error = pudding_tz_boot_prepare();
\t\tif (timezone_error != 0) {
\t\t\tpanic("pudding timezone preparation failed: %d", timezone_error);
\t\t}
\t}
''' + EXEC
APFS_ANCHOR = b'\tuuid_unparse_lower(va.f_uuid, uuid);\n\treturn 1;\n}\n\nint\npudding_owner_publish_mounted_boot_manifest('
APFS_BEGIN = b'/* BEGIN PUDDING_TZ_BOOT APFS IDENTITY */\n'
APFS_END = b'/* END PUDDING_TZ_BOOT APFS IDENTITY */\n'
FILES_ANCHOR = b'bsd/miscfs/routefs/routefs_ops.c\toptional routefs\n'

class Refusal(Exception): pass

def sha(data): return hashlib.sha256(data).hexdigest()

def replace_once(data, old, new):
    if data.count(old) != 1: raise Refusal('missing or ambiguous exact source anchor')
    return data.replace(old, new, 1)

def config_check(recipe):
    args = json.JSONDecoder().raw_decode(recipe.read_text())[0]['arguments']
    definitions = {name: [] for name in DISABLED}
    for i, arg in enumerate(args):
        value = args[i+1] if arg == '-D' and i+1 < len(args) else arg[2:] if arg.startswith('-D') else ''
        name = value.split('=')[0]
        if name in definitions: definitions[name].append(value)
        undef = args[i+1] if arg == '-U' and i+1 < len(args) else arg[2:] if arg.startswith('-U') else ''
        if undef in definitions:
            raise Refusal('conflicting undefinition: '+undef)
    for name, values in definitions.items():
        if values != [name+'=0']:
            raise Refusal('recorded kern_exec recipe must define '+name+'=0 exactly once')

def plan(xnu, recipe, manifest_path=MANIFEST):
    config_check(recipe)
    manifest = json.loads(manifest_path.read_text())
    sources = {}
    for name, digest in manifest['sources'].items():
        path = VENDOR / name
        if path.is_symlink(): raise Refusal('symlink candidate source')
        data = path.read_bytes()
        if sha(data) != digest: raise Refusal('candidate hash mismatch: '+name)
        sources[name] = data
    addition = APFS_BEGIN + sources['pudding_tz_apfs_identity.inc'] + APFS_END
    apfs_new = APFS_ANCHOR.replace(b'\nint\n', b'\n'+addition+b'\nint\n', 1)
    targets = [INIT, APFS, FILES, KERN_EXEC, DEST]
    for target in targets:
        path = xnu / target
        # Refuse both leaf and ancestor symlinks before any read/write.
        for ancestor in [path, *path.parents]:
            if ancestor.is_symlink(): raise Refusal('symlink target/ancestor: '+str(ancestor))
            if ancestor == xnu: break
    original = {key:(xnu/key).read_bytes() for key in targets[:-1]}
    old_dest = (xnu/DEST).read_bytes() if (xnu/DEST).exists() else None
    installed = [b'PUDDING_TZ_BOOT' in original[INIT], APFS_BEGIN in original[APFS], BOOT_LINE in original[FILES], EXEC_BEGIN in original[KERN_EXEC], old_dest is not None]
    if any(installed) and not all(installed): raise Refusal('partial installation across boot/APFS/build/source')
    base = dict(original)
    if all(installed):
        base[INIT] = replace_once(base[INIT], GATE, EXEC)
        base[INIT] = replace_once(base[INIT], CHECKED, CRYPTEX)
        anchor = b'\tpal_kernel_announce();\n'
        base[INIT] = replace_once(base[INIT], anchor, BOOTSTRAP+anchor)
        base[APFS] = replace_once(base[APFS], apfs_new, APFS_ANCHOR)
        base[FILES] = replace_once(base[FILES], BOOT_LINE, b'')
        base[KERN_EXEC] = replace_once(base[KERN_EXEC], EXEC_ANCHOR+EXEC_CONFIG_GUARD, EXEC_ANCHOR)
        if old_dest != sources['pudding_tz_boot.c']: raise Refusal('altered installed helper')
    # Allow only the separate registration installer's exact build-list line.
    if base[FILES].count(REG_LINE) > 1: raise Refusal('duplicate registration source')
    if REG_LINE in base[FILES] and base[FILES].count(FILES_ANCHOR+REG_LINE) != 1:
        raise Refusal('misplaced separate registration source')
    normalized_files = base[FILES].replace(REG_LINE, b'')
    for key in targets[:-1]:
        data = normalized_files if key == FILES else base[key]
        if sha(data) != manifest['preimages'][key]: raise Refusal('exact preimage hash mismatch: '+key)
    result = dict(base)
    result[INIT] = replace_once(result[INIT], BOOTSTRAP, b'')
    result[INIT] = replace_once(result[INIT], CRYPTEX, CHECKED)
    result[INIT] = replace_once(result[INIT], EXEC, GATE)
    result[APFS] = replace_once(result[APFS], APFS_ANCHOR, apfs_new)
    result[FILES] = replace_once(result[FILES], FILES_ANCHOR, FILES_ANCHOR+BOOT_LINE)
    result[KERN_EXEC] = replace_once(result[KERN_EXEC], EXEC_ANCHOR, EXEC_ANCHOR+EXEC_CONFIG_GUARD)
    result[DEST] = sources['pudding_tz_boot.c']
    original[DEST] = old_dest
    if all(installed) and any(original[k] != result[k] for k in targets): raise Refusal('noncanonical installed state')
    return [(xnu/k, original[k], result[k]) for k in targets]

def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--xnu-work', type=Path, default=DEFAULT)
    parser.add_argument('--kern-exec-recipe', type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--check', action='store_true')
    mode.add_argument('--write', action='store_true')
    args = parser.parse_args(argv)
    xnu = args.xnu_work.absolute()
    recipe = args.kern_exec_recipe or xnu.parent.parent/'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/bsd/DEVELOPMENT/kern_exec.o.json'
    try:
        changes = plan(xnu, recipe)
        if args.write:
            for path, old, new in changes:
                if (path.read_bytes() if path.exists() else None) != old: raise Refusal('input changed after preflight: '+str(path))
            for path, old, new in changes:
                if old != new:
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(new)
        for path, old, new in changes:
            if old != new: print(('changed: ' if args.write else 'would change: ')+str(path))
        if all(old == new for _, old, new in changes): print('already exact; no changes')
        print('Host integration proposal only. Registration remains separate. Multi-file write is NOT crash-atomic.')
        return 0
    except (OSError, UnicodeError, ValueError, KeyError, Refusal) as exc:
        print('refused: '+str(exc), file=sys.stderr)
        return 2

if __name__ == '__main__': sys.exit(main())
