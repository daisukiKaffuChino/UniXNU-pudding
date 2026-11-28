# Boot integration installer (host proposal only)

`../../patch-pudding-tz-boot.py` is separate from the tzramfs registration
installer. It defaults to a read-only check; only explicit `--write` writes.
This session does not install it into the active generated XNU tree.

The installer plans exactly five files: bsd_init.c, kern_exec.c, apfs_vfsops.c,
bsd/conf/files, and a copied pudding_tz_boot.c. It checks exact original byte
hashes and candidate hashes in boot-integration-preimages.json, rejects partial
cross-file installation and altered installed state, and permits an exact
separate registration build-list line. Inputs must not be symlinks. It preserves
unrelated bytes and accepts exact installed state without writes.

Ordering change: remove the sole early bsd_utaskbootstrap call; check the
synchronous pudding_ufs_mount_cryptex result and panic on error; start
bsd_utaskbootstrap immediately after that checked block. In bsdinit_task, call
pudding_tz_boot_prepare immediately before load_init_program and panic on any
error. All unrelated init remains in place. SystemOS success means the existing
mount/publication and alias-attempt routine returned zero, not proof that every
alias is usable. No authorization hook is bypassed.

The generated kern_exec.c receives a marked compile-time guard that requires
all six options to be defined exactly as zero: XNU_OWNER_CACHE_MOUNT,
XNU_OWNER_CACHE_STARTUP, XNU_OWNER_BOOT_MANIFEST, XNU_OWNER_DATA_MOUNT,
XNU_OWNER_CRYPTEX_FILES, and XNU_OWNER_UNION_SYSTEMOS. The installer also checks
the actual kern_exec.o.json recipe for each exact single definition and rejects
missing, duplicated, undef'd, bare, unknown, or enabled values. The bsd_init.c
gate rejects any of these options if visible and enabled. This split is needed
because bsd_init.o's compile recipe does not define these kern_exec-specific
macros; requiring them there made the actual isolated bsd_init compile fail.
The five-file pin includes exact kern_exec.c preimage SHA-256
`c38e1721d9cf7ec90b49e1832d232b58ce50438bdbcb1cf27429511e5c252673`.

The proposed APFS identity source is inserted after the exact existing static
identity function end. No boot manifest is republished. Registration and kernel
linkage remain separate prerequisites, as does runtime qualification.

Multi-file writes are NOT crash-atomic. All files are validated and reread
before the first write, but an I/O failure/process crash can leave a partial
installation. The next run refuses that partial state instead of continuing.
There is no automatic rollback and no claim of safety against a concurrent
host process changing files during a write; run with exclusive access.

Regression recipe: from WSL, run Python on
`device-dump/validate_tz_boot_integration.py` at workspace root. It creates
isolated disposable trees and output objects under device-dump. The active
source inputs are hash-checked unchanged. No full build or device action.

Candidate hashes are review pins, not automatically learned at install time.
After a reviewed candidate change they must be updated explicitly and the
regression/isolated compile rerun. A mismatch is an intentional refusal.
No active-tree install is authorized by a successful host check.

## Verified host evidence

Final stable helper SHA-256:
`b8a68d881362080a811ec8f3aeb2ec54884ad2a3224bbb5ec9f62b9630c6e0ee`.
The helper deliberately does not request creation-time access_time preservation:
that attribute is outside VNODE_ATTR_NEWOBJ. See BOOT-HELPER.md for the narrowed
metadata contract and runtime limitations.

`device-dump/tz-boot-integration-mym873zz/result.json` records 94 passing cases.
It exercises actual registration --write/check followed by integration
--write/check in a disposable tree. The combined tree contains the additional
kern_exec.c compile guard. Registration's subsequent independent
--check intentionally returns 2 (`partial, duplicate, or conflicting compile
source`) and changes no bytes: the older registration installer does not accept
the boot helper build-list entry. Therefore registration MUST precede boot
integration; do not claim both installers remain independently idempotent after
combined installation. The boot installer itself rechecks the combined state.

Actual isolated combined-tree compilation, existing ARM64 compiler recipes:

| Translation unit | Exit | ARM64 Mach-O bytes | Warnings |
| --- | ---: | ---: | ---: |
| bsd_init | 0 | 181648 | 550 |
| apfs_vfsops | 0 | 184056 | 278 |
| pudding_tz_boot | 0 | 77456 | 194 |
| vfs_conf | 0 | 49656 | 186 |
| kern_exec | 0 | 373560 | 417 |

Commands and full diagnostics are retained beside that report. All five active
inputs were byte-identical afterward; active helper and registration source
were absent. Reviewed tzramfs SHA-256 remained
`8354a6fde491cb7779928f7024700a1e21d44a83feb5af18610df11db5266bc8`.
No full kernel build, final linkage, device action, or active installation was
performed by this verification. Compilation is not runtime qualification.
