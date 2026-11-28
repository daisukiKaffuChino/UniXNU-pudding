"""Host-only reproducible derivation; input immutable, output local vendor source."""
from pathlib import Path
import argparse, hashlib, os
parser = argparse.ArgumentParser(description=__doc__)
mode = parser.add_mutually_exclusive_group()
mode.add_argument('--write', action='store_true')
mode.add_argument('--check', action='store_true')
args = parser.parse_args()
REF_NAME = 'C:/Users/Konoh/Documents/hackios-xnu-kernel-main/xnu/files/bsd/miscfs/ramfs/ramfs.c'
REF = Path(REF_NAME if os.name == 'nt' else '/mnt/c/' + REF_NAME[3:])
OUT = Path(__file__).resolve().parent
assert hashlib.sha256(REF.read_bytes()).hexdigest() == '6cf7ca51517396cbfb4ff3a906bb91a89cf779a792960a7effa4d5b426dc8ad9', 'upstream source changed'
src = REF.read_text()
def take(a,b):
    return '\n'.join(src.splitlines()[a-1:b])+'\n'
def fn(name):
    start=src.index('static ',src.rfind('\n}',0,src.index('\n'+name+'('))+2)
    stop=src.index('\n}',src.index('\n'+name+'('))+3
    return src[start:stop]+'\n'
parts=[take(1,23),'''
/* RESTRICTED DERIVATIVE, 2026-11-14. See README.md / PROVENANCE.txt.
 * The historical comment above describes upstream, NOT this implementation.
 * Fixed storage; root directory and symlinks only. No data/UBC/xattr engine. */
#include <kern/assert.h>
#include <kern/kalloc.h>
#include <kern/locks.h>
#include <libkern/libkern.h>
#include <mach/vm_param.h>
#include <sys/attr.h>
#include <sys/dirent.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/mount_internal.h>
#include <sys/namei.h>
#include <sys/proc.h>
#include <sys/queue.h>
#include <sys/stat.h>
#include <sys/systm.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/unistd.h>
#include <sys/vnode_internal.h>
#include <vfs/vfs_support.h>

#define RAMFS_MAX_NAME 255
#define RAMFS_MAX_TARGET 1024
#define RAMFS_MAX_LINKS 16
#define RAMFS_ROOT_INO 2
#define RAMFS_N_CREATING 1u
#define RAMFS_N_WANTED 2u
#define RAMFS_FSTYPE "pudding_tzram"
#define RAMFS_MOUNTPOINT "/private/var/db/timezone"

struct ramfs_mount;
struct ramfs_node;
struct ramfs_dirent {
 TAILQ_ENTRY(ramfs_dirent) rd_link;
 struct ramfs_node *rd_node;
 char rd_name[RAMFS_MAX_NAME + 1];
 uint32_t rd_namelen;
};
struct ramfs_node {
 struct ramfs_mount *rn_mount;
 uint64_t rn_ino;
 enum vtype rn_type;
 uint32_t rn_mode, rn_nlink, rn_state;
 uid_t rn_uid;
 gid_t rn_gid;
 uint32_t rn_bsdflags;
 vnode_t rn_vp;
 uint32_t rn_vid;
 struct timespec rn_atime, rn_mtime, rn_ctime, rn_btime;
 uint64_t rn_size;
 struct ramfs_node *rn_parent;
 TAILQ_HEAD(, ramfs_dirent) rn_entries;
 uint32_t rn_nentries;
 /* A reserved slot includes node, name, entry and target capacity, even
  * while pending or unlinked with an outstanding vnode. */
 bool rn_reserved, rn_pending;
 struct ramfs_dirent rn_entry;
 char rn_target[RAMFS_MAX_TARGET + 1];
};
struct ramfs_mount {
 mount_t rm_mp;
 lck_mtx_t rm_lock;
 struct ramfs_node *rm_root;
 uint64_t rm_next_ino;
 uint32_t rm_nodes;
 struct ramfs_node rm_root_storage;
 struct ramfs_node rm_slots[]; /* allocated once, exactly RAMFS_MAX_LINKS */
};
#define RAMFS_MP(mp) ((struct ramfs_mount *)vfs_fsprivate(mp))
#define RAMFS_NODE(vp) ((struct ramfs_node *)vnode_fsnode(vp))
static LCK_GRP_DECLARE(ramfs_lck_grp, RAMFS_FSTYPE);
static LCK_MTX_DECLARE(ramfs_mount_gate, &ramfs_lck_grp);
static bool ramfs_mount_claimed;
extern int (**ramfs_vnodeop_p)(void *);

static void
ramfs_node_init(struct ramfs_node *node, struct ramfs_mount *rm, enum vtype type)
{
 struct timespec now;
 bzero(node, sizeof(*node));
 nanotime(&now);
 node->rn_mount = rm;
 node->rn_type = type;
 node->rn_mode = 0755;
 node->rn_reserved = true;
 node->rn_atime = node->rn_mtime = node->rn_ctime = node->rn_btime = now;
 TAILQ_INIT(&node->rn_entries);
}

/* No node allocations: release a slot only after its vnode is detached. */
static void
ramfs_node_free(struct ramfs_node *node)
{
 assert(node->rn_reserved && node->rn_vp == NULLVP);
 assert(node->rn_nlink == 0 && !(node->rn_state & RAMFS_N_CREATING));
 assert(node != node->rn_mount->rm_root);
 node->rn_mount->rm_nodes--;
 bzero(node, sizeof(*node));
}
''']
for n in ['ramfs_touch','ramfs_dir_find','ramfs_dir_add']:
    parts.append(fn(n))
