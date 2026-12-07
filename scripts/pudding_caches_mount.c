#include <libkern/libkern.h>
#include <mach/vm_param.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/mount_internal.h>
#include <sys/namei.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <sys/vnode_internal.h>

extern int unlink1(vfs_context_t, vnode_t, user_addr_t, enum uio_seg, int);

static const char caches_library[] = "/private/var/root/Library";
static const char caches_preferences[] = "/private/var/root/Library/Preferences";
static const char caches_mountpoint[] = "/private/var/root/Library/Caches";

#define CACHES_FLAGS (MNT_NOEXEC | MNT_NOSUID | MNT_NODEV)
#define CACHES_BYTES (32u * 1024u * 1024u)
#define CACHES_SYNTH_BASE UINT64_C(0x0ffffffffffff000)

struct pudding_caches_tmpfs_args {
    uint64_t max_pages;
    uint64_t max_nodes;
    uint64_t flags;
};

_Static_assert(sizeof(struct pudding_caches_tmpfs_args) == 24, "21H461 tmpfs mount ABI");
_Static_assert(offsetof(struct vfs_fsentry, vfe_fsname) == 28, "21H461 vfs_fsadd name ABI");
_Static_assert(offsetof(struct vfs_fsentry, vfe_flags) == 44, "21H461 vfs_fsadd flags ABI");
_Static_assert(offsetof(struct vfsstatfs, f_mntfromname) == 0x460, "21H461 tmpfs statfs ABI");
_Static_assert(offsetof(struct vnode_attr, va_uid) == 0x44 &&
    offsetof(struct vnode_attr, va_gid) == 0x48 &&
    offsetof(struct vnode_attr, va_mode) == 0x4c, "21H461 tmpfs covered vnode ABI");

extern int apfs_synth_mkdir(const char *path);
extern int pudding_tz_authenticated_lower(vnode_t root, vnode_t lower);
#if defined(PUDDING_VAR_OVERLAY_ENABLED) && PUDDING_VAR_OVERLAY_ENABLED
extern int pudding_var_overlay_owns(vnode_t vnode);
#else
#define pudding_var_overlay_owns(vnode) 0
#endif
extern int pudding_caches_load_tmpfs(void);
extern void pudding_fbcon_mark(const char *text);
extern void pudding_ufs_hex(const char *tag, uint64_t value);
__attribute__((noinline)) int pudding_caches_boot_prepare(user_addr_t scratch);

static void
caches_trace_phase(const char *phase)
{
    pudding_fbcon_mark("[PUCACHE] phase=");
    pudding_fbcon_mark(phase);
    pudding_fbcon_mark("\n");
}

static int
caches_probe_tmpfs(vnode_t directory, vfs_context_t ctx, int *cleanup_result)
{
    static const char name[] = ".pucache-probe";
    static const char path[] = "/private/var/root/Library/Caches/.pucache-probe";
    static const char payload[] = "pudding-caches-rw-probe";
    char received[sizeof(payload)] = {0};
    vnode_t file = NULLVP, check = NULLVP;
    kauth_cred_t cred = vfs_context_ucred(ctx);
    proc_t process = vfs_context_proc(ctx);
    int remaining = -1;
    bool created = false;
    int error;
    *cleanup_result = 0;

    caches_trace_phase("probe-absent");
    error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &check, ctx);
    if (!error) {
        vnode_put(check);
        return EEXIST;
    }
    if (error != ENOENT) return error;

    caches_trace_phase("probe-create");
    error = vnode_open(path, FREAD | FWRITE | O_CREAT | O_EXCL | O_NOFOLLOW,
        0600, 0, &file, ctx);
    if (error) return error;
    created = true;
    if (vnode_vtype(file) != VREG || vnode_mount(file) != vnode_mount(directory)) {
        error = EAUTH;
        goto cleanup;
    }

    caches_trace_phase("probe-write");
    error = vn_rdwr(UIO_WRITE, file, (char *)payload, sizeof(payload), 0,
        UIO_SYSSPACE, 0, cred, &remaining, process);
    if (!error && remaining != 0) error = EIO;
    if (error) goto cleanup;

    caches_trace_phase("probe-read");
    remaining = -1;
    error = vn_rdwr(UIO_READ, file, received, sizeof(received), 0,
        UIO_SYSSPACE, 0, cred, &remaining, process);
    if (!error && (remaining != 0 || memcmp(payload, received, sizeof(payload)))) error = EIO;

