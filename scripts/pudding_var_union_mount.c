#include <libkern/libkern.h>
#include <mach/vm_param.h>
#include <sys/dirent.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/mount_internal.h>
#include <sys/namei.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <sys/vnode_internal.h>
#include <sys/vnode_if.h>

extern int unlink1(vfs_context_t, vnode_t, user_addr_t, enum uio_seg, int);
extern int apfs_synth_mkdir(const char *path);
extern int pudding_tz_authenticated_lower(vnode_t root, vnode_t lower);
extern int pudding_caches_load_tmpfs(void);
extern void pudding_fbcon_mark(const char *text);
extern void pudding_ufs_hex(const char *tag, uint64_t value);
extern void pudding_log_pump(void);
__attribute__((noinline)) int pudding_var_union_boot_prepare(user_addr_t scratch);

static const char var_union_path[] = "/private/var";
static const char var_union_parent_path[] = "/private";
static const char var_union_mobile_tmp[] = "/private/var/mobile/tmp";
static const char var_union_cleaner[] = "/private/var/dirs_cleaner";
static const char var_union_probe_path[] = "/private/var/.puvar-probe";
static const char var_union_probe_name[] = ".puvar-probe";
static const char var_union_lower_probe[] = "/private/var/db/com.apple.xpc.launchd";
static const char var_union_log_path[] = "/private/var/log";

/* Keep execution enabled for app/container paths; suppress device and set-ID semantics. */
#define VAR_UNION_FLAGS (MNT_UNION | MNT_NOSUID | MNT_NODEV)
#define VAR_UNION_BYTES (384u * 1024u * 1024u)
#define VAR_UNION_NODES 32768u
#define VAR_UNION_READDIR_CHUNK 1024u
#define VAR_UNION_READDIR_LIMIT 64u

struct pudding_var_union_tmpfs_args {
    uint64_t max_pages;
    uint64_t max_nodes;
    uint64_t flags;
};
_Static_assert(sizeof(struct pudding_var_union_tmpfs_args) == 24, "21H461 tmpfs mount ABI");

static void
var_union_rc(const char *name, int error)
{
    pudding_ufs_hex(name, (uint64_t)(int64_t)error);
}

static int
var_union_ensure_lower_dir(vnode_t root, mount_t lower_mount, const char *path,
    vfs_context_t ctx)
{
    vnode_t directory = NULLVP;
    int error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &directory, ctx);
    if (error == ENOENT) {
        error = apfs_synth_mkdir(path);
        var_union_rc("PUVAR synth mountpoint rc", error);
        if (error) return error;
        error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &directory, ctx);
    }
    if (!error && (!vnode_isdir(directory) || vnode_mount(directory) != lower_mount ||
        pudding_tz_authenticated_lower(root, directory) != 0)) error = EAUTH;
    if (directory) vnode_put(directory);
    return error;
}

