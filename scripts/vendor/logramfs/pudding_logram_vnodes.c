/* Scoped vnode operations. The VFS/mount owner is intentionally not wired. */
#include "pudding_logram_file.h"
#include "pudding_logram_namespace.h"

#include <kern/assert.h>
#include <kern/kalloc.h>
#include <libkern/libkern.h>
#include <mach/vm_param.h>
#include <sys/dirent.h>
#include <sys/errno.h>
#include <sys/mount_internal.h>
#include <sys/namei.h>
#include <sys/stat.h>
#include <sys/systm.h>
#include <sys/vnode_internal.h>

#define LOGRAM_NAME "pudding_logram"
#define ROOT_INO 2u

struct logram_mount;
struct logram_node {
    struct logram_mount *mount;
    struct pudding_logram_id id;
    vnode_t vp;
    uint32_t vid;
    bool materializing;
    bool file_ready;
    enum vtype type;
    uid_t uid;
    gid_t gid;
    mode_t mode;
    struct timespec birth, atime, mtime, ctime;
    struct pudding_logram_file file;
};
struct logram_mount {
    mount_t mp;
    lck_mtx_t lock;
    struct pudding_logram_namespace ns;
    struct logram_node root, leaves[PUDDING_LOGRAM_SLOTS];
};

static LCK_GRP_DECLARE(logram_vnode_locks, LOGRAM_NAME);
int (**pudding_logram_vnodeop_p)(void *);
int pudding_logram_vnodes_init(mount_t, enum pudding_logram_scope);
int pudding_logram_vnodes_dispose(mount_t);
int pudding_logram_vnodes_root(mount_t, vnode_t *, vfs_context_t);

static struct logram_node *
node_of(vnode_t vp)
{
    return vnode_fsnode(vp);
}

static void
node_init(struct logram_mount *m, struct logram_node *node, struct pudding_logram_id id,
    enum vtype type, uid_t uid, gid_t gid, mode_t mode)
{
    *node = (struct logram_node){.mount=m, .id=id, .type=type, .uid=uid, .gid=gid, .mode=mode};
    nanotime(&node->birth);
    node->atime = node->mtime = node->ctime = node->birth;
}

/* An unpublished mount or a mount whose callers have been excluded by VFS.
 * Upcoming registration must validate the covered vnode and empty lower dir
 * before invoking init, and complete native vflush before invoking dispose. */
int
pudding_logram_vnodes_init(mount_t mp, enum pudding_logram_scope scope)
{
    if (vfs_fsprivate(mp) || (scope != LOGRAM_FILES && scope != LOGRAM_SOCKETS)) return EINVAL;
    struct logram_mount *m = kalloc_type(struct logram_mount, Z_WAITOK | Z_ZERO);
    if (!m) return ENOMEM;
    m->mp = mp;
    (void)pudding_logram_ns_init(&m->ns, scope);
    lck_mtx_init(&m->lock, &logram_vnode_locks, LCK_ATTR_NULL);
    node_init(m, &m->root, (struct pudding_logram_id){.inode=ROOT_INO}, VDIR, 0,
        scope == LOGRAM_FILES ? 0 : 1, scope == LOGRAM_FILES ? 0755 : 0775);
    vfs_setfsprivate(mp, m);
    return 0;
}

int
pudding_logram_vnodes_dispose(mount_t mp)
{
    struct logram_mount *m = vfs_fsprivate(mp);
    if (!m) return 0;
    if (m->root.vp || m->root.materializing) return EBUSY;
    for (unsigned i = 0; i < PUDDING_LOGRAM_SLOTS; ++i) {
        struct logram_node *node = &m->leaves[i];
        enum pudding_logram_phase phase = m->ns.slots[i].phase;
        if (node->vp || node->materializing || phase == LOGRAM_PENDING || phase == LOGRAM_RETIRING) return EBUSY;
    }
    vfs_setfsprivate(mp, NULL);
    for (unsigned i = 0; i < PUDDING_LOGRAM_SLOTS; ++i) {
        if (m->leaves[i].file_ready) pudding_logram_file_destroy(&m->leaves[i].file);
    }
    lck_mtx_destroy(&m->lock, &logram_vnode_locks);
    kfree_type(struct logram_mount, m);
    return 0;
}

