/* Pre-init, scoped RAM mounts on two verified empty APFS directories. */
#include "pudding_logram_namespace.h"

#include <kern/locks.h>
#include <kern/thread.h>
#include <machine/machine_routines.h>
#include <sys/kpi_socket.h>
#include <libkern/libkern.h>
#include <mach/vm_param.h>
#include <sys/dirent.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/mount_internal.h>
#include <sys/namei.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <sys/vnode_internal.h>
#include <security/mac_framework.h>

/* Private VFS entry defined in bsd/vfs/vfs_syscalls.c. */
extern int unlink1(vfs_context_t, vnode_t, user_addr_t, enum uio_seg, int);

#define LOGRAM_FS "pudding_logram"
#define LOGRAM_FLAGS (MNT_NOEXEC | MNT_NOSUID | MNT_NODEV)

struct mount_spec {
    const char *path;
    uint64_t inode;
    enum pudding_logram_scope scope;
    gid_t gid;
    mode_t mode;
};
static const struct mount_spec specs[] = {
    { "/private/var/log/com.apple.xpc.launchd", UINT64_C(1152921500312245300), LOGRAM_FILES, 0, 0755 },
    { "/private/var/run", UINT64_C(1152921500312245346), LOGRAM_SOCKETS, 1, 0775 },
};
struct mount_ticket {
    const struct mount_spec *spec;
    vnode_t lower;
    mount_t created;
    fsid_t fsid;
};
struct stage {
    vnode_t lower, parent;
    bool published;
    mount_t owned;
    fsid_t fsid;
};
static LCK_GRP_DECLARE(logram_mount_locks, LOGRAM_FS);
static LCK_MTX_DECLARE(logram_mount_lock, &logram_mount_locks);
static struct mount_ticket ticket;
static bool prepared;

extern int pudding_tz_authenticated_lower(vnode_t, vnode_t);
extern int pudding_var_overlay_owns(vnode_t);
extern int pudding_logram_vnodes_init(mount_t, enum pudding_logram_scope);
extern int pudding_logram_vnodes_dispose(mount_t);
extern int pudding_logram_vnodes_root(mount_t, vnode_t *, vfs_context_t);
int pudding_logram_boot_prepare(void);
int pudding_logram_reset_after_var_overlay_failure(void);
extern void pudding_ufs_hex(const char *, uint64_t);
extern void pudding_log_pump(void);

static void
logram_value(unsigned index, char phase, const char *field, uint64_t value)
{
    char tag[32];
    (void)snprintf(tag, sizeof(tag), "PULOG%u%c %s", index, phase, field);
    pudding_ufs_hex(tag, value);
}

static void
logram_rc(unsigned index, char phase, const char *field, int error)
{
    logram_value(index, phase, field, (uint64_t)(int64_t)error);
}

static void
logram_breadcrumb(const char *step, uint64_t sequence)
{
    char tag[48];
    (void)snprintf(tag, sizeof(tag), "PUB %s", step);
    pudding_ufs_hex(tag, sequence);
    pudding_ufs_hex("PUB thread", (uint64_t)(uintptr_t)current_thread());
    pudding_ufs_hex("PUB irq context", (uint64_t)ml_at_interrupt_context());
    pudding_ufs_hex("PUB irq enabled", (uint64_t)ml_get_interrupts_enabled());
}

/* vfs_mount is reachable from native VFS, but only the synchronous helper
 * may supply the exact retained covered vnode via this one-shot ticket.
 * Neither a claimed path nor even a root credential alone is authorization. */
