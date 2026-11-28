/* Host-only candidate. Not wired into boot or the generated tree.
 * Entry contract: one serialized call before any userspace execution, after
 * authenticated SystemOS readiness. Any error forbids launchd. In particular,
 * after kernel_mount succeeds the namespace stays mounted on errors: caller
 * MUST fail-stop, never call the raw filesystem VFS_UNMOUNT callback.
 */
#include <libkern/libkern.h>
#include <sys/dirent.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/mount_internal.h>
#include <sys/namei.h>
#include <sys/proc_internal.h>
#include <sys/stat.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <sys/vnode_internal.h>
#include <security/mac_framework.h>

#define TZ_PATH "/private/var/db/timezone"
#define TZ_LINK TZ_PATH "/localtime"
#define TZ_TARGET "/var/db/timezone/zoneinfo/US/Pacific"
#define TZ_FLAGS (MNT_NOEXEC | MNT_NOSUID | MNT_NODEV)
#define TZ_DIR_INO UINT64_C(1152921500312245291)
#define TZ_LINK_INO UINT64_C(1152921500312245292)
/* Required proposed APFS addition; deliberately no fallback implementation. */
extern int pudding_tz_authenticated_lower(vnode_t, vnode_t);
int pudding_tz_boot_prepare(void);
/* Diagnostic only, not a readiness gate. 0=not published; 1=published even if
 * seeding failed. A caller must check the return value, not this variable. */
volatile int pudding_tz_boot_published;
static int pudding_tz_boot_attempted;

static int
tz_getattr(vnode_t vp, struct vnode_attr *va, vfs_context_t ctx)
{
    VATTR_INIT(va);
    VATTR_WANTED(va, va_fileid); VATTR_WANTED(va, va_uid);
    VATTR_WANTED(va, va_gid); VATTR_WANTED(va, va_mode);
    VATTR_WANTED(va, va_flags); VATTR_WANTED(va, va_create_time);
    VATTR_WANTED(va, va_modify_time); VATTR_WANTED(va, va_access_time);
    VATTR_WANTED(va, va_change_time);
    return vnode_getattr(vp, va, ctx);
}

static int
tz_metadata(struct vnode_attr *va, uint64_t ino)
{
    if (!VATTR_IS_SUPPORTED(va, va_fileid) || va->va_fileid != ino ||
        !VATTR_IS_SUPPORTED(va, va_uid) || va->va_uid != 0 ||
        !VATTR_IS_SUPPORTED(va, va_gid) || va->va_gid != 0 ||
        !VATTR_IS_SUPPORTED(va, va_mode) || (va->va_mode & ALLPERMS) != 0755 ||
        !VATTR_IS_SUPPORTED(va, va_flags) || va->va_flags != 0)
        return EAUTH;
    return 0;
}

static int
tz_readlink(vnode_t vp, vfs_context_t ctx)
{
    char target[sizeof(TZ_TARGET) + 1];
    uio_t uio;
    int error;
    if (vnode_vtype(vp) != VLNK) return EINVAL;
#if CONFIG_MACF
    error = mac_vnode_check_readlink(ctx, vp);
    if (error) return error;
#endif
    uio = uio_create(1, 0, UIO_SYSSPACE, UIO_READ);
    if (!uio) return ENOMEM;
    error = uio_addiov(uio, CAST_USER_ADDR_T(target), sizeof(target));
    if (!error) error = VNOP_READLINK(vp, uio, ctx);
    if (!error && (sizeof(target) - uio_resid(uio) != sizeof(TZ_TARGET) - 1 ||
        memcmp(target, TZ_TARGET, sizeof(TZ_TARGET) - 1))) error = EAUTH;
    uio_free(uio);
    return error;
}

/* Bounded complete inventory: at most 4 KiB and 8 readdir calls. Refuse
 * incomplete scans, malformed records, duplicate names and unexpected entries.
 * The lower immutable directory must contain only localtime (plus . and ..).
 * For the RAM root use the same validator before/after the seed. */