/* Entry consumes the lock even on error. On vnode_create success the returned
 * iocount prevents reclaim until our caller puts it. The weak vp/vid may only
 * be used after vnode_getwithvid. A failed acquisition restarts name lookup. */
static int
vget_locked(struct logram_node *node, vnode_t parent, struct componentname *cnp, vnode_t *result)
{
    struct logram_mount *m = node->mount;
    if (node->materializing) {
        (void)msleep(m, &m->lock, PINOD | PDROP, "pdlogram-vget", NULL);
        return EAGAIN;
    }
    if (node->vp) {
        vnode_t vp = node->vp;
        uint32_t vid = node->vid;
        lck_mtx_unlock(&m->lock);
        if (vnode_getwithvid(vp, vid)) {
            (void)tsleep(m, PINOD, "pdlogram-reclaim", 1);
            return EAGAIN;
        }
        *result = vp;
        return 0;
    }
    node->materializing = true;
    lck_mtx_unlock(&m->lock);
    struct vnode_fsparam params = {
        .vnfs_mp=m->mp, .vnfs_vtype=node->type, .vnfs_str=LOGRAM_NAME,
        .vnfs_dvp=parent, .vnfs_fsnode=node, .vnfs_vops=pudding_logram_vnodeop_p,
        .vnfs_markroot=node == &m->root,
        .vnfs_filesize=node->type == VREG ? (off_t)pudding_logram_file_size(&node->file) : 0,
        .vnfs_cnp=cnp, .vnfs_flags=VNFS_NOCACHE | VNFS_CANTCACHE,
    };
    vnode_t vp = NULLVP;
    int error = vnode_create(VNCREATE_FLAVOR, VCREATESIZE, &params, &vp);
    if (!error && node->type == VREG) vnode_setnocache(vp);
    lck_mtx_lock(&m->lock);
    if (!error) {
        node->vp = vp;
        node->vid = vnode_vid(vp);
        *result = vp;
    }
    node->materializing = false;
    wakeup(m);
    lck_mtx_unlock(&m->lock);
    return error;
}

int
pudding_logram_vnodes_root(mount_t mp, vnode_t *result, __unused vfs_context_t ctx)
{
    struct logram_mount *m = vfs_fsprivate(mp);
    if (!m) return ENXIO;
    int error;
    do {
        lck_mtx_lock(&m->lock);
        error = vget_locked(&m->root, NULLVP, NULL, result);
    } while (error == EAGAIN);
    return error;
}

static int
key(struct logram_mount *m, struct componentname *cn, enum pudding_logram_name *name)
{
    if (cn->cn_namelen <= 0) return EINVAL;
    return pudding_logram_ns_name(&m->ns, cn->cn_nameptr, (size_t)cn->cn_namelen, name);
}

static int
logram_lookup(struct vnop_lookup_args *ap)
{
    struct logram_node *dir = node_of(ap->a_dvp);
    struct logram_mount *m = dir->mount;
    struct componentname *cn = ap->a_cnp;
    *ap->a_vpp = NULLVP;
    cn->cn_flags &= ~MAKEENTRY;
    if (dir != &m->root) return ENOTDIR;
    if ((cn->cn_flags & ISDOTDOT) || (cn->cn_namelen == 1 && cn->cn_nameptr[0] == '.')) {
        int error = vnode_get(ap->a_dvp);
        if (!error) *ap->a_vpp = ap->a_dvp;
        return error;
    }
    enum pudding_logram_name name;
    int error = key(m, cn, &name);
    if (error) return error;
    struct pudding_logram_id id;
    do {
        lck_mtx_lock(&m->lock);
        error = pudding_logram_ns_lookup(&m->ns, name, &id);
        if (error == EAGAIN) {
            (void)msleep(m, &m->lock, PINOD | PDROP, "pdlogram-pending", NULL);
            continue;
        }
        if (error) {
            lck_mtx_unlock(&m->lock);
            if (error == ENOENT && (cn->cn_flags & ISLASTCN) &&
                (cn->cn_nameiop == CREATE || cn->cn_nameiop == RENAME)) return EJUSTRETURN;
            return error;
        }
        error = vget_locked(&m->leaves[id.slot], ap->a_dvp, cn, ap->a_vpp);
    } while (error == EAGAIN);
    return error;
}