static int
logram_vfs_mount(mount_t mp, vnode_t device, user_addr_t data, vfs_context_t ctx)
{
    if (ctx != vfs_context_kernel()) return EPERM;
    if (device || data != USER_ADDR_NULL || vfs_isupdate(mp) || vfs_isrdonly(mp) ||
        (vfs_flags(mp) & LOGRAM_FLAGS) != LOGRAM_FLAGS) return EINVAL;
    int error = vfs_context_suser(ctx);
    if (error) return error;
    vnode_t covered = vfs_vnodecovered(mp);
    if (!covered) return EINVAL;
    lck_mtx_lock(&logram_mount_lock);
    const struct mount_spec *spec = ticket.lower == covered && !ticket.created ? ticket.spec : NULL;
    /* Consume the expected vnode before allocating. No second callback may
     * use the same ticket. ctx/root checks from native VFS are unchanged. */
    if (spec) ticket.lower = NULLVP;
    lck_mtx_unlock(&logram_mount_lock);
    vnode_put(covered);
    if (!spec) return EPERM;
    error = pudding_logram_vnodes_init(mp, spec->scope);
    if (error) return error;
    vfs_setlocklocal(mp);
    vfs_getnewfsid(mp);
    struct vfsstatfs *stats = vfs_statfs(mp);
    stats->f_bsize = stats->f_iosize = PAGE_SIZE;
    strlcpy(stats->f_mntfromname, LOGRAM_FS, sizeof(stats->f_mntfromname));
    lck_mtx_lock(&logram_mount_lock);
    ticket.created = mp;
    ticket.fsid = stats->f_fsid;
    lck_mtx_unlock(&logram_mount_lock);
    return 0;
}

static int
logram_vfs_unmount(mount_t mp, int flags, __unused vfs_context_t ctx)
{
    if (!vfs_fsprivate(mp)) return 0;
    int error = vflush(mp, NULLVP, (flags & MNT_FORCE) ? FORCECLOSE : 0);
    return error ? error : pudding_logram_vnodes_dispose(mp);
}

static int
logram_vfs_getattr(__unused mount_t mp, struct vfs_attr *va, __unused vfs_context_t ctx)
{
    VFSATTR_RETURN(va, f_bsize, PAGE_SIZE);
    VFSATTR_RETURN(va, f_iosize, PAGE_SIZE);
    /* Do not advertise disk block counts for private in-kernel allocations. */
    return 0;
}

static int logram_vfs_start(__unused mount_t mp, __unused int flags, __unused vfs_context_t ctx) { return 0; }
static int logram_vfs_sync(__unused mount_t mp, __unused int flags, __unused vfs_context_t ctx) { return 0; }

static int logram_vfs_init(__unused struct vfsconf *conf) { return 0; }

struct vfsops pudding_logram_vfsops = {
    .vfs_init = logram_vfs_init,
    .vfs_mount = logram_vfs_mount,
    .vfs_start = logram_vfs_start,
    .vfs_unmount = logram_vfs_unmount,
    .vfs_root = pudding_logram_vnodes_root,
    .vfs_getattr = logram_vfs_getattr,
    .vfs_sync = logram_vfs_sync,
};

static int
check_metadata(vnode_t vp, uint64_t ino, const struct mount_spec *spec, bool overlay,
    vfs_context_t ctx)
{
    struct vnode_attr attr;
    VATTR_INIT(&attr);
    if (!overlay) VATTR_WANTED(&attr, va_fileid);
    VATTR_WANTED(&attr, va_uid);
    VATTR_WANTED(&attr, va_gid);
    VATTR_WANTED(&attr, va_mode);
    int error = vnode_getattr(vp, &attr, ctx);
    if (error) return error;
    if (!VATTR_IS_SUPPORTED(&attr, va_uid) || !VATTR_IS_SUPPORTED(&attr, va_gid) ||
        !VATTR_IS_SUPPORTED(&attr, va_mode)) return EAUTH;
    return (overlay || (VATTR_IS_SUPPORTED(&attr, va_fileid) && attr.va_fileid == ino)) &&
        attr.va_uid == 0 &&
        attr.va_gid == spec->gid && (attr.va_mode & ALLPERMS) == spec->mode ? 0 : EAUTH;
}

/* Confirm EOF, exactly one '.' and '..', and nothing else. Both approved
 * directories fit in one bounded call; partial or malformed is not empty. */