parts.append(fn('ramfs_dir_remove').replace('\tramfs_dirent_free(de);','\t/* Entry is inline in its charged node slot, retained through reclaim. */'))
vget=fn('ramfs_vget_locked').replace('node->rn_type == VREG ? (off_t)node->rn_size : 0','0').replace('param.vnfs_str = "ramfs";','param.vnfs_str = RAMFS_FSTYPE;')
vget = vget.replace('&param, &vp);', '&param, &node->rn_vp);'+chr(10)+'\tvp = node->rn_vp;')
parts.append('/* Reference vnode acquisition protocol; CREATING excludes readers while'+chr(10)+' * vnode_create installs rn_vp before mount-list publication (XNU contract). */'+chr(10)+vget)
lookup=fn('ramfs_lookup').replace('(cnp->cn_nameiop == CREATE || cnp->cn_nameiop == RENAME)','cnp->cn_nameiop == CREATE')
parts.append(lookup)
parts.append('''
static int
ramfs_mutable(struct ramfs_mount *rm, vfs_context_t ctx)
{
 if (vfs_isrdonly(rm->rm_mp)) return EROFS;
 return vfs_context_suser(ctx);
}

static int
ramfs_name_check(struct componentname *cnp)
{
 int n = cnp->cn_namelen;
 if (n <= 0) return EINVAL;
 if (n > RAMFS_MAX_NAME) return ENAMETOOLONG;
 if ((n == 1 && cnp->cn_nameptr[0] == '.') ||
     (n == 2 && !memcmp(cnp->cn_nameptr, "..", 2))) return EINVAL;
 for (int i = 0; i < n; i++)
  if (!cnp->cn_nameptr[i] || cnp->cn_nameptr[i] == '/') return EINVAL;
 return 0;
}

/* Derived from ramfs_make: reserve before any vnode allocation, but do NOT
 * insert into the directory until vnode_create has succeeded. Lookup cannot
 * observe the pending node, so failed creation has no exposed rollback. */
static int
ramfs_symlink(struct vnop_symlink_args *ap)
{
 struct ramfs_node *dir = RAMFS_NODE(ap->a_dvp), *node;
 struct ramfs_mount *rm = dir->rn_mount;
 struct componentname *cnp = ap->a_cnp;
 size_t len;
 int error;
 *ap->a_vpp = NULLVP;
 if (dir != rm->rm_root) return ENOTDIR;
 if ((error = ramfs_mutable(rm, ap->a_context)) != 0) return error;
 if ((error = ramfs_name_check(cnp)) != 0) return error;
 len = strnlen(ap->a_target, RAMFS_MAX_TARGET + 1);
 if (len > RAMFS_MAX_TARGET) return ENAMETOOLONG;
 if (!len) return EINVAL;
 /* Immutable root-owned metadata only; unsupported attributes are not
  * falsely marked supported. VFS may fail its subsequent setter honestly. */
 if ((VATTR_IS_ACTIVE(ap->a_vap, va_uid) && ap->a_vap->va_uid != 0) ||
     (VATTR_IS_ACTIVE(ap->a_vap, va_gid) && ap->a_vap->va_gid != 0) ||
     (VATTR_IS_ACTIVE(ap->a_vap, va_flags) && ap->a_vap->va_flags != 0) ||
     VATTR_IS_ACTIVE(ap->a_vap, va_data_size) ||
     (VATTR_IS_ACTIVE(ap->a_vap, va_type) && ap->a_vap->va_type != VLNK) ||
     (VATTR_IS_ACTIVE(ap->a_vap, va_mode) && (ap->a_vap->va_mode & ~ACCESSPERMS)))
  return ENOTSUP;
retry:
 lck_mtx_lock(&rm->rm_lock);
 if (ramfs_dir_find(dir, cnp->cn_nameptr, cnp->cn_namelen)) {
  lck_mtx_unlock(&rm->rm_lock); return EEXIST;
 }
 node = NULL;
 for (unsigned i = 0; i < RAMFS_MAX_LINKS; i++) {
  struct ramfs_node *n = &rm->rm_slots[i];
  if (n->rn_pending && n->rn_entry.rd_namelen == (unsigned)cnp->cn_namelen &&
      !memcmp(n->rn_entry.rd_name, cnp->cn_nameptr, cnp->cn_namelen)) {
   msleep(rm, &rm->rm_lock, PINOD | PDROP, "tzram_pending", NULL);
   goto retry;
  }
  if (!n->rn_reserved && node == NULL) node = n;
 }
 /* Monotonic IDs fit classic dirent inode fields; never wrap/reuse IDs. */
 if (node == NULL || rm->rm_next_ino > 0xffffffffULL) {
  lck_mtx_unlock(&rm->rm_lock); return ENOSPC;
 }
 ramfs_node_init(node, rm, VLNK);
 node->rn_pending = true;
 node->rn_ino = rm->rm_next_ino++;
 rm->rm_nodes++;
 node->rn_size = len;
 memcpy(node->rn_target, ap->a_target, len + 1);
 node->rn_entry.rd_namelen = cnp->cn_namelen;
 memcpy(node->rn_entry.rd_name, cnp->cn_nameptr, cnp->cn_namelen);
 if (VATTR_IS_ACTIVE(ap->a_vap, va_mode))
  node->rn_mode = ap->a_vap->va_mode & ACCESSPERMS;
 if (VATTR_IS_ACTIVE(ap->a_vap, va_create_time)) {
  node->rn_btime = ap->a_vap->va_create_time; VATTR_SET_SUPPORTED(ap->a_vap, va_create_time);
 }
 if (VATTR_IS_ACTIVE(ap->a_vap, va_modify_time)) {
  node->rn_mtime = ap->a_vap->va_modify_time; VATTR_SET_SUPPORTED(ap->a_vap, va_modify_time);
 }
 if (VATTR_IS_ACTIVE(ap->a_vap, va_access_time)) {
  node->rn_atime = ap->a_vap->va_access_time; VATTR_SET_SUPPORTED(ap->a_vap, va_access_time);
 }
 if (VATTR_IS_ACTIVE(ap->a_vap, va_change_time)) {
  node->rn_ctime = ap->a_vap->va_change_time; VATTR_SET_SUPPORTED(ap->a_vap, va_change_time);
 }
 /* Fresh unpublished slot has one owner. vget drops the mutex, retains
  * CREATING across vnode_create, and returns one iocount on success. */
 error = ramfs_vget_locked(rm, node, ap->a_dvp, cnp, ap->a_vpp);
 lck_mtx_lock(&rm->rm_lock);
 assert(node->rn_pending && node->rn_reserved);
 if (error) {
  ramfs_node_free(node);
 } else {
  node->rn_pending = false;
  node->rn_nlink = 1;
  ramfs_dir_add(dir, &node->rn_entry, node);
  VATTR_SET_SUPPORTED(ap->a_vap, va_type);
  VATTR_SET_SUPPORTED(ap->a_vap, va_mode);
  VATTR_SET_SUPPORTED(ap->a_vap, va_uid);
  VATTR_SET_SUPPORTED(ap->a_vap, va_gid);
  VATTR_SET_SUPPORTED(ap->a_vap, va_flags);
 }
 /* Pending-name waiters wake ONLY after publication or complete rollback. */
 wakeup(rm);
 lck_mtx_unlock(&rm->rm_lock);
 return error;
}
''')
remove=fn('ramfs_remove').replace('\tif (node->rn_type == VDIR) {','\tint error = ramfs_mutable(rm, ap->a_context);\n\tif (error) return error;\n\tif (dir != rm->rm_root || node->rn_mount != rm) return EXDEV;\n\tif (node->rn_type == VDIR) {')
parts.append(remove)
for n in ['ramfs_open','ramfs_close','ramfs_readlink','ramfs_ioctl']:
    parts.append(fn(n))
