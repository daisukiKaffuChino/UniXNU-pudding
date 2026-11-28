# Host-only timezone boot helper candidate

Status (2026-11-16): implemented and isolated ARM64 object compiled, NOT installed,
linked into a kernel, booted, packaged, or device-tested. Reviewed `tzramfs.c` is
unchanged (SHA256 8354a6fde491cb7779928f7024700a1e21d44a83feb5af18610df11db5266bc8).

## Files and caller contract

- `pudding_tz_boot.c`: `int pudding_tz_boot_prepare(void)`; serialized, one-shot,
  before userspace, after genuine SystemOS readiness. Zero alone means this
  helper completed its checks. EVERY nonzero return must prevent pid1 exec.
  `pudding_tz_boot_published` is a sticky diagnostic, NOT readiness or success.
- `pudding_tz_apfs_identity.inc`: proposed source insertion immediately after
  static `pudding_owner_mount_identity` in APFS `apfs_vfsops.c`. Exports
  `int pudding_tz_authenticated_lower(vnode_t root, vnode_t lower)`; caller must
  hold both vnode iocounts and `vfs_busy(vnode_mount(root))`. There is no stub.
  Without this addition the helper intentionally has an unresolved dependency.
- `device-dump/validate_tz_boot_arm64_object.py` (workspace root): uses the existing
  `vfs_conf.o.json` recipe, emits only fresh artifacts under `device-dump`, and
  compiles both the helper and an isolated APFS TU with the proposed addition.

Pre-exec ordering, SystemOS readiness checking, registration/build wiring and the
fail-stop caller are the integrating parent's responsibility. No integration
hook is installed here. A call after launching bsd_utaskbootstrap is not, by
itself, an execution barrier. Never ignore a nonzero return or retry to turn a
partially initialized mount into apparent success. Never use raw VFS_UNMOUNT:
it is not generic unmount/detach. This helper releases all of its iocounts on
exit but leaves an already-published mount and bounded RAM state intact.

## Implemented checks

- Original root must be rootvnode; lower and parent must reside on that mount.
  Actual APFS vfsops/backend, readonly status, device and filesystem UUID are
  validated by the existing static APFS identity checker. The addition requires
  OS UUID 04769d26-2ca0-4825-b443-e2e5f88300f2 and calls the real
  pudding_verified_block_manifest_sha384 device/UUID/generation verifier.
  It neither invokes native_owner_publish_boot_manifest nor trusts a bare
  readiness global or a filesystem type string as authentication.
- Holds original mount busy and lower/parent iocounts through kernel_mount;
  passes explicit validated vnodes, NOEXEC/NOSUID/NODEV and kern_flags **0**.
- Validates original directory and localtime inode/type, root ownership, 0755,
  zero BSD flags, and exact original symlink bytes. A bounded complete readdir
  scan (4 KiB, 8 calls) rejects unknown/duplicate names, malformed dirents,
  nonprogress and incomplete inventories. Thus zoneinfo must be absent.
- Reads real TZif headers from original-mount UTC, posixrules and US/Pacific in
  zoneinfo.default with MAC/open and vnode read authorization. This is not a
  complete timezone dataset validation.
- Only creates localtime. Mirrors symlinkat_internal: MAC create check,
  KAUTH_VNODE_ADD_FILE, vnode_authattr_new, lease break when configured,
  VNOP_SYMLINK, vnode_setattr_fallback, and vnode_label CREATE. Namei parent must
  equal held RAM root. Requires the candidate's returned vnode/iocount contract.
- Preserves supported original uid/gid/mode/flags and create/modify/change
  timestamps without fabricating absent times. Original access time is deliberately
  NOT preserved: XNU VNODE_ATTR_NEWOBJ excludes it, so the RAM node retains its
  allocation-time access timestamp. No postauthorization attribute injection or
  new setattr implementation is used. Readback checks preserved metadata, exact
  target, final pathname resolving to created vnode, final directory inventory,
  mount restriction flags and original authenticated APFS identity.

## Compile evidence

Latest: `device-dump/tz-boot-arm64-kjhx1p28/result.json`.
Both outputs are verified 64-bit ARM64 Mach-O, exit 0:

| Object | Bytes | Warnings |
| --- | ---: | ---: |
| pudding_tz_boot.o | 77448 | 194 |
| apfs_identity.o (whole isolated APFS TU) | 183992 | 278 |

Recipe adds -Werror=implicit-function-declaration and
-Werror=incompatible-pointer-types. CONFIG_MACF=1 is provided by generated
meta_features.h/config_macf.h. Warnings include existing header shadowing,
missing libsa include directory and compiler unsafe-buffer annotations for the
bounds-checked directory parser/constant path array. Compile success is NOT
runtime authorization or lifetime proof. Inputs were hash-checked unchanged.
First shell attempt failed before running Python because MSYS rewrote the WSL
path; the working invocation prefixes MSYS_NO_PATHCONV=1. No full build ran.

## Outstanding safety gates

- Proposed APFS export must be reviewed and installed through a fail-closed
  installer; final symbol linkage with the genuine verified UFS driver is not
  proved by compiling a relocatable object. No source addition is active.
- No concurrency/forced-unmount/fault-injection kernel execution was performed.
  Parent must enforce serialized pre-exec call and immutable namespace during
  validation. Readdir limits bound bytes/calls, not kernel I/O wall time.
- Runtime MAC/label/authorization success is unknown. Unsupported policy label
  storage, inherited ACLs or fallback attrs must fail-stop, never be bypassed.
  Only attributes implemented by the RAM candidate are copied: no ACL/xattr,
  original inode-number, or persistent APFS identity emulation is promised.
- Dataset checks are three headers, not exhaustive content/tree comparison.
  The original tzinit operation must still run and create zoneinfo itself.
- APFS root-only identity intentionally rejects an unexpected root switch or
  lower mount composition. It must not be loosened to accommodate a boot failure
  without new authenticated mount evidence.
- Boot-manifest properties cannot be republished; this helper never republishes.

No generated tree edit, APFS readonly modification, block-backed storage, device
operation, packaging, or full build was performed for this candidate.