static int
check_empty_impl(vnode_t vp, vfs_context_t ctx, unsigned index, char phase, bool diagnostics)
{
#define CHECK_EMPTY_RC(field, value) do { if (diagnostics) logram_rc(index, phase, field, value); } while (0)
#define CHECK_EMPTY_VALUE(field, value) do { if (diagnostics) logram_value(index, phase, field, value); } while (0)
    union { uint64_t aligned; char bytes[512]; } buffer;
    bzero(buffer.bytes, sizeof(buffer.bytes));
    int error, read_error = 0;
#if CONFIG_MACF
    error = mac_vnode_check_readdir(ctx, vp);
    CHECK_EMPTY_RC("mac readdir rc", error);
    if (error) return error;
#endif
    error = vnode_authorize(vp, NULL, KAUTH_VNODE_LIST_DIRECTORY, ctx);
    CHECK_EMPTY_RC("authorize rc", error);
    if (error) return error;
    uio_t uio = uio_create(1, 0, UIO_SYSSPACE, UIO_READ);
    if (!uio) {
        CHECK_EMPTY_RC("uio create rc", ENOMEM);
        return ENOMEM;
    }
    error = uio_addiov(uio, CAST_USER_ADDR_T(buffer.bytes), sizeof(buffer.bytes));
    CHECK_EMPTY_RC("uio addiov rc", error);
    int eof = 0, count = 0;
    if (!error) read_error = VNOP_READDIR(vp, uio, 0, &eof, &count, ctx);
    user_ssize_t left = uio_resid(uio);
    uio_free(uio);
    CHECK_EMPTY_RC("readdir rc", read_error);
    CHECK_EMPTY_VALUE("empty eof", (uint64_t)(int64_t)eof);
    CHECK_EMPTY_VALUE("empty count", (uint64_t)(int64_t)count);
    CHECK_EMPTY_VALUE("empty left", (uint64_t)(int64_t)left);

    const size_t header = offsetof(struct dirent, d_name);
    size_t used = 0;
    if (left >= 0 && (uint64_t)left <= sizeof(buffer.bytes)) {
        used = sizeof(buffer.bytes) - (size_t)left;
    }
    unsigned entries = 0;
    for (size_t p = 0; p < used && entries < 4;) {
        if (used - p < header + 2) break;
        const struct dirent *d = (const struct dirent *)(const void *)(buffer.bytes + p);
        char field[16];
        (void)snprintf(field, sizeof(field), "d%u ino", entries);
        CHECK_EMPTY_VALUE(field, (uint64_t)d->d_ino);
        (void)snprintf(field, sizeof(field), "d%u reclen", entries);
        CHECK_EMPTY_VALUE(field, d->d_reclen);
        (void)snprintf(field, sizeof(field), "d%u type", entries);
        CHECK_EMPTY_VALUE(field, d->d_type);
        (void)snprintf(field, sizeof(field), "d%u namlen", entries);
        CHECK_EMPTY_VALUE(field, d->d_namlen);
        ++entries;
        if (d->d_reclen < header + 2 || d->d_reclen > used - p) break;
        p += d->d_reclen;
    }
    CHECK_EMPTY_VALUE("empty entries", entries);

    if (error) return error;
    if (read_error) return read_error;
    int result = (!eof || count != 2 || left < 0 ||
        (uint64_t)left > sizeof(buffer.bytes)) ? EAUTH : 0;
    unsigned dots = 0;
    for (size_t p = 0; !result && p < used;) {
        const struct dirent *d = (const struct dirent *)(const void *)(buffer.bytes + p);
        if (used - p < header + 2 || d->d_reclen < header + 2 || d->d_reclen > used - p ||
            (d->d_reclen & 3u) || d->d_ino == 0 || d->d_type != DT_DIR ||
            d->d_namlen == 0 || d->d_namlen > 2 || header + (size_t)d->d_namlen + 1u > d->d_reclen ||
            d->d_name[0] != '.' || d->d_name[d->d_namlen] != '\0' ||
            (d->d_namlen == 2 && d->d_name[1] != '.')) {
            result = EAUTH;
            break;
        }
        unsigned bit = 1u << d->d_namlen;
        if (dots & bit) {
            result = EAUTH;
            break;
        }
        dots |= bit;
        p += d->d_reclen;
    }
    if (!result && dots != 6u) result = EAUTH;
    CHECK_EMPTY_RC("empty check rc", result);
#undef CHECK_EMPTY_RC
#undef CHECK_EMPTY_VALUE
    return result;
}

static __attribute__((noinline)) int
check_empty(vnode_t vp, vfs_context_t ctx)
{
    return check_empty_impl(vp, ctx, 0, 'P', false);
}

static int
check_empty_diagnostic(vnode_t vp, vfs_context_t ctx, unsigned index, char phase)
{
    return check_empty_impl(vp, ctx, index, phase, true);
}

