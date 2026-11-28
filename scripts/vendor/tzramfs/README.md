# pudding_tzram: restricted RAM-only timezone namespace

STATUS: host-source work in progress; NOT independently reviewed or device-tested.

Derived from `C:/Users/Konoh/Documents/hackios-xnu-kernel-main/xnu/files/bsd/miscfs/ramfs/ramfs.c` (1998 lines). The original file and repository remain immutable. Retain its opening comment verbatim in the derivative and record SHA-256 and repository license provenance during verification. No license is invented or replaced.

Scope: one mount, exact existing `/private/var/db/timezone` only, root uid/gid 0 mode 0755. At most 16 simultaneous live OR pending symlinks, including unlinked-but-vnode-held objects; names <=255 bytes, targets <=1024 bytes. Fixed inline arrays replace unbounded allocation engines; one bounded mount allocation contains all namespace storage, avoiding user-driven allocations. Vnode memory is count-bounded, not byte-exact accounted.

Creation ownership: reserve an unpublished slot/name under mount mutex; create vnode with mutex dropped; publish only after success. Pending names serialize duplicate creators. On failure clear reservation before waking waiters. Lookup never sees a pending node. Reclaim clears vnode identity under mutex; slots are retained until both namespace and vnode references vanish. No mutex held across vnode_create, vnode_getwithvid, vnode_put, vnode_recycle, uiomove or vflush.

Only symlink creation/removal mutate namespace; require root credentials and a writable mount without bypassing VFS/MAC authorization. Metadata setter is rejected entirely. No regular files, writes, resizing, mmap/pagein/out, subdirectories, hard links, rename or xattr mutation. Unsupported operations return errors, never manufactured success.

Mount starts empty. Parent must seed original `localtime -> /var/db/timezone/zoneinfo/US/Pacific` through the real vnode symlink API after mount, and leave `zoneinfo` absent for original tzinit to create genuinely. No check bypass, task skip, preseed or fake return. External .default/UTC/posixrules stay untouched.

Parent owns registration/install/prelaunch mount integration and builds AFTER independent review. No device commands, image edits, active generated XNU edits, full builds, UFS/readonly/MAC changes or Android writes are part of this work.