static int
tz_inventory(vnode_t vp, int want_link, vfs_context_t ctx)
{
    union { uint64_t align; char bytes[1024]; } buffer;
    off_t offset = 0;
    unsigned scanned_bytes = 0, seen = 0, dots = 0;
    int error, eof = 0;
    if (vnode_vtype(vp) != VDIR) return ENOTDIR;
#if CONFIG_MACF
    error = mac_vnode_check_readdir(ctx, vp);
    if (error) return error;
#endif
    error = vnode_authorize(vp, NULL, KAUTH_VNODE_LIST_DIRECTORY, ctx);
    if (error) return error;
    for (unsigned call = 0; call < 8 && !eof; call++) {
        uio_t uio = uio_create(1, offset, UIO_SYSSPACE, UIO_READ);
        int count = 0;
        if (!uio) return ENOMEM;
        error = uio_addiov(uio, CAST_USER_ADDR_T(buffer.bytes), sizeof(buffer.bytes));
        if (!error) error = VNOP_READDIR(vp, uio, 0, &eof, &count, ctx);
        user_ssize_t remaining = uio_resid(uio);
        off_t next = uio_offset(uio);
        uio_free(uio);
        if (error) return error;
        if (remaining < 0 || (uint64_t)remaining > sizeof(buffer.bytes) || next < 0)
            return EIO;
        size_t used = sizeof(buffer.bytes) - (size_t)remaining;
        scanned_bytes += (unsigned)used;
        if (scanned_bytes > 4096 || (!eof && (!used || next == offset))) return EOVERFLOW;
        for (size_t pos = 0; pos < used;) {
            struct dirent *de = (struct dirent *)(void *)(buffer.bytes + pos);
            size_t head = offsetof(struct dirent, d_name);
            if (used - pos < head + 1 || de->d_reclen < head + 1 ||
                de->d_reclen > used - pos || (de->d_reclen & 3) ||
                de->d_namlen > MAXNAMLEN ||
                head + de->d_namlen + 1 > de->d_reclen ||
                de->d_name[de->d_namlen] != '\0' ||
                strnlen(de->d_name, de->d_namlen) != de->d_namlen)
                return EINVAL;
            /* These producers emit live entries only. A truncated zero inode
             * is ambiguous, not permission to omit a name from inventory. */
            if (de->d_ino == 0) return EAUTH;
            if (de->d_ino != 0) {
                if (!strcmp(de->d_name, ".")) {
                    if (dots & 1) return EAUTH;
                    dots |= 1;
                } else if (!strcmp(de->d_name, "..")) {
                    if (dots & 2) return EAUTH;
                    dots |= 2;
                } else if (!strcmp(de->d_name, "localtime")) {
                    if (++seen > 1 || !want_link) return EAUTH;
                } else return EAUTH; /* includes zoneinfo */
            }
            pos += de->d_reclen;
        }
        offset = next;
    }
    return eof && seen == (unsigned)want_link ? 0 : EOVERFLOW;
}

static int
tz_dataset(mount_t original, vfs_context_t ctx)
{
    static const char * const paths[] = {
        "/usr/share/zoneinfo.default/UTC",
        "/usr/share/zoneinfo.default/posixrules",
        "/usr/share/zoneinfo.default/US/Pacific"
    };
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        vnode_t vp = NULLVP;
        char header[4];
        int resid = 0;
        int error = vnode_lookup(paths[i], VNODE_LOOKUP_NOFOLLOW, &vp, ctx);
        if (error) return error;
        if (vnode_mount(vp) != original || vnode_vtype(vp) != VREG) error = EAUTH;
#if CONFIG_MACF
        if (!error) error = mac_vnode_check_open(ctx, vp, FREAD);
#endif
        if (!error) error = vnode_authorize(vp, NULL, KAUTH_VNODE_READ_DATA, ctx);
        if (!error) error = vn_rdwr(UIO_READ, vp, header, sizeof(header), 0,
            UIO_SYSSPACE, 0, vfs_context_ucred(ctx), &resid,
            vfs_context_proc(ctx));
        if (!error && (resid || memcmp(header, "TZif", 4))) error = EAUTH;
        vnode_put(vp);
        if (error) return error;
    }
    return 0;
}