getattr=fn('ramfs_getattr').replace('node->rn_nalloc * PAGE_SIZE','0')
parts.append(getattr)
rd=fn('ramfs_readdir').replace('char *buf;', 'char buf[1024];').replace('(user_ssize_t)PAGE_SIZE','(user_ssize_t)1024').replace('buf = kalloc_data(PAGE_SIZE, Z_WAITOK | Z_NOFAIL);','if (start < 0 || uio_resid(uio) < 0) return EINVAL;').replace('\tkfree_data(buf, PAGE_SIZE);','').replace('error = used ? uiomove(buf, (int)used, uio) : 0;','error = used ? uiomove(buf, (int)used, uio) : (eof ? 0 : EINVAL);')
parts.append(rd)
parts.append('''
static int
ramfs_inactive(struct vnop_inactive_args *ap)
{
 struct ramfs_node *node = RAMFS_NODE(ap->a_vp);
 struct ramfs_mount *rm = node->rn_mount;
 bool recycle;
 lck_mtx_lock(&rm->rm_lock);
 recycle = node->rn_nlink == 0 && !node->rn_pending;
 lck_mtx_unlock(&rm->rm_lock);
 if (recycle) vnode_recycle(ap->a_vp);
 return 0;
}

static int
ramfs_reclaim(struct vnop_reclaim_args *ap)
{
 vnode_t vp = ap->a_vp;
 struct ramfs_node *node = RAMFS_NODE(vp);
 struct ramfs_mount *rm = node->rn_mount;
 /* Detach before making the slot reusable. No mutex around vnode APIs. */
 vnode_clearfsnode(vp);
 lck_mtx_lock(&rm->rm_lock);
 assert(node->rn_vp == vp && !node->rn_pending);
 node->rn_vp = NULLVP;
 node->rn_vid = 0;
 if (node->rn_nlink == 0 && node != rm->rm_root) ramfs_node_free(node);
 wakeup(rm);
 lck_mtx_unlock(&rm->rm_lock);
 return 0;
}

/* VFS local authorization remains authoritative (no AUTHOPAQUE). This
 * additional access operation denies non-root namespace writes. */
static int
ramfs_access(struct vnop_access_args *ap)
{
 struct ramfs_node *node = RAMFS_NODE(ap->a_vp);
 if (ap->a_action & KAUTH_VNODE_GENERIC_WRITE_BITS)
  return ramfs_mutable(node->rn_mount, ap->a_context);
 return 0;
}

static int ramfs_unsupported(__unused void *ap) { return ENOTSUP; }

#define VOPFUNC int (*)(void *)
int (**ramfs_vnodeop_p)(void *);
const struct vnodeopv_entry_desc ramfs_vnodeop_entries[] = {
''')
ops={'default':'unsupported','lookup':'lookup','access':'access','open':'open','close':'close','getattr':'getattr','symlink':'symlink','remove':'remove','readlink':'readlink','readdir':'readdir','inactive':'inactive','reclaim':'reclaim','ioctl':'ioctl'}
for op in ['create','mknod','setattr','read','write','link','rename','mkdir','rmdir','mmap','mnomap','pagein','pageout','getxattr','setxattr','removexattr','listxattr','allocate','blktooff','offtoblk']:
    ops[op]='unsupported'