/* Reserved RETIRING slot must remain unavailable until allocation is freed. */
static void
finish_leaf(struct logram_node *node)
{
    struct logram_mount *m = node->mount;
    struct pudding_logram_id id = node->id;
    if (node->file_ready) pudding_logram_file_destroy(&node->file);
    lck_mtx_lock(&m->lock);
    int error = pudding_logram_ns_finish(&m->ns, id);
    assert(!error);
    if (!error) *node = (struct logram_node){0};
    wakeup(m);
    lck_mtx_unlock(&m->lock);
}

static int
logram_make(vnode_t dvp, vnode_t *vpp, struct componentname *cn, struct vnode_attr *va, enum vtype type)
{
    struct logram_node *dir = node_of(dvp);
    struct logram_mount *m = dir->mount;
    *vpp = NULLVP;
    if (dir != &m->root) return ENOTDIR;
    if (vfs_isrdonly(m->mp)) return EROFS;
    if (!VATTR_IS_ACTIVE(va, va_type) || va->va_type != type) return ENOTSUP;
    if ((VATTR_IS_ACTIVE(va, va_flags) && va->va_flags != 0) ||
        (VATTR_IS_ACTIVE(va, va_data_size) && va->va_data_size != 0) ||
        (VATTR_IS_ACTIVE(va, va_acl) && va->va_acl != NULL)) return ENOTSUP;
    enum pudding_logram_name name;
    int error = key(m, cn, &name);
    if (error) return error;
    struct pudding_logram_id id;
    lck_mtx_lock(&m->lock);
    do {
        error = pudding_logram_ns_reserve(&m->ns, name, type == VREG ? LOGRAM_REGULAR : LOGRAM_SOCKET, &id);
        if (error == EAGAIN) (void)msleep(m, &m->lock, PINOD, "pdlogram-create", NULL);
    } while (error == EAGAIN);
    if (error) {
        lck_mtx_unlock(&m->lock);
        return error;
    }
    struct logram_node *node = &m->leaves[id.slot];
    node_init(m, node, id, type,
        VATTR_IS_ACTIVE(va, va_uid) ? va->va_uid : dir->uid,
        VATTR_IS_ACTIVE(va, va_gid) ? va->va_gid : dir->gid,
        (mode_t)(VATTR_IS_ACTIVE(va, va_mode) ? (va->va_mode & ACCESSPERMS) : 0600));
    lck_mtx_unlock(&m->lock);
    if (type == VREG) {
        error = pudding_logram_file_init(&node->file);
        node->file_ready = !error;
    }
    if (!error) {
        lck_mtx_lock(&m->lock);
        error = vget_locked(node, dvp, cn, vpp);
    }
    lck_mtx_lock(&m->lock);
    int invariant = error ? pudding_logram_ns_retire(&m->ns, id) : pudding_logram_ns_publish(&m->ns, id);
    assert(!invariant);
    wakeup(m);
    lck_mtx_unlock(&m->lock);
    if (error) {
        finish_leaf(node);
    } else {
        VATTR_SET_SUPPORTED(va, va_type);
        VATTR_SET_SUPPORTED(va, va_mode);
        VATTR_SET_SUPPORTED(va, va_uid);
        VATTR_SET_SUPPORTED(va, va_gid);
        VATTR_SET_SUPPORTED(va, va_flags);
        cache_purge_negatives(dvp);
    }
    return error;
}

static int logram_create(struct vnop_create_args *ap) { return logram_make(ap->a_dvp, ap->a_vpp, ap->a_cnp, ap->a_vap, VREG); }
static int logram_mknod(struct vnop_mknod_args *ap) { return logram_make(ap->a_dvp, ap->a_vpp, ap->a_cnp, ap->a_vap, VSOCK); }