__attribute__((noinline)) static int
var_union_probe_rw(vnode_t directory, vfs_context_t ctx, int *cleanup_result)
{
    static const char payload[] = "pudding-var-union-rw-probe";
    char received[sizeof(payload)] = {0};
    vnode_t file = NULLVP, existing = NULLVP, check = NULLVP;
    int remaining = -1, error, cleanup_error = 0, close_error = 0, delete_error = 0;
    *cleanup_result = 0;

    error = vnode_lookup(var_union_probe_path, VNODE_LOOKUP_NOFOLLOW, &existing, ctx);
    if (!error) {
        vnode_put(existing);
        var_union_rc("PUVAR probe create rc", EEXIST);
        return EEXIST;
    }
    if (error != ENOENT) {
        var_union_rc("PUVAR probe create rc", error);
        return error;
    }
    error = vnode_open(var_union_probe_path, FREAD | FWRITE | O_CREAT | O_EXCL | O_NOFOLLOW,
        0600, 0, &file, ctx);
    var_union_rc("PUVAR probe create rc", error);
    if (error) return error;
    if (vnode_vtype(file) != VREG || vnode_mount(file) != vnode_mount(directory)) {
        error = EAUTH;
        var_union_rc("PUVAR probe vnode rc", error);
        goto cleanup;
    }
    error = vn_rdwr(UIO_WRITE, file, (char *)payload, sizeof(payload), 0,
        UIO_SYSSPACE, 0, vfs_context_ucred(ctx), &remaining, vfs_context_proc(ctx));
    if (!error && remaining != 0) error = EIO;
    var_union_rc("PUVAR probe write rc", error);
    if (error) goto cleanup;
    remaining = -1;
    error = vn_rdwr(UIO_READ, file, received, sizeof(received), 0,
        UIO_SYSSPACE, 0, vfs_context_ucred(ctx), &remaining, vfs_context_proc(ctx));
    if (!error && (remaining != 0 || memcmp(payload, received, sizeof(payload)) != 0)) error = EIO;
    var_union_rc("PUVAR probe read rc", error);

cleanup:
    delete_error = unlink1(ctx, directory, CAST_USER_ADDR_T(var_union_probe_name), UIO_SYSSPACE, 0);
    var_union_rc("PUVAR probe delete first rc", delete_error);
    if (file) {
        close_error = vnode_close(file, FREAD | FWRITE, ctx);
        var_union_rc("PUVAR probe close rc", close_error);
    }
    {
        int lookup_error = vnode_lookup(var_union_probe_path, VNODE_LOOKUP_NOFOLLOW, &check, ctx);
        if (!lookup_error) {
            if (vnode_mount(check) == vnode_mount(directory)) {
                vnode_put(check);
                check = NULLVP;
                int retry_error = unlink1(ctx, directory,
                    CAST_USER_ADDR_T(var_union_probe_name), UIO_SYSSPACE, 0);
                var_union_rc("PUVAR probe delete retry rc", retry_error);
                lookup_error = vnode_lookup(var_union_probe_path, VNODE_LOOKUP_NOFOLLOW, &check, ctx);
                if (!lookup_error) {
                    vnode_put(check);
                    check = NULLVP;
                    delete_error = retry_error ? retry_error : EEXIST;
                } else if (lookup_error == ENOENT) {
                    delete_error = 0;
                } else {
                    delete_error = lookup_error;
                }
            } else {
                vnode_put(check);
                check = NULLVP;
                delete_error = EAUTH;
            }
        } else if (lookup_error == ENOENT) {
            delete_error = 0;
        } else {
            delete_error = lookup_error;
        }
        var_union_rc("PUVAR probe delete verify rc", lookup_error == ENOENT ? 0 :
            (lookup_error == 0 ? EEXIST : lookup_error));
    }
    var_union_rc("PUVAR probe delete rc", delete_error);
    if (check) vnode_put(check);
    cleanup_error = close_error ? close_error : delete_error;
    *cleanup_result = cleanup_error;
    if (!error) error = cleanup_error;
    return error;
}

__attribute__((noinline)) static int
var_union_readdir_scan(vnode_t directory, const char *expected, vfs_context_t ctx,
    int *found_out, int *eof_out)
{
    off_t offset = 0;
    size_t expected_length = strlen(expected);
    *found_out = 0;
    *eof_out = 0;
    for (unsigned int attempt = 0; attempt < VAR_UNION_READDIR_LIMIT; attempt++) {
        uint8_t bytes[VAR_UNION_READDIR_CHUNK] __attribute__((aligned(8))) = {0};
        UIO_STACKBUF(uio_buf, 1);
        uio_t uio = uio_createwithbuffer(1, offset, UIO_SYSSPACE, UIO_READ,
            &uio_buf[0], sizeof(uio_buf));
        int eofflag = 0, numdirent = 0, error;
        size_t used, cursor;
        off_t next;
        if (uio == NULL) return ENOMEM;
        uio_addiov(uio, CAST_USER_ADDR_T(bytes), sizeof(bytes));
        error = VNOP_READDIR(directory, uio, 0, &eofflag, &numdirent, ctx);
        used = sizeof(bytes) - (size_t)uio_resid(uio);
        next = uio_offset(uio);
        uio_free(uio);
        if (error) return error;
        cursor = 0;
        while (cursor + offsetof(struct dirent, d_name) < used) {
            struct dirent *entry = (struct dirent *)(bytes + cursor);
            size_t record_length = entry->d_reclen;
            if (record_length < offsetof(struct dirent, d_name) + 1 ||
                record_length > used - cursor) return EIO;
            if (entry->d_namlen == expected_length &&
                memcmp(entry->d_name, expected, expected_length) == 0) *found_out = 1;
            cursor += record_length;
        }
        if (eofflag) {
            *eof_out = 1;
            return 0;
        }
        if (next <= offset) return EIO;
        offset = next;
    }
    return ELOOP;
}