cleanup:
    caches_trace_phase("probe-cleanup");
    if (created) {
        int cleanup_error = unlink1(ctx, directory, CAST_USER_ADDR_T(name), UIO_SYSSPACE, 0);
        if (cleanup_error) *cleanup_result = cleanup_error;
    }
    if (file) {
        int close_error = vnode_close(file, FREAD | FWRITE, ctx);
        if (!*cleanup_result) *cleanup_result = close_error;
    }
    if (created) {
        int lookup_error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &check, ctx);
        if (!lookup_error) {
            if (vnode_mount(check) == vnode_mount(directory)) {
                vnode_put(check);
                check = NULLVP;
                int retry_error = unlink1(ctx, directory, CAST_USER_ADDR_T(name), UIO_SYSSPACE, 0);
                if (!*cleanup_result) *cleanup_result = retry_error;
                lookup_error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &check, ctx);
                if (!lookup_error) {
                    vnode_put(check);
                    check = NULLVP;
                    if (!*cleanup_result) *cleanup_result = EEXIST;
                } else if (lookup_error != ENOENT && !*cleanup_result) {
                    *cleanup_result = lookup_error;
                }
            } else {
                vnode_put(check);
                check = NULLVP;
                if (!*cleanup_result) *cleanup_result = EAUTH;
            }
        } else if (lookup_error != ENOENT && !*cleanup_result) {
            *cleanup_result = lookup_error;
        }
    }
    return error;
}

static int
caches_apfs_dir(vnode_t root, const char *path, uint64_t expected,
    vnode_t *out, vfs_context_t ctx)
{
    int error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, out, ctx);
    if (error) return error;
    if (!vnode_isdir(*out)) return ENOTDIR;
    if (pudding_var_overlay_owns(*out)) return 0;
    error = pudding_tz_authenticated_lower(root, *out);
    if (error) return error;

    struct vnode_attr attrs;
    VATTR_INIT(&attrs);
    VATTR_WANTED(&attrs, va_fileid);
    error = vnode_getattr(*out, &attrs, ctx);
    if (error) return error;
    if (!VATTR_IS_SUPPORTED(&attrs, va_fileid)) return ENOTSUP;
    return (expected ? attrs.va_fileid == expected : attrs.va_fileid >= CACHES_SYNTH_BASE) ? 0 : EAUTH;
}