static int
logram_remove(struct vnop_remove_args *ap)
{
    struct logram_node *dir = node_of(ap->a_dvp), *leaf = node_of(ap->a_vp);
    struct logram_mount *m = dir->mount;
    if (dir != &m->root || leaf->mount != m) return EXDEV;
    if (vfs_isrdonly(m->mp)) return EROFS;
    if (leaf->type == VDIR) return EISDIR;
    if ((ap->a_flags & VNODE_REMOVE_NODELETEBUSY) && vnode_isinuse(ap->a_vp, 0)) return EBUSY;
    enum pudding_logram_name name;
    int error = key(m, ap->a_cnp, &name);
    if (error) return error;
    lck_mtx_lock(&m->lock);
    error = pudding_logram_ns_unlink(&m->ns, name, leaf->id);
    if (!error) {
        nanotime(&leaf->ctime);
        dir->mtime = dir->ctime = leaf->ctime;
    }
    lck_mtx_unlock(&m->lock);
    if (!error) cache_purge(ap->a_vp);
    return error == ESTALE ? ENOENT : error;
}

static int
logram_rename(struct vnop_rename_args *ap)
{
    struct logram_node *dir = node_of(ap->a_fdvp);
    struct logram_node *source = node_of(ap->a_fvp);
    struct logram_node *target = ap->a_tvp ? node_of(ap->a_tvp) : NULL;
    struct logram_mount *m = dir->mount;
    if (ap->a_fdvp != ap->a_tdvp || dir != &m->root || source->mount != m || (target && target->mount != m)) return EXDEV;
    if (vfs_isrdonly(m->mp)) return EROFS;
    if (source->type != VREG || (target && target->type != VREG)) return ENOTSUP;
    enum pudding_logram_name old_name, new_name;
    int error = key(m, ap->a_fcnp, &old_name);
    if (!error) error = key(m, ap->a_tcnp, &new_name);
    if (error) return error;
    lck_mtx_lock(&m->lock);
    error = pudding_logram_ns_rename(&m->ns, old_name, source->id, new_name,
        target ? target->id : (struct pudding_logram_id){0});
    if (!error && old_name != new_name) {
        nanotime(&source->ctime);
        dir->mtime = dir->ctime = source->ctime;
        if (target) target->ctime = source->ctime;
    }
    lck_mtx_unlock(&m->lock);
    if (!error && old_name != new_name) {
        cache_purge(ap->a_fvp);
        if (ap->a_tvp) cache_purge(ap->a_tvp);
        cache_purge_negatives(ap->a_tdvp);
    }
    /* Native rename retries a stale lookup via its bounded ERECYCLE retry. */
    return error == ESTALE || error == EAGAIN ? ERECYCLE : error;
}

static int
logram_inactive(struct vnop_inactive_args *ap)
{
    struct logram_node *node = node_of(ap->a_vp);
    struct logram_mount *m = node->mount;
    if (node == &m->root) return 0;
    lck_mtx_lock(&m->lock);
    bool recycle = m->ns.slots[node->id.slot].phase == LOGRAM_UNLINKED;
    lck_mtx_unlock(&m->lock);
    if (recycle) vnode_recycle(ap->a_vp);
    return 0;
}

static int
logram_reclaim(struct vnop_reclaim_args *ap)
{
    struct logram_node *node = node_of(ap->a_vp);
    struct logram_mount *m = node->mount;
    vnode_clearfsnode(ap->a_vp);
    lck_mtx_lock(&m->lock);
    assert(node->vp == ap->a_vp && !node->materializing);
    node->vp = NULLVP;
    node->vid = 0;
    bool retire = node != &m->root && m->ns.slots[node->id.slot].phase == LOGRAM_UNLINKED;
    if (retire) {
        int error = pudding_logram_ns_retire(&m->ns, node->id);
        assert(!error);
        retire = !error;
    }
    wakeup(m);
    lck_mtx_unlock(&m->lock);
    if (retire) finish_leaf(node);
    return 0;
}

static int
logram_read(struct vnop_read_args *ap)
{
    struct logram_node *node = node_of(ap->a_vp);
    if (node->type != VREG) return node->type == VDIR ? EISDIR : EINVAL;
    user_ssize_t before = uio_resid(ap->a_uio);
    int error = pudding_logram_file_read(&node->file, ap->a_uio);
    if (uio_resid(ap->a_uio) < before) {
        lck_mtx_lock(&node->mount->lock);
        nanotime(&node->atime);
        lck_mtx_unlock(&node->mount->lock);
    }
    return error;
}

