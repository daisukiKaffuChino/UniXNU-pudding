# Pudding launchd log: volatile regular-file backing (scratch candidate)

`pudding_logram_file.c` is the regular-inode data implementation for the
scoped RAM filesystem. This data unit neither registers a VFS type nor mounts
anything. It has no path interception, socket emulation, or disk backing.

The UUID-matched 21H461 PID 1 binary opens `launchd.log` with `"w"`, passes
`0x4000` to `setvbuf`, writes with `fwrite`, and renames `.1` to `.2` and the
active log to `.1`. The actual `LogFileMaxSize` file-backed initial value is
`0x700000` (7 MiB). The binary permits a configuration override; its runtime
effective value was not captured. See the read-only stock policy auditor.
A filesystem capped below the stock rotation threshold can hit ENOSPC before
the normal rotation logic acts; cutoffs are not substituted for rotation.

The data unit grows charged storage geometrically from 16 KiB to 8 MiB per
regular inode, with fixed 128 KiB staging and no eager data allocation.
Growth has both old and new allocations transiently (up to 12 MiB plus
staging for that inode). `ENOSPC` is the data-capacity failure; `EFBIG` is the
separate per-write limit. The owning mount must bound the number of charged
live **and unlinked** regular inodes and account for transient growth.

- Snapshot reads move bytes out without holding the mutex across usercopy.
- A mutation claim serializes EOF selection, copy staging, UBC size update,
  and commit. Copying is from the active iovec cursor with the original
  address-space class, capped by the original residual (including VFS
  clipping). Failed staging leaves the original uio and bytes untouched.
- Write/resize zero holes and removed contents; recycling drops both buffers.
  Resize errors leave the data extent unchanged. The UBC call and its size
  notification precede publication of the new in-memory size. Vnode-level
  ordering and VM re-entry remain to be verified before wiring.
- There is no page cache I/O/mapping path. The enclosing VNOPs must deny
  unsupported clustered/mapped I/O, use real VFS authorization, add metadata
  and event semantics and retain the exact inode across each operation.

## Scoped vnode operations (registered only in scratch)

`pudding_logram_namespace.c` and `pudding_logram_vnodes.c` now implement the
candidate VREG create/lookup/readdir/remove/rename and native vnode data operations.
The file scope accepts `launchd.log`, `.1` and `.2` only. A rename exchanges
name bindings without migrating bytes; the replaced inode remains charged
until vnode reclaim and backing teardown finish. There are five charged file
slots, including pending, unlinked and reclaiming inodes. A stale vnode/slot
pair cannot remove or replace its successor. Stale rename inputs map to native
`ERECYCLE` bounded retry, and an absent permitted final rename component uses
`EJUSTRETURN` instead of `ENOENT`.

The separate socket scope only admits `syslog` as `VSOCK`, with three charged
slots for unlink/rebind. `VNOP_MKNOD` passes that type to actual `vnode_create`;
`VNOP_SETATTR` accepts the chmod mode and native XNU remains responsible for
socket references and datagrams. This neither claims that datagrams have been
tested on XNU nor makes arbitrary `/private/var/run` names writable.

`pudding_logram_mount.c` binds a one-use mount ticket to the exact authenticated
APFS covered vnode. Both original directories are checked before either mount;
setup success requires both replacement roots and their requested flags. A
partial setup failure uses reverse-order native unmount by fsid, retaining MAC
checks; PID 1 does not start if any part fails. The current isolated candidate
also runs a bounded pre-PID-1 self-test after both mounts: it creates, writes,
reads, truncates, and removes `launchd.log`; then it binds, chmods, sends,
receives, closes, and removes the native AF_UNIX `syslog` pathname. Each path
uses the current XNU VFS/socket APIs, checks the exact mounted vnode, preserves
MAC authorization and notifications, and fails closed if cleanup or an empty
directory readback fails. The self-test is evidence of linked control flow,
not runtime success.

The isolated candidate is
`device-dump/pudding-logram-prelink-b01d4cd6-pn0psfni/`; its kernel digest is
`c4c3b409300652167c1f38b06a0aa78f3f5ceddca5ed9ee639b314adc69598e5`. The
active board tree is unchanged. Actual APFS and native AF_UNIX I/O, VM ordering,
unmount/ref drainage, and the separate watchdog failure still need runtime
evidence. Do not alter VerifiedRoot, watchdog, or Android storage.

```sh
python3 device-dump/validate_pudding_logram_vnodes.py
bash device-dump/run_pudding_logram_namespace_host.sh
python3 device-dump/audit_pudding_logram_vnode_routes.py <vnode-object>
```

Evidence: `device-dump/pudding-logram-vnodes-arm64-yghsslmr/` has the three
ARM64 objects and archive with all project-local imports covered. The
`vnode-routes.json` independent object readback confirms all 16 opvector
routes and actual create/VSOCK, rotation, read/write and reclaim call edges;
a prior object without readdir was rejected. Five sanitized namespace
scenarios are recorded in `device-dump/pudding-logram-ns-host-ZrYBpstH/`.
The prelink audit is:

```sh
python3 device-dump/audit_pudding_logram_prelink.py \
  device-dump/pudding-logram-prelink-b01d4cd6-pn0psfni/candidate/kernel.prelinked.macho
```

It passed the mount, ordering, self-test, native I/O, cleanup, and negative
control checks. The audit explicitly records that no kernel or target runtime
was executed.


## Host evidence (2026-11-22)

Run from the `unixnu-research` workspace under WSL:

```sh
python3 device-dump/inspect_pudding_stock_log_policy.py
python3 device-dump/validate_pudding_logram_file_arm64.py
bash device-dump/run_pudding_logram_file_host.sh
```

- `device-dump/pudding-logram-file-arm64-8wnrdf48/`: current board compile
  recipe produced a 33,280-byte ARM64 Mach-O object. The build recorded 167
  warning lines (including repeated headers and buffer-usage diagnostics),
  zero errors. The staged object was not linked into a full image.
- `device-dump/pudding-logram-file-host-AWVqjoY1/`: eleven scenarios passed
  against the same source with ASan/UBSan, including pthread append ordering,
  partial fault, vectored/clipped I/O, sparse and zeroing semantics, hard
  bounds, allocation failure, and model UBC failure. This is not a real XNU
  vnode or UBC test; no device interaction occurred.