int
pudding_caches_boot_prepare(user_addr_t scratch)
{
    if (scratch == USER_ADDR_NULL) {
        pudding_fbcon_mark("[PUCACHE] scratch unavailable\n");
        pudding_ufs_hex("PUCACHE rc", EINVAL);
        return EINVAL;
    }
    const struct pudding_caches_tmpfs_args args = {
        .max_pages = CACHES_BYTES / PAGE_SIZE,
        .max_nodes = 1024,
    };
    vfs_context_t ctx = vfs_context_kernel();
    vnode_t root = NULLVP, library = NULLVP, preferences = NULLVP, existing = NULLVP;
    vnode_t lower = NULLVP, mounted = NULLVP, sibling = NULLVP;
    const char *phase = "root";

    pudding_fbcon_mark("[PUCACHE] prepare begin\n");
    caches_trace_phase(phase);
    int error = vnode_lookup("/", 0, &root, ctx);
    if (error) goto out;
    phase = "library";
    caches_trace_phase(phase);
    error = caches_apfs_dir(root, caches_library, UINT64_C(1152921500312245341), &library, ctx);
    if (error) goto out;
    phase = "preferences";
    caches_trace_phase(phase);
    error = caches_apfs_dir(root, caches_preferences, UINT64_C(1152921500312245342), &preferences, ctx);
    if (error) goto out;
    phase = "check-absent";
    caches_trace_phase(phase);
    error = vnode_lookup(caches_mountpoint, VNODE_LOOKUP_NOFOLLOW, &existing, ctx);
    if (!error && pudding_var_overlay_owns(existing) && vnode_isdir(existing)) {
        vnode_put(existing);
        existing = NULLVP;
        error = 0;
    } else if (!error) {
        error = EEXIST;
        goto out;
    } else if (error != ENOENT) {
        goto out;
    }
    phase = "copy-args";
    caches_trace_phase(phase);
    error = copyout(&args, scratch, sizeof(args));
    if (error) goto out;
    phase = "load-tmpfs";
    caches_trace_phase(phase);
    error = pudding_caches_load_tmpfs();
    if (error) goto out;
    phase = "synth";
    caches_trace_phase(phase);
    error = pudding_var_overlay_owns(library) ? 0 : apfs_synth_mkdir(caches_mountpoint);
    if (error) goto out;
    phase = "verify-covered";
    caches_trace_phase(phase);
    error = caches_apfs_dir(root, caches_mountpoint, 0, &lower, ctx);
    if (error) goto out;
    if (vnode_mountedhere(lower)) {
        error = EBUSY;
        goto out;
    }
    phase = "mount";
    caches_trace_phase(phase);
    error = kernel_mount("tmpfs", library, lower, caches_mountpoint,
        CAST_DOWN(void *, scratch), sizeof(args), CACHES_FLAGS, 0, ctx);
    if (error) goto out;

    phase = "readback";
    caches_trace_phase(phase);
    mount_t mount = vnode_mountedhere(lower);
    error = vnode_lookup(caches_mountpoint, VNODE_LOOKUP_NOFOLLOW, &mounted, ctx);
    if (!error && (!mount || !vnode_isvroot(mounted) || vnode_mount(mounted) != mount ||
        strcmp(vfs_statfs(mount)->f_fstypename, "tmpfs") != 0 ||
        (vfs_flags(mount) & (CACHES_FLAGS | MNT_RDONLY)) != CACHES_FLAGS)) error = EAUTH;
    if (!error) {
        error = vnode_lookup(caches_preferences, VNODE_LOOKUP_NOFOLLOW, &sibling, ctx);
        if (!error && sibling != preferences) error = EAUTH;
    }
    if (error && mount && strcmp(vfs_statfs(mount)->f_fstypename, "tmpfs") == 0) {
        fsid_t fsid = vfs_statfs(mount)->f_fsid;
        if (mounted) vnode_put(mounted);
        mounted = NULLVP;
        int rollback = vfs_unmountbyfsid(&fsid, 0, ctx);
        if (rollback) {
            pudding_fbcon_mark("[PUCACHE] rollback failed\n");
            pudding_ufs_hex("PUCACHE rollback rc", (uint64_t)(int64_t)rollback);
        } else {
            pudding_fbcon_mark("[PUCACHE] rollback complete\n");
        }
    }
    if (!error) {
        phase = "probe";
        int probe_cleanup = 0;
        error = caches_probe_tmpfs(mounted, ctx, &probe_cleanup);
        if (probe_cleanup) {
            pudding_fbcon_mark("[PUCACHE] probe cleanup failed\n");
            pudding_ufs_hex("PUCACHE probe cleanup rc", (uint64_t)(int64_t)probe_cleanup);
            if (!error) error = probe_cleanup;
        }
        if (error) {
            mount_t failed_mount = vnode_mount(mounted);
            fsid_t failed_fsid = vfs_statfs(failed_mount)->f_fsid;
            vnode_put(mounted);
            mounted = NULLVP;
            int rollback = vfs_unmountbyfsid(&failed_fsid, 0, ctx);
            pudding_fbcon_mark(rollback ? "[PUCACHE] probe rollback failed\n" :
                "[PUCACHE] probe rollback complete\n");
            if (rollback) pudding_ufs_hex("PUCACHE probe rollback rc", (uint64_t)(int64_t)rollback);
            goto out;
        }
        pudding_fbcon_mark("[PUCACHE] tmpfs mounted rw ok; probe removed; Preferences unchanged\n");
    }
out:
    pudding_fbcon_mark(error ? "[PUCACHE] failed phase=" : "[PUCACHE] complete phase=");
    pudding_fbcon_mark(phase);
    pudding_fbcon_mark("\n");
    pudding_ufs_hex("PUCACHE rc", (uint64_t)(int64_t)error);
    if (sibling) vnode_put(sibling);
    if (mounted) vnode_put(mounted);
    if (lower) vnode_put(lower);
    if (existing) vnode_put(existing);
    if (preferences) vnode_put(preferences);
    if (library) vnode_put(library);
    if (root) vnode_put(root);
    return error;
}