static int
logram_write(struct vnop_write_args *ap)
{
    struct logram_node *node = node_of(ap->a_vp);
    if (node->type != VREG) return node->type == VDIR ? EISDIR : EINVAL;
    if (vfs_isrdonly(node->mount->mp)) return EROFS;
    user_ssize_t before = uio_resid(ap->a_uio);
    int error = pudding_logram_file_write(&node->file, ap->a_vp, ap->a_uio, !!(ap->a_ioflag & IO_APPEND));
    if (!error && uio_resid(ap->a_uio) != before) {
        lck_mtx_lock(&node->mount->lock);
        nanotime(&node->ctime);
        node->mtime = node->ctime;
        lck_mtx_unlock(&node->mount->lock);
    }
    return error;
}

/* A cookie is the next slot in the fixed name list, not a byte offset.
 * Each record describes a live snapshot; no lock is held during usercopy. */
static int
logram_readdir(struct vnop_readdir_args *ap)
{
    struct logram_node *dir = node_of(ap->a_vp);
    struct logram_mount *m = dir->mount;
    uio_t uio = ap->a_uio;
    off_t cookie = uio_offset(uio);
    const off_t end = 2 + LOGRAM_NAMES;
    int count = 0, error = 0;
    bool extended = (ap->a_flags & VNODE_READDIR_EXTENDED) != 0;
    if (dir != &m->root) return ENOTDIR;
    if (cookie < 0 || cookie > end || uio_rw(uio) != UIO_READ || uio_resid(uio) < 0) return EINVAL;
    if ((ap->a_flags & VNODE_READDIR_REQSEEKOFF) && !extended) return EINVAL;
    while (cookie < end) {
        uint32_t ino = ROOT_INO;
        uint8_t type = DT_DIR;
        const char *spelling = cookie == 0 ? "." : "..";
        if (cookie >= 2) {
            enum pudding_logram_name name = (enum pudding_logram_name)(cookie - 2);
            struct pudding_logram_id id;
            lck_mtx_lock(&m->lock);
            int found = pudding_logram_ns_lookup(&m->ns, name, &id);
            lck_mtx_unlock(&m->lock);
            if (found) {
                ++cookie;
                continue;
            }
            ino = id.inode;
            type = name == LOGRAM_SYSLOG ? DT_SOCK : DT_REG;
            spelling = pudding_logram_ns_spelling(name);
        }
        union { struct direntry ext; struct dirent classic; } record;
        size_t len = strlen(spelling), bytes;
        if (extended) {
            bytes = (offsetof(struct direntry, d_name) + len + 1u + 7u) & ~(size_t)7u;
            bzero(&record, bytes);
            record.ext.d_ino = ino;
            record.ext.d_seekoff = (uint64_t)cookie + 1u;
            record.ext.d_reclen = (uint16_t)bytes;
            record.ext.d_namlen = (uint16_t)len;
            record.ext.d_type = type;
            memcpy(record.ext.d_name, spelling, len);
        } else {
            bytes = (offsetof(struct dirent, d_name) + len + 1u + 3u) & ~(size_t)3u;
            bzero(&record, bytes);
            record.classic.d_ino = ino;
            record.classic.d_reclen = (uint16_t)bytes;
            record.classic.d_namlen = (uint8_t)len;
            record.classic.d_type = type;
            memcpy(record.classic.d_name, spelling, len);
        }
        user_ssize_t before = uio_resid(uio);
        if ((uint64_t)before < bytes) break;
        error = uiomove((const char *)&record, (int)bytes, uio);
        if (!error && uio_resid(uio) != before - (user_ssize_t)bytes) error = EIO;
        if (error) break;
        ++cookie;
        ++count;
    }
    uio_setoffset(uio, cookie);
    if (ap->a_numdirent) *ap->a_numdirent = count;
    if (ap->a_eofflag) *ap->a_eofflag = !error && cookie == end;
    return error;
}