__attribute__((noinline)) static int
var_union_probe_readdir(vnode_t upper, vfs_context_t ctx)
{
    vnode_t lower = NULLVP;
    int upper_found = 0, upper_eof = 0, lower_found = 0, lower_eof = 0;
    int error = var_union_readdir_scan(upper, var_union_probe_name, ctx, &upper_found, &upper_eof);
    var_union_rc("PUVAR readdir upper rc", error);
    pudding_ufs_hex("PUVAR readdir upper probe visible", (uint64_t)upper_found);
    pudding_ufs_hex("PUVAR readdir upper eof", (uint64_t)upper_eof);
    if (error) return error;
    if (!upper_found || !upper_eof) return EAUTH;
    error = lookup_traverse_union(upper, &lower, ctx);
    var_union_rc("PUVAR readdir lower lookup rc", error);
    if (error) return error;
    error = var_union_readdir_scan(lower, "db", ctx, &lower_found, &lower_eof);
    var_union_rc("PUVAR readdir lower rc", error);
    pudding_ufs_hex("PUVAR readdir lower db visible", (uint64_t)lower_found);
    pudding_ufs_hex("PUVAR readdir lower eof", (uint64_t)lower_eof);
    vnode_put(lower);
    if (!error && (!lower_found || !lower_eof)) error = EAUTH;
    var_union_rc("PUVAR readdir lower fallback rc", error);
    return error;
}