/* Real symlinkat_internal create sequence, with fixed kernel-space name and
 * source metadata instead of a process umask. namei parent MUST be held RAM
 * root; no pathname-only substitution is allowed. */
static int
tz_seed(vnode_t ramroot, struct vnode_attr *source, vfs_context_t ctx)
{
    struct nameidata nd;
    struct vnode_attr va, actual;
    vnode_t vp = NULLVP, dvp;
    int error;
    NDINIT(&nd, CREATE, OP_SYMLINK, LOCKPARENT, UIO_SYSSPACE,
        CAST_USER_ADDR_T(TZ_LINK), ctx);
    error = namei(&nd);
    if (error) return error;
    dvp = nd.ni_dvp;
    vp = nd.ni_vp;
    if (dvp != ramroot || vp != NULLVP) { error = EAUTH; goto out; }
    VATTR_INIT(&va);
    VATTR_SET(&va, va_type, VLNK);
    VATTR_SET(&va, va_mode, source->va_mode & ALLPERMS);
    VATTR_SET(&va, va_uid, source->va_uid);
    VATTR_SET(&va, va_gid, source->va_gid);
    VATTR_SET(&va, va_flags, source->va_flags);
#define COPY_TIME(field) do { if (VATTR_IS_SUPPORTED(source, field)) \
    VATTR_SET(&va, field, source->field); } while (0)
    COPY_TIME(va_create_time); COPY_TIME(va_modify_time);
    /* Access time is excluded by VNODE_ATTR_NEWOBJ; retain RAM creation time. */ COPY_TIME(va_change_time);
#undef COPY_TIME
#if CONFIG_MACF
    error = mac_vnode_check_create(ctx, dvp, &nd.ni_cnd, &va);
#endif
    if (!error) error = vnode_authorize(dvp, NULL, KAUTH_VNODE_ADD_FILE, ctx);
    if (!error) error = vnode_authattr_new(dvp, &va, 0, ctx);
#if CONFIG_FILE_LEASES
    if (!error) vnode_breakdirlease(dvp, false, O_WRONLY);
#endif
    if (!error) error = VNOP_SYMLINK(dvp, &vp, &nd.ni_cnd, &va, TZ_TARGET, ctx);
    if (!error && vp == NULLVP) error = EIO; /* candidate guarantees iocount */
    if (!error) error = vnode_setattr_fallback(vp, &va, ctx);
#if CONFIG_MACF
    if (!error) error = vnode_label(vnode_mount(vp), dvp, vp, &nd.ni_cnd,
        VNODE_LABEL_CREATE, ctx);
#endif
    if (!error && vnode_mount(vp) != vnode_mount(ramroot)) error = EXDEV;
    if (!error) error = tz_readlink(vp, ctx);
    if (!error) error = tz_getattr(vp, &actual, ctx);
    if (!error && (!VATTR_IS_SUPPORTED(&actual, va_uid) || actual.va_uid != source->va_uid ||
        !VATTR_IS_SUPPORTED(&actual, va_gid) || actual.va_gid != source->va_gid ||
        !VATTR_IS_SUPPORTED(&actual, va_mode) || (actual.va_mode & ALLPERMS) != (source->va_mode & ALLPERMS) ||
        !VATTR_IS_SUPPORTED(&actual, va_flags) || actual.va_flags != source->va_flags)) error = EAUTH;
#define CHECK_TIME(field) do { if (!error && VATTR_IS_SUPPORTED(source, field) && \
    (!VATTR_IS_SUPPORTED(&actual, field) || \
    actual.field.tv_sec != source->field.tv_sec || \
    actual.field.tv_nsec != source->field.tv_nsec)) error = EAUTH; } while (0)
    CHECK_TIME(va_create_time); CHECK_TIME(va_modify_time);
    CHECK_TIME(va_change_time);
#undef CHECK_TIME
out:
    nameidone(&nd);
    if (!error) {
        vnode_t resolved = NULLVP;
        error = vnode_lookup(TZ_LINK, VNODE_LOOKUP_NOFOLLOW, &resolved, ctx);
        if (!error && resolved != vp) error = EAUTH;
        if (!error) error = tz_readlink(resolved, ctx);
        if (resolved) vnode_put(resolved);
    }
    if (vp) vnode_put(vp);
    if (dvp) vnode_put(dvp);
    return error;
}

