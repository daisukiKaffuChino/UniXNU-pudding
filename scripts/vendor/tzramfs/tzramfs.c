/*
 * ramfs: a read-write filesystem that lives entirely in kernel memory.
 *
 * The open-source kernel has no writable filesystem of its own, and the
 * bring-up system has no storage driver, so /private/var and /tmp are kept
 * here. Everything is lost at shutdown.
 *
 * Nodes (files, directories, symlinks, socket names) are plain kernel
 * structures; a directory is a list of (name, node) entries, so hard links
 * are just two entries naming one node. File contents are kept in
 * individually allocated pages hanging off the node. That copy is the truth:
 * read() and write() go straight to it, and the page cache is used only for
 * mmap, with page-in and page-out copying between the two. After a write(),
 * the pages of the page cache that hold what was written are brought up to
 * date in place (ramfs_refresh_cache()).
 *
 * One mutex per mount guards all of it. It is never held while user memory
 * is touched (a fault there could come back to this filesystem as a
 * page-in): data moves through a bounce buffer instead.
 *
 * A node lives while it is named by a directory or has a vnode; after the
 * last unlink it is freed when its vnode is reclaimed.
 */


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

#define TZRAMFS_MAX_NAME 255
#define TZRAMFS_MAX_TARGET 1024
#define TZRAMFS_MAX_LINKS 16
#define TZRAMFS_ROOT_INO 2
#define TZRAMFS_N_CREATING 1u
#define TZRAMFS_N_WANTED 2u
#define TZRAMFS_FSTYPE "pudding_tzram"
#define TZRAMFS_MOUNTPOINT "/private/var/db/timezone"

struct tzramfs_mount;
struct tzramfs_node;
struct tzramfs_dirent {
 TAILQ_ENTRY(tzramfs_dirent) rd_link;
 struct tzramfs_node *rd_node;
 char rd_name[TZRAMFS_MAX_NAME + 1];
 uint32_t rd_namelen;
};
struct tzramfs_node {
 struct tzramfs_mount *rn_mount;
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
 struct tzramfs_node *rn_parent;
 TAILQ_HEAD(, tzramfs_dirent) rn_entries;
 uint32_t rn_nentries;
 /* A reserved slot includes node, name, entry and target capacity, even
  * while pending or unlinked with an outstanding vnode. */
 bool rn_reserved, rn_pending;
 struct tzramfs_dirent rn_entry;
 char rn_target[TZRAMFS_MAX_TARGET + 1];
};
struct tzramfs_mount {
 mount_t rm_mp;
 lck_mtx_t rm_lock;
 struct tzramfs_node *rm_root;
 uint64_t rm_next_ino;
 uint32_t rm_nodes;
 struct tzramfs_node rm_root_storage;
 struct tzramfs_node rm_slots[]; /* allocated once, exactly TZRAMFS_MAX_LINKS */
};
#define TZRAMFS_MP(mp) ((struct tzramfs_mount *)vfs_fsprivate(mp))
#define TZRAMFS_NODE(vp) ((struct tzramfs_node *)vnode_fsnode(vp))
static LCK_GRP_DECLARE(tzramfs_lck_grp, TZRAMFS_FSTYPE);
static LCK_MTX_DECLARE(tzramfs_mount_gate, &tzramfs_lck_grp);
static bool tzramfs_mount_claimed;
extern int (**tzramfs_vnodeop_p)(void *);

static void
tzramfs_node_init(struct tzramfs_node *node, struct tzramfs_mount *rm, enum vtype type)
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
tzramfs_node_free(struct tzramfs_node *node)
{
 assert(node->rn_reserved && node->rn_vp == NULLVP);
 assert(node->rn_nlink == 0 && !(node->rn_state & TZRAMFS_N_CREATING));
 assert(node != node->rn_mount->rm_root);
 node->rn_mount->rm_nodes--;
 bzero(node, sizeof(*node));
}

static void
tzramfs_touch(struct tzramfs_node *node, bool modified)
{
	struct timespec now;

	nanotime(&now);
	node->rn_ctime = now;
	if (modified) {
		node->rn_mtime = now;
	}
}