for op,impl in ops.items():
    parts.append(f' {{ &vnop_{op}_desc, (VOPFUNC)ramfs_{impl} }},\n')
parts.append(''' { &vnop_fsync_desc, (VOPFUNC)nop_fsync },
 { NULL, NULL }
};
const struct vnodeopv_desc ramfs_vnodeop_opv_desc = {
 .opv_desc_vector_p = &ramfs_vnodeop_p, .opv_desc_ops = ramfs_vnodeop_entries
};

/* Check the covered vnode in the global, non-firmlink namespace.
 * This checks location, not immutable identity: trusted prelaunch integration
 * must hold and verify the inventoried lower vnode through kernel_mount. */
static int
ramfs_mount(mount_t mp, __unused vnode_t devvp, user_addr_t data, vfs_context_t ctx)
{
 struct ramfs_mount *rm;
 struct vfsstatfs *sp;
 vnode_t covered;
 char path[MAXPATHLEN];
 size_t size = sizeof(path);
 int error;
 if ((error = vfs_context_suser(ctx)) != 0) return error;
 if (vfs_isupdate(mp) || data != USER_ADDR_NULL) return ENOTSUP;
 if (vfs_isrdonly(mp)) return EROFS;
 covered = vfs_vnodecovered(mp);
 if (covered == NULLVP) return EINVAL;
 error = vnode_isdir(covered) ? vn_getpath_ext(covered, NULLVP, path, &size,
     VN_GETPATH_NO_PROCROOT | VN_GETPATH_NO_FIRMLINK) : ENOTDIR;
 vnode_put(covered);
 if (error) return error;
 if (strcmp(path, RAMFS_MOUNTPOINT)) return EPERM;
 lck_mtx_lock(&ramfs_mount_gate);
 if (ramfs_mount_claimed) {
  lck_mtx_unlock(&ramfs_mount_gate); return EBUSY;
 }
 ramfs_mount_claimed = true;
 lck_mtx_unlock(&ramfs_mount_gate);
 rm = kalloc_type(struct ramfs_mount, struct ramfs_node, RAMFS_MAX_LINKS, Z_WAITOK | Z_ZERO);
 if (rm == NULL) {
  lck_mtx_lock(&ramfs_mount_gate);
  ramfs_mount_claimed = false;
  lck_mtx_unlock(&ramfs_mount_gate);
  return ENOMEM;
 }
 lck_mtx_init(&rm->rm_lock, &ramfs_lck_grp, LCK_ATTR_NULL);
 rm->rm_mp = mp;
 rm->rm_next_ino = RAMFS_ROOT_INO + 1;
 rm->rm_root = &rm->rm_root_storage;
 ramfs_node_init(rm->rm_root, rm, VDIR);
 rm->rm_root->rn_ino = RAMFS_ROOT_INO;
 rm->rm_root->rn_nlink = 2;
 rm->rm_root->rn_parent = rm->rm_root;
 rm->rm_nodes = 1;
 vfs_setfsprivate(mp, rm);
 vfs_setlocklocal(mp);
 vfs_getnewfsid(mp);
 sp = vfs_statfs(mp);
 sp->f_bsize = sp->f_iosize = PAGE_SIZE;
 sp->f_blocks = sp->f_bfree = sp->f_bavail = sp->f_bused = 0;
 sp->f_files = RAMFS_MAX_LINKS + 1;
 sp->f_ffree = RAMFS_MAX_LINKS;
 strlcpy(sp->f_mntfromname, RAMFS_FSTYPE, sizeof(sp->f_mntfromname));
 return 0;
}

static int
ramfs_unmount(mount_t mp, int mntflags, __unused vfs_context_t ctx)
{
 struct ramfs_mount *rm = RAMFS_MP(mp);
 int error;
 /* mount_common rollback also passes MNT_FORCE and ignores our return.
  * FORCECLOSE drains vnode iocounts and reclaims fsnodes before freeing rm.
  * Never hold rm_lock across vflush (reclaim takes it). */
 if (rm == NULL) return 0;
 error = vflush(mp, NULLVP, (mntflags & MNT_FORCE) ? FORCECLOSE : 0);
 if (error) return error;
 lck_mtx_lock(&rm->rm_lock);
 assert(rm->rm_root->rn_vp == NULLVP);
 for (unsigned i = 0; i < RAMFS_MAX_LINKS; i++)
  assert(!rm->rm_slots[i].rn_pending && rm->rm_slots[i].rn_vp == NULLVP);
 lck_mtx_unlock(&rm->rm_lock);
 vfs_setfsprivate(mp, NULL);
 lck_mtx_destroy(&rm->rm_lock, &ramfs_lck_grp);
 kfree_type(struct ramfs_mount, struct ramfs_node, RAMFS_MAX_LINKS, rm);
 lck_mtx_lock(&ramfs_mount_gate);
 ramfs_mount_claimed = false;
 lck_mtx_unlock(&ramfs_mount_gate);
 return 0;
}
''')
parts.append(fn('ramfs_root'))
parts.append('''
static int
ramfs_vfs_getattr(mount_t mp, struct vfs_attr *vap, __unused vfs_context_t ctx)
{
 struct ramfs_mount *rm = RAMFS_MP(mp);
 uint32_t nodes;
 lck_mtx_lock(&rm->rm_lock);
 nodes = rm->rm_nodes;
 lck_mtx_unlock(&rm->rm_lock);
 VATTR_INIT((struct vnode_attr *)0); /* removed by derivation below */
 VFSATTR_RETURN(vap, f_objcount, nodes);
 VFSATTR_RETURN(vap, f_bsize, PAGE_SIZE);
 VFSATTR_RETURN(vap, f_iosize, PAGE_SIZE);
 VFSATTR_RETURN(vap, f_blocks, 0);
 VFSATTR_RETURN(vap, f_bfree, 0);
 VFSATTR_RETURN(vap, f_bavail, 0);
 VFSATTR_RETURN(vap, f_bused, 0);
 VFSATTR_RETURN(vap, f_files, RAMFS_MAX_LINKS + 1);
 VFSATTR_RETURN(vap, f_ffree, RAMFS_MAX_LINKS + 1 - nodes);
 VFSATTR_RETURN(vap, f_dircount, 1);
 VFSATTR_RETURN(vap, f_maxobjcount, RAMFS_MAX_LINKS + 1);
 if (VFSATTR_IS_ACTIVE(vap, f_capabilities)) {
  bzero(&vap->f_capabilities, sizeof(vap->f_capabilities));
  vap->f_capabilities.capabilities[VOL_CAPABILITIES_FORMAT] =
   VOL_CAP_FMT_SYMBOLICLINKS | VOL_CAP_FMT_CASE_SENSITIVE | VOL_CAP_FMT_CASE_PRESERVING;
  vap->f_capabilities.valid[VOL_CAPABILITIES_FORMAT] =
   VOL_CAP_FMT_SYMBOLICLINKS | VOL_CAP_FMT_CASE_SENSITIVE | VOL_CAP_FMT_CASE_PRESERVING |
   VOL_CAP_FMT_HARDLINKS | VOL_CAP_FMT_SPARSE_FILES | VOL_CAP_FMT_PERSISTENTOBJECTIDS;
  vap->f_capabilities.valid[VOL_CAPABILITIES_INTERFACES] =
   VOL_CAP_INT_EXTENDED_ATTR | VOL_CAP_INT_EXTENDED_SECURITY;
  VFSATTR_SET_SUPPORTED(vap, f_capabilities);
 }
 return 0;
}
'''.replace(' VATTR_INIT((struct vnode_attr *)0); /* removed by derivation below */'+chr(10),''))
parts.extend([fn('ramfs_sync'), fn('ramfs_init')])
parts.append('''
struct vfsops ramfs_vfsops = {
 .vfs_mount = ramfs_mount, .vfs_unmount = ramfs_unmount,
 .vfs_root = ramfs_root, .vfs_getattr = ramfs_vfs_getattr,
 .vfs_sync = ramfs_sync, .vfs_init = ramfs_init
};
''')
text=parts[0] + chr(10) + chr(10).join(parts[1:]).replace('ramfs_', 'tzramfs_').replace('RAMFS_', 'TZRAMFS_')
# Check every dependency and prepare outputs before modifying any local file.
assert text.startswith(take(1,23))
license_path=REF.parents[5]/'LICENSE'
license_bytes=license_path.read_bytes()
assert hashlib.sha256(license_bytes).hexdigest() == 'e5881019d8766c1e88a5fe1dbca4ba40c78011d41fcb18f6e9f50df60182685b', 'reference license changed'
provenance = f"""Reference: {REF_NAME}
Reference SHA256: {hashlib.sha256(REF.read_bytes()).hexdigest()}
Reference lines: {len(src.splitlines())}
Repository LICENSE SHA256: {hashlib.sha256(license_bytes).hexdigest()}
Derivative generated by derive.py on 2026-11-14.
Retained reference functions: touch, dir_find/add/remove, vget_locked, lookup, remove, open, close, getattr, readlink, ioctl, readdir, root, sync, init; restricted modifications explicit in derive.py.
Reference has descriptive opening comment but no per-file copyright/SPDX notice. Root LICENSE copied byte-for-byte. Distribution applicability requires independent provenance review; no claim of newly granted rights.
"""
outputs = {'tzramfs.c': text.encode(), 'LICENSE.reference': license_bytes, 'PROVENANCE.txt': provenance.encode()}
changed = [name for name, data in outputs.items() if not (OUT/name).exists() or (OUT/name).read_bytes() != data]
if args.write:
    for name in changed:
        (OUT/name).write_bytes(outputs[name])
    print('UPDATED ' + ', '.join(changed) if changed else 'UNCHANGED')
else:
    if changed:
        raise SystemExit('MISMATCH: ' + ', '.join(changed) + '; review then use --write')
    print('CHECK OK')
print('source SHA256', hashlib.sha256(outputs['tzramfs.c']).hexdigest())