int
pudding_tz_boot_prepare(void)
{
    vfs_context_t ctx = vfs_context_kernel();
    vnode_t root = NULLVP, lower = NULLVP, parent = NULLVP;
    vnode_t link = NULLVP, ramroot = NULLVP;
    mount_t original = NULL, ram = NULL;
    struct nameidata nd;
    struct vnode_attr va, source;
    int error, busy = 0;
    /* Caller serialization is mandatory; this is not a concurrency lock. */
    if (pudding_tz_boot_attempted) return EALREADY;
    pudding_tz_boot_attempted = 1;
    error = vnode_lookup("/", 0, &root, ctx);
    if (error) goto out;
    original = vnode_mount(root);
    if (!original || (error = vfs_busy(original, LK_NOWAIT)) != 0) {
        if (!original) error = EAUTH;
        goto out;
    }
    busy = 1;
    NDINIT(&nd, LOOKUP, OP_MOUNT, WANTPARENT | NOFOLLOW,
        UIO_SYSSPACE, CAST_USER_ADDR_T(TZ_PATH), ctx);
    error = namei(&nd);
    if (error) goto out;
    lower = nd.ni_vp; parent = nd.ni_dvp;
    nameidone(&nd);
    if (!lower || !parent || vnode_vtype(lower) != VDIR ||
        vnode_mount(parent) != original || vnode_mountedhere(lower)) {
        error = EAUTH; goto out;
    }
    error = pudding_tz_authenticated_lower(root, lower);
    if (!error) error = tz_getattr(lower, &va, ctx);
    if (!error) error = tz_metadata(&va, TZ_DIR_INO);
    if (!error) error = tz_inventory(lower, 1, ctx);
    if (error) goto out;
    error = vnode_lookup(TZ_LINK, VNODE_LOOKUP_NOFOLLOW, &link, ctx);
    if (error) goto out;
    if (vnode_mount(link) != original) { error = EAUTH; goto out; }
    error = tz_getattr(link, &source, ctx);
    if (!error) error = tz_metadata(&source, TZ_LINK_INO);
    if (!error) error = tz_readlink(link, ctx);
    if (!error) error = tz_dataset(original, ctx);
    if (!error) error = pudding_tz_authenticated_lower(root, lower);
    if (error) goto out;
    /* Explicit held covered vnode binds inventory to mount. kern_flags is 0,
     * not KERNEL_MOUNT_NOAUTH. kernel_mount keeps our input iocounts. */
    error = kernel_mount("pudding_tzram", parent, lower, TZ_PATH, NULL, 0,
        TZ_FLAGS, 0, ctx);
    if (error) goto out;
    pudding_tz_boot_published = 1;
    ram = vnode_mountedhere(lower);
    if (!ram || (vfs_flags(ram) & TZ_FLAGS) != TZ_FLAGS ||
        (vfs_flags(ram) & MNT_RDONLY) ||
        strcmp(vfs_statfs(ram)->f_fstypename, "pudding_tzram")) {
        error = EAUTH; goto out;
    }
    error = vnode_lookup(TZ_PATH, VNODE_LOOKUP_NOFOLLOW, &ramroot, ctx);
    if (error) goto out;
    if (vnode_mount(ramroot) != ram || !vnode_isvroot(ramroot)) {
        error = EAUTH; goto out;
    }
    error = tz_inventory(ramroot, 0, ctx);
    if (!error) error = tz_seed(ramroot, &source, ctx);
    if (!error) error = tz_inventory(ramroot, 1, ctx);
    if (!error) error = pudding_tz_authenticated_lower(root, lower);
out:
    /* No detach/unmount here. Release every iocount before caller fail-stop. */
    if (ramroot) vnode_put(ramroot);
    if (link) vnode_put(link);
    if (lower) vnode_put(lower);
    if (parent) vnode_put(parent);
    if (busy) vfs_unbusy(original);
    if (root) vnode_put(root);
    return error;
}