static struct tzramfs_dirent *
tzramfs_dir_find(struct tzramfs_node *dir, const char *name, size_t len)
{
	struct tzramfs_dirent *de;

	TAILQ_FOREACH(de, &dir->rn_entries, rd_link) {
		if (de->rd_namelen == len && memcmp(de->rd_name, name, len) == 0) {
			return de;
		}
	}
	return NULL;
}


static void
tzramfs_dir_add(struct tzramfs_node *dir, struct tzramfs_dirent *de, struct tzramfs_node *node)
{
	de->rd_node = node;
	TAILQ_INSERT_TAIL(&dir->rn_entries, de, rd_link);
	dir->rn_nentries++;
	tzramfs_touch(dir, true);
}


static void
tzramfs_dir_remove(struct tzramfs_node *dir, struct tzramfs_dirent *de)
{
	TAILQ_REMOVE(&dir->rn_entries, de, rd_link);
	dir->rn_nentries--;
	tzramfs_touch(dir, true);
	/* Entry is inline in its charged node slot, retained through reclaim. */
}


/* Reference vnode acquisition protocol; CREATING excludes readers while
 * vnode_create installs rn_vp before mount-list publication (XNU contract). */
static int
tzramfs_vget_locked(struct tzramfs_mount *rm, struct tzramfs_node *node, vnode_t dvp, struct componentname *cnp, vnode_t *vpp)
{
	struct vnode_fsparam param;
	vnode_t vp;
	int error;

	if (node->rn_state & TZRAMFS_N_CREATING) {
		node->rn_state |= TZRAMFS_N_WANTED;
		msleep(node, &rm->rm_lock, PINOD | PDROP, "tzramfs_create", NULL);
		return EAGAIN;
	}
	if (node->rn_vp != NULLVP) {
		uint32_t vid = node->rn_vid;

		vp = node->rn_vp;
		lck_mtx_unlock(&rm->rm_lock);
		if (vnode_getwithvid(vp, vid) == 0) {
			*vpp = vp;
			return 0;
		}
		/* being reclaimed: give it a moment */
		tsleep(rm, PINOD, "tzramfs_reclaim", 1);
		return EAGAIN;
	}

	/* The CREATING mark keeps the node in place: nobody can unlink what they cannot get a vnode for. */
	node->rn_state |= TZRAMFS_N_CREATING;
	lck_mtx_unlock(&rm->rm_lock);

	bzero(&param, sizeof(param));
	param.vnfs_mp = rm->rm_mp;
	param.vnfs_vtype = node->rn_type;
	param.vnfs_str = TZRAMFS_FSTYPE;
	param.vnfs_dvp = dvp;
	param.vnfs_fsnode = node;
	param.vnfs_vops = tzramfs_vnodeop_p;
	param.vnfs_markroot = (node == rm->rm_root);
	param.vnfs_filesize = 0;
	param.vnfs_cnp = cnp;
	/* names change under rename and unlink at any time: keep them out of the name cache */
	param.vnfs_flags = VNFS_NOCACHE | VNFS_CANTCACHE;
	error = vnode_create(VNCREATE_FLAVOR, VCREATESIZE, &param, &node->rn_vp);
	vp = node->rn_vp;

	lck_mtx_lock(&rm->rm_lock);
	if (!error) {
		node->rn_vp = vp;
		node->rn_vid = vnode_vid(vp);
	}
	if (node->rn_state & TZRAMFS_N_WANTED) {
		wakeup(node);
	}
	node->rn_state &= ~(TZRAMFS_N_CREATING | TZRAMFS_N_WANTED);
	lck_mtx_unlock(&rm->rm_lock);

	if (!error) {
		*vpp = vp;
	}
	return error;
}