static int
validate_lower(vnode_t root, mount_t original, const struct mount_spec *spec, struct stage *s,
    vfs_context_t ctx, unsigned index)
{
    struct nameidata nd;
    NDINIT(&nd, LOOKUP, OP_MOUNT, WANTPARENT | NOFOLLOW,
        UIO_SYSSPACE, CAST_USER_ADDR_T(spec->path), ctx);
    logram_breadcrumb(index ? "namei1 pre" : "namei0 pre", 100 + index * 10);
    int error = namei(&nd);
    logram_breadcrumb(index ? "namei1 post" : "namei0 post", 101 + index * 10);
    logram_rc(index, 'V', "namei rc", error);
    if (error) return error;
    s->lower = nd.ni_vp;
    s->parent = nd.ni_dvp;
    nameidone(&nd);
    bool overlay = s->lower && s->parent && pudding_var_overlay_owns(s->lower) &&
        pudding_var_overlay_owns(s->parent);
    logram_value(index, 'V', "overlay", overlay);
    error = (!s->lower || !s->parent || !vnode_isdir(s->lower) || vnode_mountedhere(s->lower) ||
        vnode_mount(s->parent) != (overlay ? vnode_mount(s->lower) : original)) ? EAUTH : 0;
    logram_rc(index, 'V', "type mount rc", error);
    if (error) return error;
    error = overlay ? 0 : pudding_tz_authenticated_lower(root, s->lower);
    logram_rc(index, 'V', "authenticated rc", error);
    if (error) return error;
    error = check_metadata(s->lower, spec->inode, spec, overlay, ctx);
    logram_rc(index, 'V', "metadata rc", error);
    if (error) return error;
    error = check_empty_diagnostic(s->lower, ctx, index, 'V');
    logram_rc(index, 'V', "check empty rc", error);
    return error;
}

static int
install(vnode_t root, const struct mount_spec *spec, struct stage *s, vfs_context_t ctx, unsigned index)
{
    int error = pudding_var_overlay_owns(s->lower) ? 0 :
        pudding_tz_authenticated_lower(root, s->lower);
    logram_rc(index, 'I', "authenticated rc", error);
    if (error) return error;
    error = vnode_mountedhere(s->lower) ? EBUSY : 0;
    logram_rc(index, 'I', "lower busy rc", error);
    if (error) return error;
    lck_mtx_lock(&logram_mount_lock);
    ticket = (struct mount_ticket){.spec=spec,.lower=s->lower};
    lck_mtx_unlock(&logram_mount_lock);
    /* 0 kernel flags: retain native VFS/MAC authorization. */
    logram_breadcrumb(index ? "mount1 pre" : "mount0 pre", 200 + index * 10);
    error = kernel_mount(LOGRAM_FS, s->parent, s->lower, spec->path, NULL, 0, LOGRAM_FLAGS, 0, ctx);
    logram_breadcrumb(index ? "mount1 post" : "mount0 post", 201 + index * 10);
    lck_mtx_lock(&logram_mount_lock);
    if (!error) {
        s->published = true;
        s->owned = ticket.created;
        s->fsid = ticket.fsid;
    }
    ticket = (struct mount_ticket){0};
    lck_mtx_unlock(&logram_mount_lock);
    logram_rc(index, 'I', "kernel mount rc", error);
    if (error) return error;
    error = (!s->owned || vnode_mountedhere(s->lower) != s->owned ||
        (vfs_flags(s->owned) & (LOGRAM_FLAGS | MNT_RDONLY)) != LOGRAM_FLAGS ||
        strcmp(vfs_statfs(s->owned)->f_fstypename, LOGRAM_FS)) ? EAUTH : 0;
    logram_rc(index, 'I', "post mount rc", error);
    if (error) return error;
    vnode_t ram_root = NULLVP;
    error = vnode_lookup(spec->path, VNODE_LOOKUP_NOFOLLOW, &ram_root, ctx);
    logram_rc(index, 'I', "post namei rc", error);
    if (!error) {
        error = (!vnode_isvroot(ram_root) || vnode_mount(ram_root) != s->owned) ? EAUTH : 0;
        logram_rc(index, 'I', "post root rc", error);
    }
    if (!error) {
        error = check_metadata(ram_root, 2, spec, false, ctx);
        logram_rc(index, 'I', "post metadata rc", error);
    }
    if (!error) {
        error = check_empty_diagnostic(ram_root, ctx, index, 'I');
        logram_rc(index, 'I', "post empty rc", error);
    }
    if (ram_root) vnode_put(ram_root);
    return error;
}