__attribute__((noinline)) int
pudding_var_union_boot_prepare(user_addr_t scratch)
{
    const struct pudding_var_union_tmpfs_args args = {
        .max_pages = VAR_UNION_BYTES / PAGE_SIZE,
        .max_nodes = VAR_UNION_NODES,
    };
    vfs_context_t ctx = vfs_context_kernel();
    vnode_t root = NULLVP, parent = NULLVP, lower = NULLVP, mounted = NULLVP;
    vnode_t lower_probe = NULLVP, log_directory = NULLVP;
    mount_t mount = NULL;
    int error = 0, mount_error = ECANCELED, probe_error, cleanup_error;
    const char *phase = "scratch";

    pudding_fbcon_mark("[PUVAR] prepare begin\n");
    if (scratch == USER_ADDR_NULL) {
        error = EINVAL;
        goto out;
    }
    phase = "root";
    error = vnode_lookup("/", 0, &root, ctx);
    if (error) goto out;
    phase = "parent";
    error = vnode_lookup(var_union_parent_path, VNODE_LOOKUP_NOFOLLOW, &parent, ctx);
    if (error) goto out;
    phase = "lower";
    error = vnode_lookup(var_union_path, VNODE_LOOKUP_NOFOLLOW, &lower, ctx);
    if (error) goto out;
    if (!vnode_isdir(parent) || !vnode_isdir(lower) || vnode_mount(parent) != vnode_mount(lower) ||
        pudding_tz_authenticated_lower(root, lower) != 0) {
        error = EAUTH;
        goto out;
    }
    if (vnode_mountedhere(lower) != NULL) {
        error = EBUSY;
        goto out;
    }
    phase = "preserve-tempdirs-targets";
    error = var_union_ensure_lower_dir(root, vnode_mount(lower), var_union_mobile_tmp, ctx);
    var_union_rc("PUVAR mobile tmp target rc", error);
    if (error) goto out;
    error = var_union_ensure_lower_dir(root, vnode_mount(lower), var_union_cleaner, ctx);
    var_union_rc("PUVAR dirs cleaner target rc", error);
    if (error) goto out;
    phase = "load-tmpfs";
    error = pudding_caches_load_tmpfs();
    var_union_rc("PUVAR tmpfs load rc", error);
    if (error) goto out;
    phase = "copy-args";
    error = copyout(&args, scratch, sizeof(args));
    if (error) goto out;
    phase = "mount";
    mount_error = kernel_mount("tmpfs", parent, lower, var_union_path,
        CAST_DOWN(void *, scratch), sizeof(args), VAR_UNION_FLAGS, 0, ctx);
    var_union_rc("PUVAR mount rc", mount_error);
    error = mount_error;
    if (error) goto out;

    phase = "readback";
    mount = vnode_mountedhere(lower);
    error = vnode_lookup(var_union_path, VNODE_LOOKUP_NOFOLLOW, &mounted, ctx);
    var_union_rc("PUVAR readback lookup rc", error);
    if (!error && (!mount || !vnode_isvroot(mounted) || vnode_mount(mounted) != mount)) error = EAUTH;
    if (!error) {
        const struct vfsstatfs *stats = vfs_statfs(mount);
        int flags = vfs_flags(mount);
        pudding_fbcon_mark("[PUVAR] statfs fstype=");
        pudding_fbcon_mark(stats->f_fstypename);
        pudding_fbcon_mark("\n");
        pudding_ufs_hex("PUVAR statfs flags", (uint64_t)(uint32_t)flags);
        if (strcmp(stats->f_fstypename, "tmpfs") != 0 ||
            (flags & (VAR_UNION_FLAGS | MNT_RDONLY)) != VAR_UNION_FLAGS) error = EAUTH;
    }
    var_union_rc("PUVAR statfs rc", error);
    if (error) goto out;

    phase = "probe-rw";
    probe_error = var_union_probe_rw(mounted, ctx, &cleanup_error);
    var_union_rc("PUVAR probe rw rc", probe_error);
    var_union_rc("PUVAR probe cleanup rc", cleanup_error);
    if (probe_error && !error) error = probe_error;
    phase = "probe-lower-visibility";
    probe_error = vnode_lookup(var_union_lower_probe, VNODE_LOOKUP_NOFOLLOW, &lower_probe, ctx);
    if (!probe_error && (!vnode_isdir(lower_probe) || vnode_mount(lower_probe) == NULL ||
        vnode_mount(lower_probe) == mount ||
        strcmp(vfs_statfs(vnode_mount(lower_probe))->f_fstypename, "apfs") != 0)) probe_error = EAUTH;
    var_union_rc("PUVAR lower visible rc", probe_error);
    pudding_ufs_hex("PUVAR lower visible", (uint64_t)(probe_error == 0));
    if (lower_probe) {
        vnode_put(lower_probe);
        lower_probe = NULLVP;
    }
    if (probe_error && !error) error = probe_error;
    phase = "probe-readdir-merge";
    probe_error = var_union_probe_readdir(mounted, ctx);
    if (probe_error && !error) error = probe_error;
    phase = "probe-logram";
    probe_error = vnode_lookup(var_union_log_path, VNODE_LOOKUP_NOFOLLOW, &log_directory, ctx);
    if (!probe_error && (!vnode_isvroot(log_directory) || vnode_mount(log_directory) == NULL ||
        strcmp(vfs_statfs(vnode_mount(log_directory))->f_fstypename, "pudding_logram") != 0)) probe_error = EAUTH;
    if (!probe_error) {
        pudding_fbcon_mark("[PUVAR] log fstype=");
        pudding_fbcon_mark(vfs_statfs(vnode_mount(log_directory))->f_fstypename);
        pudding_fbcon_mark("\n");
    }
    var_union_rc("PUVAR log access rc", probe_error);
    pudding_ufs_hex("PUVAR log accessible", (uint64_t)(probe_error == 0));
    if (probe_error && !error) error = probe_error;
    phase = "probe-complete";
out:
    if (mount_error == ECANCELED) var_union_rc("PUVAR mount rc", ECANCELED);
    pudding_fbcon_mark(error ? "[PUVAR] failed phase=" : "[PUVAR] complete phase=");
    pudding_fbcon_mark(phase);
    pudding_fbcon_mark("\n");
    var_union_rc("PUVAR rc", error);
    if (log_directory) vnode_put(log_directory);
    if (lower_probe) vnode_put(lower_probe);
    if (mounted) vnode_put(mounted);
    if (lower) vnode_put(lower);
    if (parent) vnode_put(parent);
    if (root) vnode_put(root);
    pudding_log_pump();
    return error;
}