static int
logram_getattr(struct vnop_getattr_args *ap)
{
    struct logram_node *node = node_of(ap->a_vp);
    struct logram_mount *m = node->mount;
    struct vnode_attr *va = ap->a_vap;
    size_t size = node->type == VREG ? pudding_logram_file_size(&node->file) : 0;
    lck_mtx_lock(&m->lock);
    VATTR_RETURN(va, va_type, node->type);
    VATTR_RETURN(va, va_nlink, node == &m->root ? 2u : (m->ns.slots[node->id.slot].phase == LOGRAM_LINKED));
    VATTR_RETURN(va, va_fileid, node->id.inode);
    VATTR_RETURN(va, va_linkid, node->id.inode);
    VATTR_RETURN(va, va_fsid, (uint32_t)vfs_statfs(m->mp)->f_fsid.val[0]);
    VATTR_RETURN(va, va_rdev, 0);
    VATTR_RETURN(va, va_uid, node->uid);
    VATTR_RETURN(va, va_gid, node->gid);
    VATTR_RETURN(va, va_mode, node->mode);
    VATTR_RETURN(va, va_flags, 0);
    VATTR_RETURN(va, va_data_size, size);
    VATTR_RETURN(va, va_total_size, size);
    VATTR_RETURN(va, va_iosize, PAGE_SIZE);
    VATTR_RETURN(va, va_create_time, node->birth);
    VATTR_RETURN(va, va_access_time, node->atime);
    VATTR_RETURN(va, va_modify_time, node->mtime);
    VATTR_RETURN(va, va_change_time, node->ctime);
    VATTR_RETURN(va, va_acl, NULL);
    lck_mtx_unlock(&m->lock);
    return 0;
}

static int
logram_setattr(struct vnop_setattr_args *ap)
{
    struct logram_node *node = node_of(ap->a_vp);
    struct vnode_attr *va = ap->a_vap;
    if (vfs_isrdonly(node->mount->mp)) return EROFS;
    if (va->va_active & ~(uint64_t)(VNODE_ATTR_va_mode | VNODE_ATTR_va_data_size)) return ENOTSUP;
    if (VATTR_IS_ACTIVE(va, va_mode) && (va->va_mode & ~ACCESSPERMS)) return ENOTSUP;
    if (VATTR_IS_ACTIVE(va, va_data_size)) {
        if (node->type != VREG) return node->type == VDIR ? EISDIR : EINVAL;
        int error = pudding_logram_file_resize(&node->file, ap->a_vp, va->va_data_size);
        if (error) return error;
        VATTR_SET_SUPPORTED(va, va_data_size);
    }
    lck_mtx_lock(&node->mount->lock);
    if (VATTR_IS_ACTIVE(va, va_mode)) {
        node->mode = (mode_t)(va->va_mode & ACCESSPERMS);
        VATTR_SET_SUPPORTED(va, va_mode);
    }
    nanotime(&node->ctime);
    if (VATTR_IS_ACTIVE(va, va_data_size)) node->mtime = node->ctime;
    lck_mtx_unlock(&node->mount->lock);
    return 0;
}

static int logram_unsupported(__unused void *ap) { return ENOTSUP; }
static int logram_open(__unused struct vnop_open_args *ap) { return 0; }
static int logram_close(__unused struct vnop_close_args *ap) { return 0; }
static int logram_fsync(__unused struct vnop_fsync_args *ap) { return 0; }

#define VOPFUNC int (*)(void *)
#define VOP(type, func) { &vnop_##type##_desc, (VOPFUNC)func }
static const struct vnodeopv_entry_desc logram_ops[] = {
    VOP(default, logram_unsupported), VOP(lookup, logram_lookup), VOP(create, logram_create),
    VOP(mknod, logram_mknod), VOP(remove, logram_remove), VOP(rename, logram_rename),
    VOP(open, logram_open), VOP(close, logram_close), VOP(fsync, logram_fsync),
    VOP(getattr, logram_getattr), VOP(setattr, logram_setattr), VOP(read, logram_read),
    VOP(readdir, logram_readdir),
    VOP(write, logram_write), VOP(inactive, logram_inactive), VOP(reclaim, logram_reclaim),
    { NULL, NULL },
};
const struct vnodeopv_desc pudding_logram_vnodeop_opv_desc = { &pudding_logram_vnodeop_p, logram_ops };