/* These checks run only after both roots were mounted and before PID 1
 * exec. Use the current context (also used internally by AF_UNIX), not a
 * fabricated credential, and never delete a leaf we cannot identify. */
static int
probe_lookup(const char *path, vnode_t *vp, vfs_context_t ctx)
{
    return vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, vp, ctx);
}

static int
probe_absent(const char *path, vfs_context_t ctx)
{
    vnode_t vp = NULLVP;
    int error = probe_lookup(path, &vp, ctx);
    if (error == ENOENT) return 0;
    if (error) return error;
    vnode_put(vp);
    return EEXIST;
}

static __attribute__((noinline)) int
probe_remove(vnode_t dir, const char *name, const char *path, vnode_t expected, vfs_context_t ctx)
{
    vnode_t vp = NULLVP;
    int error = probe_lookup(path, &vp, ctx);
    if (error) return error;
    /* Keep both iocounts across native unlink. There are no user producers
     * for these names yet. Passing dir confines the relative removal. */
    error = vp == expected && vnode_mount(vp) == vnode_mount(dir) ?
        unlink1(ctx, dir, CAST_USER_ADDR_T(name), UIO_SYSSPACE, 0) : EAUTH;
    vnode_put(vp);
    return error;
}

static __attribute__((noinline)) int
probe_truncate(vnode_t vp, vfs_context_t ctx)
{
    int error;
#if CONFIG_MACF
    kauth_cred_t cred = vfs_context_ucred(ctx);
    error = mac_vnode_check_truncate(ctx, cred, vp);
    if (error) return error;
#endif
    struct vnode_attr attr;
    kauth_action_t action;
    VATTR_INIT(&attr);
    VATTR_SET(&attr, va_data_size, 0);
    error = vnode_authattr(vp, &attr, &action, ctx);
    if (!error && action) error = vnode_authorize(vp, NULLVP, action, ctx);
    if (error) return error;
    error = vnode_setattr(vp, &attr, ctx);
#if CONFIG_MACF
    if (!error) mac_vnode_notify_truncate(ctx, cred, vp);
#endif
    return error;
}

static __attribute__((noinline)) int
probe_chmod(vnode_t vp, vfs_context_t ctx)
{
    const mode_t mode = 0666;
    int error;
#if CONFIG_MACF
    error = mac_vnode_check_setmode(ctx, vp, mode);
    if (error) return error;
#endif
    struct vnode_attr attr;
    kauth_action_t action;
    VATTR_INIT(&attr);
    VATTR_SET(&attr, va_mode, mode);
    error = vnode_authattr(vp, &attr, &action, ctx);
    if (!error) error = vnode_authorize(vp, NULLVP, action, ctx);
    if (!error) error = vnode_setattr(vp, &attr, ctx);
    if (error) return error;
#if CONFIG_MACF
    mac_vnode_notify_setmode(ctx, vp, mode);
#endif
    VATTR_INIT(&attr);
    VATTR_WANTED(&attr, va_mode);
    error = vnode_getattr(vp, &attr, ctx);
    if (error) return error;
    return VATTR_IS_SUPPORTED(&attr, va_mode) && (attr.va_mode & ALLPERMS) == mode ? 0 : EAUTH;
}

struct probe_result {
    const char *phase;
    int cleanup;
};