static int
tzramfs_lookup(struct vnop_lookup_args *ap)
{
	vnode_t dvp = ap->a_dvp;
	struct componentname *cnp = ap->a_cnp;
	struct tzramfs_node *dir = TZRAMFS_NODE(dvp);
	struct tzramfs_mount *rm = dir->rn_mount;
	int error;

	*ap->a_vpp = NULLVP;
	if (dir->rn_type != VDIR) {
		return ENOTDIR;
	}
	if (cnp->cn_namelen == 1 && cnp->cn_nameptr[0] == '.') {
		error = vnode_get(dvp);
		if (!error) {
			*ap->a_vpp = dvp;
		}
		return error;
	}

	do {
		struct tzramfs_node *target;
		bool dotdot = (cnp->cn_flags & ISDOTDOT) != 0;

		lck_mtx_lock(&rm->rm_lock);
		if (dotdot) {
			target = dir->rn_parent;
		} else {
			struct tzramfs_dirent *de = tzramfs_dir_find(dir, cnp->cn_nameptr, (size_t)cnp->cn_namelen);

			target = de ? de->rd_node : NULL;
		}
		if (target == NULL) {
			lck_mtx_unlock(&rm->rm_lock);
			/* a name that may be created: tell VFS to go ahead (unless the directory itself is gone) */
			if (!dotdot && dir->rn_nlink != 0 && (cnp->cn_flags & ISLASTCN) &&
			    cnp->cn_nameiop == CREATE) {
				return EJUSTRETURN;
			}
			return ENOENT;
		}
		error = tzramfs_vget_locked(rm, target, dotdot ? NULLVP : dvp, dotdot ? NULL : cnp, ap->a_vpp);
	} while (error == EAGAIN);
	return error;
}



static int
tzramfs_mutable(struct tzramfs_mount *rm, vfs_context_t ctx)
{
 if (vfs_isrdonly(rm->rm_mp)) return EROFS;
 return vfs_context_suser(ctx);
}

static int
tzramfs_name_check(struct componentname *cnp)
{
 int n = cnp->cn_namelen;
 if (n <= 0) return EINVAL;
 if (n > TZRAMFS_MAX_NAME) return ENAMETOOLONG;
 if ((n == 1 && cnp->cn_nameptr[0] == '.') ||
     (n == 2 && !memcmp(cnp->cn_nameptr, "..", 2))) return EINVAL;
 for (int i = 0; i < n; i++)
  if (!cnp->cn_nameptr[i] || cnp->cn_nameptr[i] == '/') return EINVAL;
 return 0;
}

/* Derived from tzramfs_make: reserve before any vnode allocation, but do NOT
 * insert into the directory until vnode_create has succeeded. Lookup cannot
 * observe the pending node, so failed creation has no exposed rollback. */