static __attribute__((noinline)) int
probe_file(vnode_t dir, const char *name, const char *path, vfs_context_t ctx,
    struct probe_result *result)
{
    char payload[] = "pudding-logram-file";
    char received[sizeof(payload) + 1] = {0};
    const int fmode = FREAD | FWRITE;
    kauth_cred_t cred = vfs_context_ucred(ctx);
    proc_t p = vfs_context_proc(ctx);
    vnode_t vp = NULLVP;
    bool owned = false;
    int left = -1;
    result->phase = "file-absent";
    int error = probe_absent(path, ctx);
    if (error) return error;
    result->phase = "file-create";
    error = vnode_open(path, fmode | O_CREAT | O_EXCL | O_NOFOLLOW, 0600, 0, &vp, ctx);
    if (error) return error;
    result->phase = "file-identity";
    if (vnode_vtype(vp) != VREG || vnode_mount(vp) != vnode_mount(dir)) {
        error = EAUTH;
        goto out;
    }
    owned = true;
    result->phase = "file-write";
    error = vn_rdwr(UIO_WRITE, vp, payload, sizeof(payload), 0, UIO_SYSSPACE, 0, cred, &left, p);
    if (!error && left != 0) error = EIO;
    if (error) goto out;
    result->phase = "file-read";
    left = -1;
    error = vn_rdwr(UIO_READ, vp, received, sizeof(received), 0, UIO_SYSSPACE, 0, cred, &left, p);
    if (!error && (left != 1 || memcmp(payload, received, sizeof(payload)))) error = EIO;
    if (error) goto out;
    result->phase = "file-truncate";
    error = probe_truncate(vp, ctx);
    if (error) goto out;
    result->phase = "file-eof";
    left = -1;
    error = vn_rdwr(UIO_READ, vp, received, 1, 0, UIO_SYSSPACE, 0, cred, &left, p);
    if (!error && left != 1) error = EIO;
out:
    if (owned) result->cleanup = probe_remove(dir, name, path, vp, ctx);
    /* vnode_close releases both the open reference and its iocount. */
    if (vp) {
        int close_error = vnode_close(vp, fmode, ctx);
        if (!result->cleanup) result->cleanup = close_error;
    }
    return error;
}

static __attribute__((noinline)) int
probe_datagram(vnode_t dir, const char *name, const char *path, vfs_context_t ctx,
    struct probe_result *result)
{
    struct sockaddr_un address = {.sun_family = AF_UNIX};
    result->phase = "socket-address";
    size_t len = strlcpy(address.sun_path, path, sizeof(address.sun_path));
    if (!len || len >= sizeof(address.sun_path)) return ENAMETOOLONG;
    address.sun_len = (uint8_t)(offsetof(struct sockaddr_un, sun_path) + len);
    socket_t listener = NULL, sender = NULL;
    vnode_t vp = NULLVP;
    bool owned = false;
    char payload[] = "pudding-logram-dgram";
    char received[sizeof(payload) + 1] = {0};
    struct iovec send_iov = {.iov_base = payload, .iov_len = sizeof(payload)};
    struct iovec recv_iov = {.iov_base = received, .iov_len = sizeof(received)};
    struct msghdr send_msg = {.msg_name = &address, .msg_namelen = address.sun_len,
        .msg_iov = &send_iov, .msg_iovlen = 1};
    struct msghdr recv_msg = {.msg_iov = &recv_iov, .msg_iovlen = 1};
    size_t count = 0;
    result->phase = "socket-absent";
    int error = probe_absent(path, ctx);
    if (error) return error;
    result->phase = "socket-listener";
    error = sock_socket(AF_UNIX, SOCK_DGRAM, 0, NULL, NULL, &listener);
    if (error) goto out;
    result->phase = "socket-bind";
    error = sock_bind(listener, (const struct sockaddr *)&address);
    if (error) goto out;
    result->phase = "socket-identity";
    error = probe_lookup(path, &vp, ctx);
    if (error) goto out;
    /* This listener belongs to us, with no concurrent close until out. */
    if (vnode_vtype(vp) != VSOCK || vnode_mount(vp) != vnode_mount(dir) || vp->v_socket != listener) {
        error = EAUTH;
        goto out;
    }
    owned = true;
    result->phase = "socket-chmod";
    error = probe_chmod(vp, ctx);
    if (error) goto out;
    result->phase = "socket-sender";
    error = sock_socket(AF_UNIX, SOCK_DGRAM, 0, NULL, NULL, &sender);
    if (error) goto out;
    result->phase = "socket-send";
    error = sock_send(sender, &send_msg, MSG_DONTWAIT, &count);
    if (!error && count != sizeof(payload)) error = EIO;
    if (error) goto out;
    result->phase = "socket-receive";
    count = 0;
    error = sock_receive(listener, &recv_msg, MSG_DONTWAIT, &count);
    if (!error && (count != sizeof(payload) || (recv_msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) ||
        memcmp(payload, received, sizeof(payload)))) error = EIO;
out:
    sock_close(sender);
    sock_close(listener);
    if (owned) result->cleanup = probe_remove(dir, name, path, vp, ctx);
    if (vp) vnode_put(vp);
    return error;
}

static __attribute__((noinline)) int
probe_scope(const struct stage *s, const struct mount_spec *spec, vfs_context_t ctx)
{
    const bool files = spec->scope == LOGRAM_FILES;
    const char *name = pudding_logram_ns_spelling(files ? LOGRAM_CURRENT : LOGRAM_SYSLOG);
    struct probe_result result = {.phase = "root"};
    char path[128];
    vnode_t dir = NULLVP;
    int error = probe_lookup(spec->path, &dir, ctx);
    if (!error && (!vnode_isvroot(dir) || vnode_mount(dir) != s->owned)) error = EAUTH;
    if (!error) {
        result.phase = "path";
        int len = snprintf(path, sizeof(path), "%s/%s", spec->path, name);
        if (len < 0 || (size_t)len >= sizeof(path)) error = ENAMETOOLONG;
        else {
            error = files ? probe_file(dir, name, path, ctx, &result) :
                probe_datagram(dir, name, path, ctx, &result);
            int drained = check_empty(dir, ctx);
            if (!result.cleanup) result.cleanup = drained;
        }
    }
    if (dir) vnode_put(dir);
    if (error || result.cleanup) {
        printf("[LOGRAM] selftest phase=%s error=%d cleanup=%d\n", result.phase, error, result.cleanup);
        return error ? error : result.cleanup;
    }
    printf("[LOGRAM] selftest %s verified and clean\n", files ? "file" : "syslog");
    return 0;
}

static int
revert_pair(struct stage *state, vfs_context_t ctx)
{
    int outcome = 0;
    for (unsigned i = sizeof(specs)/sizeof(specs[0]); i-- > 0;) {
        struct stage *s = &state[i];
        if (!s->published) continue;
        mount_t mounted = vnode_mountedhere(s->lower);
        if (!s->owned || mounted != s->owned ||
            memcmp(&vfs_statfs(mounted)->f_fsid, &s->fsid, sizeof(s->fsid))) {
            if (!outcome) outcome = EAUTH;
            continue;
        }
#if CONFIG_MACF
        int error = mac_mount_check_umount(ctx, mounted);
        if (!error) error = vfs_unmountbyfsid(&s->fsid, 0, ctx);
#else
        int error = vfs_unmountbyfsid(&s->fsid, 0, ctx);
#endif
        if (!error && vnode_mountedhere(s->lower)) error = EBUSY;
        if (error && !outcome) outcome = error;
    }
    return outcome;
}