static int
tzramfs_symlink(struct vnop_symlink_args *ap)
{
 struct tzramfs_node *dir = TZRAMFS_NODE(ap->a_dvp), *node;
 struct tzramfs_mount *rm = dir->rn_mount;
 struct componentname *cnp = ap->a_cnp;
 size_t len;
 int error;
 *ap->a_vpp = NULLVP;
 if (dir != rm->rm_root) return ENOTDIR;
 if ((error = tzramfs_mutable(rm, ap->a_context)) != 0) return error;
 if ((error = tzramfs_name_check(cnp)) != 0) return error;
 len = strnlen(ap->a_target, TZRAMFS_MAX_TARGET + 1);
 if (len > TZRAMFS_MAX_TARGET) return ENAMETOOLONG;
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
 if (tzramfs_dir_find(dir, cnp->cn_nameptr, cnp->cn_namelen)) {
  lck_mtx_unlock(&rm->rm_lock); return EEXIST;
 }
 node = NULL;
 for (unsigned i = 0; i < TZRAMFS_MAX_LINKS; i++) {
  struct tzramfs_node *n = &rm->rm_slots[i];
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
 tzramfs_node_init(node, rm, VLNK);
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
 error = tzramfs_vget_locked(rm, node, ap->a_dvp, cnp, ap->a_vpp);
 lck_mtx_lock(&rm->rm_lock);
 assert(node->rn_pending && node->rn_reserved);
 if (error) {
  tzramfs_node_free(node);
 } else {
  node->rn_pending = false;
  node->rn_nlink = 1;
  tzramfs_dir_add(dir, &node->rn_entry, node);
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

static int
tzramfs_remove(struct vnop_remove_args *ap)
{
	struct tzramfs_node *dir = TZRAMFS_NODE(ap->a_dvp);
	struct tzramfs_node *node = TZRAMFS_NODE(ap->a_vp);
	struct tzramfs_mount *rm = dir->rn_mount;
	struct tzramfs_dirent *de;

	int error = tzramfs_mutable(rm, ap->a_context);
	if (error) return error;
	if (dir != rm->rm_root || node->rn_mount != rm) return EXDEV;
	if (node->rn_type == VDIR) {
		return EPERM;
	}
	if ((ap->a_flags & VNODE_REMOVE_NODELETEBUSY) && vnode_isinuse(ap->a_vp, 0)) {
		return EBUSY;
	}
	lck_mtx_lock(&rm->rm_lock);
	de = tzramfs_dir_find(dir, ap->a_cnp->cn_nameptr, (size_t)ap->a_cnp->cn_namelen);
	if (de == NULL || de->rd_node != node) {
		lck_mtx_unlock(&rm->rm_lock);
		return ENOENT;
	}
	tzramfs_dir_remove(dir, de);
	node->rn_nlink--;
	tzramfs_touch(node, false);
	lck_mtx_unlock(&rm->rm_lock);
	/* with no links left the node goes away when its vnode does: see tzramfs_inactive() */
	return 0;
}


static int
tzramfs_open(__unused struct vnop_open_args *ap)
{
	return 0;
}


static int
tzramfs_close(__unused struct vnop_close_args *ap)
{
	return 0;
}


static int
tzramfs_readlink(struct vnop_readlink_args *ap)
{
	struct tzramfs_node *node = TZRAMFS_NODE(ap->a_vp);

	if (node->rn_type != VLNK) {
		return EINVAL;
	}
	/* a symlink never changes after it is made */
	return uiomove(node->rn_target, (int)node->rn_size, ap->a_uio);
}


static int
tzramfs_ioctl(__unused struct vnop_ioctl_args *ap)
{
	return ENOTTY;
}


static int
tzramfs_getattr(struct vnop_getattr_args *ap)
{
	vnode_t vp = ap->a_vp;
	struct vnode_attr *vap = ap->a_vap;
	struct tzramfs_node *node = TZRAMFS_NODE(vp);
	struct tzramfs_mount *rm = node->rn_mount;
	uint64_t size, alloc;

	lck_mtx_lock(&rm->rm_lock);
	size = node->rn_type == VDIR ? (uint64_t)(node->rn_nentries + 2) * 32 : node->rn_size;
	alloc = 0;

	VATTR_RETURN(vap, va_rdev, 0);
	VATTR_RETURN(vap, va_nlink, node->rn_nlink);
	VATTR_RETURN(vap, va_total_size, size);
	VATTR_RETURN(vap, va_total_alloc, alloc);
	VATTR_RETURN(vap, va_data_size, size);
	VATTR_RETURN(vap, va_data_alloc, alloc);
	VATTR_RETURN(vap, va_iosize, PAGE_SIZE);
	VATTR_RETURN(vap, va_uid, node->rn_uid);
	VATTR_RETURN(vap, va_gid, node->rn_gid);
	VATTR_RETURN(vap, va_mode, node->rn_mode);
	VATTR_RETURN(vap, va_flags, node->rn_bsdflags);
	VATTR_RETURN(vap, va_create_time, node->rn_btime);
	VATTR_RETURN(vap, va_access_time, node->rn_atime);
	VATTR_RETURN(vap, va_modify_time, node->rn_mtime);
	VATTR_RETURN(vap, va_change_time, node->rn_ctime);
	VATTR_RETURN(vap, va_fileid, node->rn_ino);
	VATTR_RETURN(vap, va_linkid, node->rn_ino);
	VATTR_RETURN(vap, va_fsid, vfs_statfs(vnode_mount(vp))->f_fsid.val[0]);
	VATTR_RETURN(vap, va_filerev, 0);
	VATTR_RETURN(vap, va_gen, 0);
	if (node->rn_type == VDIR && node->rn_parent != NULL) {
		VATTR_RETURN(vap, va_parentid, node->rn_parent->rn_ino);
		/*
		 * And its name, from its entry in the parent: what the kernel asks for to make a path out of a
		 * number alone (fsgetpath() of a vnode vfs_vget made, which has no name of its own).
		 */
		if (VATTR_IS_ACTIVE(vap, va_name) && vap->va_name != NULL && node != rm->rm_root) {
			struct tzramfs_dirent *de;

			TAILQ_FOREACH(de, &node->rn_parent->rn_entries, rd_link) {
				if (de->rd_node == node) {
					strlcpy(vap->va_name, de->rd_name, MAXPATHLEN);
					VATTR_SET_SUPPORTED(vap, va_name);
					break;
				}
			}
		}
	}
	lck_mtx_unlock(&rm->rm_lock);
	return 0;
}


static int
tzramfs_readdir(struct vnop_readdir_args *ap)
{
#define TZRAMFS_DIRSIZ(namlen)    ((sizeof(struct dirent) - (MAXNAMLEN + 1)) + (((namlen) + 1 + 3) & ~3))
	vnode_t vp = ap->a_vp;
	struct uio *uio = ap->a_uio;
	struct tzramfs_node *dir = TZRAMFS_NODE(vp);
	struct tzramfs_mount *rm = dir->rn_mount;
	struct tzramfs_dirent *de;
	off_t start = uio_offset(uio), pos = 0;
	size_t room = (size_t)MIN((user_ssize_t)1024, uio_resid(uio));
	size_t used = 0;
	uint32_t entry = 0;
	bool eof = false;
	int count = 0, error;
	char buf[1024];

	if (ap->a_flags & (VNODE_READDIR_EXTENDED | VNODE_READDIR_REQSEEKOFF)) {
		return EINVAL;
	}
	if (dir->rn_type != VDIR) {
		return ENOTDIR;
	}
	/* the entries are collected under the lock and copied out after it is dropped */
	if (start < 0 || uio_resid(uio) < 0) return EINVAL;

	lck_mtx_lock(&rm->rm_lock);
	de = TAILQ_FIRST(&dir->rn_entries);
	for (;; entry++) {
		struct dirent d;
		const char *name;

		bzero(&d, sizeof(d));
		if (entry == 0) {
			d.d_fileno = (ino_t)dir->rn_ino;
			d.d_type = DT_DIR;
			d.d_namlen = 1;
			name = ".";
		} else if (entry == 1) {
			d.d_fileno = (ino_t)(dir->rn_parent ? dir->rn_parent->rn_ino : dir->rn_ino);
			d.d_type = DT_DIR;
			d.d_namlen = 2;
			name = "..";
		} else {
			if (de == NULL) {
				eof = true;
				break;
			}
			d.d_fileno = (ino_t)de->rd_node->rn_ino;
			d.d_type = (uint8_t)IFTODT(VTTOIF(de->rd_node->rn_type));
			d.d_namlen = (uint8_t)de->rd_namelen;
			name = de->rd_name;
			de = TAILQ_NEXT(de, rd_link);
		}
		d.d_reclen = (uint16_t)TZRAMFS_DIRSIZ(d.d_namlen);
		if (pos >= start) {
			if (used + d.d_reclen > room) {
				break;
			}
			memcpy(d.d_name, name, d.d_namlen);
			memcpy(buf + used, &d, d.d_reclen);
			used += d.d_reclen;
			count++;
		}
		pos += d.d_reclen;
	}
	lck_mtx_unlock(&rm->rm_lock);

	error = used ? uiomove(buf, (int)used, uio) : (eof ? 0 : EINVAL);

	if (!error) {
		uio_setoffset(uio, pos);
		if (ap->a_eofflag) {
			*ap->a_eofflag = eof;
		}
		if (ap->a_numdirent) {
			*ap->a_numdirent = count;
		}
	}
	return error;
#undef TZRAMFS_DIRSIZ
}



static int
tzramfs_inactive(struct vnop_inactive_args *ap)
{
 struct tzramfs_node *node = TZRAMFS_NODE(ap->a_vp);
 struct tzramfs_mount *rm = node->rn_mount;
 bool recycle;
 lck_mtx_lock(&rm->rm_lock);
 recycle = node->rn_nlink == 0 && !node->rn_pending;
 lck_mtx_unlock(&rm->rm_lock);
 if (recycle) vnode_recycle(ap->a_vp);
 return 0;
}

static int
tzramfs_reclaim(struct vnop_reclaim_args *ap)
{
 vnode_t vp = ap->a_vp;
 struct tzramfs_node *node = TZRAMFS_NODE(vp);
 struct tzramfs_mount *rm = node->rn_mount;
 /* Detach before making the slot reusable. No mutex around vnode APIs. */
 vnode_clearfsnode(vp);
 lck_mtx_lock(&rm->rm_lock);
 assert(node->rn_vp == vp && !node->rn_pending);
 node->rn_vp = NULLVP;
 node->rn_vid = 0;
 if (node->rn_nlink == 0 && node != rm->rm_root) tzramfs_node_free(node);
 wakeup(rm);
 lck_mtx_unlock(&rm->rm_lock);
 return 0;
}

/* VFS local authorization remains authoritative (no AUTHOPAQUE). This
 * additional access operation denies non-root namespace writes. */
static int
tzramfs_access(struct vnop_access_args *ap)
{
 struct tzramfs_node *node = TZRAMFS_NODE(ap->a_vp);
 if (ap->a_action & KAUTH_VNODE_GENERIC_WRITE_BITS)
  return tzramfs_mutable(node->rn_mount, ap->a_context);
 return 0;
}

static int tzramfs_unsupported(__unused void *ap) { return ENOTSUP; }

#define VOPFUNC int (*)(void *)
int (**tzramfs_vnodeop_p)(void *);
const struct vnodeopv_entry_desc tzramfs_vnodeop_entries[] = {

 { &vnop_default_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_lookup_desc, (VOPFUNC)tzramfs_lookup },

 { &vnop_access_desc, (VOPFUNC)tzramfs_access },

 { &vnop_open_desc, (VOPFUNC)tzramfs_open },

 { &vnop_close_desc, (VOPFUNC)tzramfs_close },

 { &vnop_getattr_desc, (VOPFUNC)tzramfs_getattr },

 { &vnop_symlink_desc, (VOPFUNC)tzramfs_symlink },

 { &vnop_remove_desc, (VOPFUNC)tzramfs_remove },

 { &vnop_readlink_desc, (VOPFUNC)tzramfs_readlink },

 { &vnop_readdir_desc, (VOPFUNC)tzramfs_readdir },

 { &vnop_inactive_desc, (VOPFUNC)tzramfs_inactive },

 { &vnop_reclaim_desc, (VOPFUNC)tzramfs_reclaim },

 { &vnop_ioctl_desc, (VOPFUNC)tzramfs_ioctl },

 { &vnop_create_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_mknod_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_setattr_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_read_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_write_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_link_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_rename_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_mkdir_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_rmdir_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_mmap_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_mnomap_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_pagein_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_pageout_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_getxattr_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_setxattr_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_removexattr_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_listxattr_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_allocate_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_blktooff_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_offtoblk_desc, (VOPFUNC)tzramfs_unsupported },

 { &vnop_fsync_desc, (VOPFUNC)nop_fsync },
 { NULL, NULL }
};
const struct vnodeopv_desc tzramfs_vnodeop_opv_desc = {
 .opv_desc_vector_p = &tzramfs_vnodeop_p, .opv_desc_ops = tzramfs_vnodeop_entries
};

/* Check the covered vnode in the global, non-firmlink namespace.
 * This checks location, not immutable identity: trusted prelaunch integration
 * must hold and verify the inventoried lower vnode through kernel_mount. */
static int
tzramfs_mount(mount_t mp, __unused vnode_t devvp, user_addr_t data, vfs_context_t ctx)
{
 struct tzramfs_mount *rm;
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
 if (strcmp(path, TZRAMFS_MOUNTPOINT)) return EPERM;
 lck_mtx_lock(&tzramfs_mount_gate);
 if (tzramfs_mount_claimed) {
  lck_mtx_unlock(&tzramfs_mount_gate); return EBUSY;
 }
 tzramfs_mount_claimed = true;
 lck_mtx_unlock(&tzramfs_mount_gate);
 rm = kalloc_type(struct tzramfs_mount, struct tzramfs_node, TZRAMFS_MAX_LINKS, Z_WAITOK | Z_ZERO);
 if (rm == NULL) {
  lck_mtx_lock(&tzramfs_mount_gate);
  tzramfs_mount_claimed = false;
  lck_mtx_unlock(&tzramfs_mount_gate);
  return ENOMEM;
 }
 lck_mtx_init(&rm->rm_lock, &tzramfs_lck_grp, LCK_ATTR_NULL);
 rm->rm_mp = mp;
 rm->rm_next_ino = TZRAMFS_ROOT_INO + 1;
 rm->rm_root = &rm->rm_root_storage;
 tzramfs_node_init(rm->rm_root, rm, VDIR);
 rm->rm_root->rn_ino = TZRAMFS_ROOT_INO;
 rm->rm_root->rn_nlink = 2;
 rm->rm_root->rn_parent = rm->rm_root;
 rm->rm_nodes = 1;
 vfs_setfsprivate(mp, rm);
 vfs_setlocklocal(mp);
 vfs_getnewfsid(mp);
 sp = vfs_statfs(mp);
 sp->f_bsize = sp->f_iosize = PAGE_SIZE;
 sp->f_blocks = sp->f_bfree = sp->f_bavail = sp->f_bused = 0;
 sp->f_files = TZRAMFS_MAX_LINKS + 1;
 sp->f_ffree = TZRAMFS_MAX_LINKS;
 strlcpy(sp->f_mntfromname, TZRAMFS_FSTYPE, sizeof(sp->f_mntfromname));
 return 0;
}

static int
tzramfs_unmount(mount_t mp, int mntflags, __unused vfs_context_t ctx)
{
 struct tzramfs_mount *rm = TZRAMFS_MP(mp);
 int error;
 /* mount_common rollback also passes MNT_FORCE and ignores our return.
  * FORCECLOSE drains vnode iocounts and reclaims fsnodes before freeing rm.
  * Never hold rm_lock across vflush (reclaim takes it). */
 if (rm == NULL) return 0;
 error = vflush(mp, NULLVP, (mntflags & MNT_FORCE) ? FORCECLOSE : 0);
 if (error) return error;
 lck_mtx_lock(&rm->rm_lock);
 assert(rm->rm_root->rn_vp == NULLVP);
 for (unsigned i = 0; i < TZRAMFS_MAX_LINKS; i++)
  assert(!rm->rm_slots[i].rn_pending && rm->rm_slots[i].rn_vp == NULLVP);
 lck_mtx_unlock(&rm->rm_lock);
 vfs_setfsprivate(mp, NULL);
 lck_mtx_destroy(&rm->rm_lock, &tzramfs_lck_grp);
 kfree_type(struct tzramfs_mount, struct tzramfs_node, TZRAMFS_MAX_LINKS, rm);
 lck_mtx_lock(&tzramfs_mount_gate);
 tzramfs_mount_claimed = false;
 lck_mtx_unlock(&tzramfs_mount_gate);
 return 0;
}

static int
tzramfs_root(mount_t mp, vnode_t *vpp, __unused vfs_context_t ctx)
{
	struct tzramfs_mount *rm = TZRAMFS_MP(mp);
	int error;

	do {
		lck_mtx_lock(&rm->rm_lock);
		error = tzramfs_vget_locked(rm, rm->rm_root, NULLVP, NULL, vpp);
	} while (error == EAGAIN);
	return error;
}



static int
tzramfs_vfs_getattr(mount_t mp, struct vfs_attr *vap, __unused vfs_context_t ctx)
{
 struct tzramfs_mount *rm = TZRAMFS_MP(mp);
 uint32_t nodes;
 lck_mtx_lock(&rm->rm_lock);
 nodes = rm->rm_nodes;
 lck_mtx_unlock(&rm->rm_lock);
 VFSATTR_RETURN(vap, f_objcount, nodes);
 VFSATTR_RETURN(vap, f_bsize, PAGE_SIZE);
 VFSATTR_RETURN(vap, f_iosize, PAGE_SIZE);
 VFSATTR_RETURN(vap, f_blocks, 0);
 VFSATTR_RETURN(vap, f_bfree, 0);
 VFSATTR_RETURN(vap, f_bavail, 0);
 VFSATTR_RETURN(vap, f_bused, 0);
 VFSATTR_RETURN(vap, f_files, TZRAMFS_MAX_LINKS + 1);
 VFSATTR_RETURN(vap, f_ffree, TZRAMFS_MAX_LINKS + 1 - nodes);
 VFSATTR_RETURN(vap, f_dircount, 1);
 VFSATTR_RETURN(vap, f_maxobjcount, TZRAMFS_MAX_LINKS + 1);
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

static int
tzramfs_sync(__unused mount_t mp, __unused int waitfor, __unused vfs_context_t ctx)
{
	return 0;
}


static int
tzramfs_init(__unused struct vfsconf *vfsc)
{
	return 0;
}



struct vfsops tzramfs_vfsops = {
 .vfs_mount = tzramfs_mount, .vfs_unmount = tzramfs_unmount,
 .vfs_root = tzramfs_root, .vfs_getattr = tzramfs_vfs_getattr,
 .vfs_sync = tzramfs_sync, .vfs_init = tzramfs_init
};