int
pudding_logram_boot_prepare(void)
{
    logram_breadcrumb("entry", 1);
    logram_breadcrumb("lock pre", 2);
    lck_mtx_lock(&logram_mount_lock);
    logram_breadcrumb("lock post", 3);
    bool already = prepared;
    prepared = true;
    lck_mtx_unlock(&logram_mount_lock);
    if (already) {
        logram_breadcrumb("already", 4);
        return EALREADY;
    }
    vfs_context_t ctx = vfs_context_kernel();
    vnode_t root = NULLVP;
    mount_t original = NULL;
    bool busy = false;
    struct stage state[sizeof(specs)/sizeof(specs[0])] = {0};
    logram_breadcrumb("root pre", 10);
    int error = vnode_lookup("/", 0, &root, ctx);
    logram_breadcrumb("root post", 11);
    if (!error) {
        original = vnode_mount(root);
        if (original) {
            logram_breadcrumb("busy pre", 12);
            error = vfs_busy(original, LK_NOWAIT);
            logram_breadcrumb("busy post", 13);
        } else {
            error = EAUTH;
        }
        busy = !error;
    }
    /* Validate both retained lower vnodes before publishing either one. */
    for (unsigned i = 0; !error && i < sizeof(state)/sizeof(state[0]); ++i)
        error = validate_lower(root, original, &specs[i], &state[i], ctx, i);
    for (unsigned i = 0; !error && i < sizeof(state)/sizeof(state[0]); ++i)
        error = install(root, &specs[i], &state[i], ctx, i);
    if (busy) vfs_unbusy(original);
    /* Keep boot setup separate from the current-context I/O witnesses. */
    for (unsigned i = 0; !error && i < sizeof(state)/sizeof(state[0]); ++i) {
        logram_breadcrumb(i ? "probe1 pre" : "probe0 pre", 300 + i * 10);
        error = probe_scope(&state[i], &specs[i], vfs_context_current());
        logram_breadcrumb(i ? "probe1 post" : "probe0 post", 301 + i * 10);
    }
    if (error) {
        int rollback = revert_pair(state, ctx);
        printf("[LOGRAM] setup=%d rollback=%d\n", error, rollback);
        pudding_ufs_hex("[LOGRAM] setup", (uint64_t)(int64_t)error);
        pudding_ufs_hex("[LOGRAM] rollback", (uint64_t)(int64_t)rollback);
        if (rollback) error = rollback;
    } else {
        printf("[LOGRAM] pre-init pair verified\n");
    }
    for (unsigned i = 0; i < sizeof(state)/sizeof(state[0]); ++i) {
        if (state[i].lower) vnode_put(state[i].lower);
        if (state[i].parent) vnode_put(state[i].parent);
    }
    if (root) vnode_put(root);
    pudding_log_pump();
    return error;
}

/* M2b temporarily covers /private/var after this original APFS-backed pair
 * has been validated. Unmount both exact owned filesystems so their approved
 * child vnodes can be recreated on the authenticated tmpfs copy-up. */
int
pudding_logram_unmount_for_var_overlay(void)
{
    lck_mtx_lock(&logram_mount_lock);
    bool ready = prepared;
    lck_mtx_unlock(&logram_mount_lock);
    if (!ready) return pudding_logram_reset_after_var_overlay_failure();

    vfs_context_t ctx = vfs_context_kernel();
    int error = 0;
    for (unsigned i = 0; !error && i < sizeof(specs)/sizeof(specs[0]); ++i) {
        vnode_t mounted_root = NULLVP;
        error = vnode_lookup(specs[i].path, VNODE_LOOKUP_NOFOLLOW, &mounted_root, ctx);
        if (error) break;
        mount_t mounted = vnode_mount(mounted_root);
        vnode_t covered = mounted ? vfs_vnodecovered(mounted) : NULLVP;
        if (!mounted || strcmp(vfs_statfs(mounted)->f_fstypename, LOGRAM_FS) || !covered ||
            vnode_mountedhere(covered) != mounted) {
            error = EAUTH;
        }
        fsid_t fsid = {{0, 0}};
        if (!error) fsid = vfs_statfs(mounted)->f_fsid;
        vnode_put(mounted_root);
        if (!error) {
#if CONFIG_MACF
            error = mac_mount_check_umount(ctx, mounted);
#endif
            if (!error) error = vfs_unmountbyfsid(&fsid, 0, ctx);
        }
    }
    if (!error) {
        lck_mtx_lock(&logram_mount_lock);
        prepared = false;
        ticket = (struct mount_ticket){0};
        lck_mtx_unlock(&logram_mount_lock);
    }
    return error;
}

/* Permit one clean retry only when a failed post-overlay setup left no owned
 * log-RAM mount published at either approved path. */
int
pudding_logram_reset_after_var_overlay_failure(void)
{
    vfs_context_t ctx = vfs_context_kernel();
    for (unsigned i = 0; i < sizeof(specs)/sizeof(specs[0]); ++i) {
        vnode_t vnode = NULLVP;
        int error = vnode_lookup(specs[i].path, VNODE_LOOKUP_NOFOLLOW, &vnode, ctx);
        if (error) return error;
        bool owned = vnode_mount(vnode) &&
            strcmp(vfs_statfs(vnode_mount(vnode))->f_fstypename, LOGRAM_FS) == 0;
        vnode_put(vnode);
        if (owned) return EBUSY;
    }
    lck_mtx_lock(&logram_mount_lock);
    prepared = false;
    ticket = (struct mount_ticket){0};
    lck_mtx_unlock(&logram_mount_lock);
    return 0;
}
