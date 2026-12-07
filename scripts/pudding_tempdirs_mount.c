#include <libkern/libkern.h>
#include <mach/vm_param.h>
#include <sys/errno.h>
#include <sys/mount_internal.h>
#include <sys/namei.h>
#include <sys/systm.h>
#include <sys/vnode_internal.h>

static const char tempdirs_mobile[] = "/private/var/mobile/tmp";
static const char tempdirs_mobile_parent[] = "/private/var/mobile";
static const char tempdirs_cleaner[] = "/private/var/dirs_cleaner";
static const char tempdirs_data_volume[] = "/System/Volumes/Data";

#define TEMPDIRS_FLAGS (MNT_NOEXEC | MNT_NOSUID | MNT_NODEV)
#define TEMPDIRS_MOBILE_BYTES (16u * 1024u * 1024u)
#define TEMPDIRS_CLEANER_BYTES (2u * 1024u * 1024u)

struct pudding_tempdirs_tmpfs_args {
    uint64_t max_pages;
    uint64_t max_nodes;
    uint64_t flags;
};

_Static_assert(sizeof(struct pudding_tempdirs_tmpfs_args) == 24, "21H461 tmpfs mount ABI");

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
__attribute__((noinline)) int pudding_tempdirs_boot_prepare(user_addr_t scratch);

static int
tempdirs_mount_one(vnode_t root, vnode_t parent, const char *path, uint64_t bytes,
    uint64_t nodes, user_addr_t scratch, vfs_context_t ctx, mount_t *mounted_out)
{
    vnode_t existing = NULLVP, lower = NULLVP, mounted = NULLVP;
    const struct pudding_tempdirs_tmpfs_args args = {
        .max_pages = bytes / PAGE_SIZE,
        .max_nodes = nodes,
    };
    int error;

    *mounted_out = NULL;
    pudding_fbcon_mark("[PUTMP] phase=check-absent\n");
    error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &existing, ctx);
    if (!error) {
        lower = existing;
        existing = NULLVP;
    } else {
        if (error != ENOENT) return error;
        pudding_fbcon_mark("[PUTMP] phase=synthesize\n");
        error = apfs_synth_mkdir(path);
        if (error) return error;
        error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &lower, ctx);
        if (error) return error;
    }
    if (!vnode_isdir(lower) || vnode_mount(lower) != vnode_mount(parent) ||
        (!pudding_var_overlay_owns(lower) && pudding_tz_authenticated_lower(root, lower) != 0)) {
        error = EAUTH;
        goto out;
    }
    if (vnode_mountedhere(lower) != NULL) {
        error = EBUSY;
        goto out;
    }

    pudding_fbcon_mark("[PUTMP] phase=copy-args\n");
    error = copyout(&args, scratch, sizeof(args));
    if (error) goto out;
    pudding_fbcon_mark("[PUTMP] phase=mount\n");
    error = kernel_mount("tmpfs", parent, lower, path, CAST_DOWN(void *, scratch),
        sizeof(args), TEMPDIRS_FLAGS, 0, ctx);
    if (error) goto out;

    pudding_fbcon_mark("[PUTMP] phase=readback\n");
    mount_t mount = vnode_mountedhere(lower);
    error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &mounted, ctx);
    if (!error && (!mount || !vnode_isvroot(mounted) || vnode_mount(mounted) != mount ||
        strcmp(vfs_statfs(mount)->f_fstypename, "tmpfs") != 0 ||
        (vfs_flags(mount) & (TEMPDIRS_FLAGS | MNT_RDONLY)) != TEMPDIRS_FLAGS)) {
        error = EAUTH;
    }
    if (error) {
        if (mounted) {
            vnode_put(mounted);
            mounted = NULLVP;
        }
        if (mount && strcmp(vfs_statfs(mount)->f_fstypename, "tmpfs") == 0) {
            fsid_t fsid = vfs_statfs(mount)->f_fsid;
            int rollback = vfs_unmountbyfsid(&fsid, 0, ctx);
            pudding_fbcon_mark(rollback ? "[PUTMP] rollback failed\n" :
                "[PUTMP] rollback complete\n");
            if (rollback) pudding_ufs_hex("PUTMP rollback rc", (uint64_t)(int64_t)rollback);
        }
        goto out;
    }

    *mounted_out = mount;
    pudding_fbcon_mark("[PUTMP] mount rw verified\n");
out:
    if (mounted) vnode_put(mounted);
    if (lower) vnode_put(lower);
    if (existing) vnode_put(existing);
    return error;
}

static void
tempdirs_probe_getattr(const char *label, const char *path, vfs_context_t ctx)
{
    vnode_t vnode = NULLVP;
    struct vnode_attr attr;
    int error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &vnode, ctx);

    pudding_fbcon_mark(label);
    if (!error) {
        VATTR_INIT(&attr);
        VATTR_WANTED(&attr, va_type);
        VATTR_WANTED(&attr, va_uid);
        VATTR_WANTED(&attr, va_gid);
        VATTR_WANTED(&attr, va_mode);
        VATTR_WANTED(&attr, va_dataprotect_class);
        error = vnode_getattr(vnode, &attr, ctx);
        if (!error) {
            pudding_ufs_hex("PUTMP attr supported", attr.va_supported);
            pudding_ufs_hex("PUTMP attr type", attr.va_type);
        }
        vnode_put(vnode);
    }
    pudding_ufs_hex("PUTMP attr rc", (uint64_t)(int64_t)error);
}
int
pudding_tempdirs_boot_prepare(user_addr_t scratch)
{
    if (scratch == USER_ADDR_NULL) {
        pudding_fbcon_mark("[PUTMP] scratch unavailable\n");
        return EINVAL;
    }

    vfs_context_t ctx = vfs_context_kernel();
    vnode_t root = NULLVP, parent = NULLVP, mobile_parent = NULLVP, existing = NULLVP;
    mount_t mobile_mount = NULL, cleaner_mount = NULL;
    int error;
    const char *phase = "root";

    pudding_fbcon_mark("[PUTMP] prepare begin\n");
    error = vnode_lookup("/", 0, &root, ctx);
    if (error) goto out;
    phase = "data-absent";
    error = vnode_lookup(tempdirs_data_volume, VNODE_LOOKUP_NOFOLLOW, &existing, ctx);
    if (!error) {
        vnode_put(existing);
        existing = NULLVP;
        error = EBUSY;
        goto out;
    }
    if (error != ENOENT) goto out;

    phase = "var";
    error = vnode_lookup("/private/var", VNODE_LOOKUP_NOFOLLOW, &parent, ctx);
    if (error) goto out;
    if (vnode_mount(parent) && (vfs_flags(vnode_mount(parent)) & MNT_UNION)) {
        vnode_t lower_parent = NULLVP;
        error = lookup_traverse_union(parent, &lower_parent, ctx);
        if (error) goto out;
        vnode_put(parent);
        parent = lower_parent;
    }
    if (!vnode_isdir(parent) || (!pudding_var_overlay_owns(parent) &&
        pudding_tz_authenticated_lower(root, parent) != 0)) {
        error = EAUTH;
        goto out;
    }
    phase = "load-tmpfs";
    error = pudding_caches_load_tmpfs();
    if (error) goto out;

    phase = "mobile-parent";
    error = vnode_lookup(tempdirs_mobile_parent, VNODE_LOOKUP_NOFOLLOW, &mobile_parent, ctx);
    if (error) goto out;
    if (!vnode_isdir(mobile_parent) || vnode_mount(mobile_parent) != vnode_mount(parent) ||
        (!pudding_var_overlay_owns(mobile_parent) &&
        pudding_tz_authenticated_lower(root, mobile_parent) != 0)) {
        error = EAUTH;
        goto out;
    }

    phase = "mobile-tmp";
    error = tempdirs_mount_one(root, mobile_parent, tempdirs_mobile, TEMPDIRS_MOBILE_BYTES,
        4096, scratch, ctx, &mobile_mount);
    if (error) goto rollback;
    {
        vnode_t mobile_root = NULLVP;
        int attr_err = vnode_lookup(tempdirs_mobile, VNODE_LOOKUP_NOFOLLOW, &mobile_root, ctx);
        if (!attr_err) {
            struct vnode_attr attr;
            VATTR_INIT(&attr);
            VATTR_SET(&attr, va_uid, 501);
            VATTR_SET(&attr, va_gid, 501);
            VATTR_SET(&attr, va_mode, 01777);
            attr_err = vnode_setattr(mobile_root, &attr, ctx);
            vnode_put(mobile_root);
        }
        pudding_ufs_hex("PUTMP mobile attr rc", (uint64_t)(int64_t)attr_err);
        if (attr_err) {
            error = attr_err;
            goto rollback;
        }
    }

    phase = "dirs-cleaner";
    error = tempdirs_mount_one(root, parent, tempdirs_cleaner, TEMPDIRS_CLEANER_BYTES,
        1024, scratch, ctx, &cleaner_mount);
    if (error) goto rollback;
    tempdirs_probe_getattr("[PUTMP] getattr probe run\n", "/private/var/run", ctx);
    tempdirs_probe_getattr("[PUTMP] getattr probe mobile/tmp\n", tempdirs_mobile, ctx);
    pudding_fbcon_mark("[PUTMP] mobile/tmp and dirs_cleaner ready\n");
    goto out;

rollback:
    if (cleaner_mount) {
        fsid_t fsid = vfs_statfs(cleaner_mount)->f_fsid;
        int rollback_error = vfs_unmountbyfsid(&fsid, 0, ctx);
        pudding_fbcon_mark(rollback_error ? "[PUTMP] cleaner rollback failed\n" :
            "[PUTMP] cleaner rollback complete\n");
        if (rollback_error) pudding_ufs_hex("PUTMP cleaner rollback rc",
            (uint64_t)(int64_t)rollback_error);
    }
    if (mobile_mount) {
        fsid_t fsid = vfs_statfs(mobile_mount)->f_fsid;
        int rollback_error = vfs_unmountbyfsid(&fsid, 0, ctx);
        pudding_fbcon_mark(rollback_error ? "[PUTMP] mobile rollback failed\n" :
            "[PUTMP] mobile rollback complete\n");
        if (rollback_error) pudding_ufs_hex("PUTMP mobile rollback rc",
            (uint64_t)(int64_t)rollback_error);
    }
out:
    pudding_fbcon_mark(error ? "[PUTMP] failed phase=" : "[PUTMP] complete phase=");
    pudding_fbcon_mark(phase);
    pudding_fbcon_mark("\n");
    pudding_ufs_hex("PUTMP rc", (uint64_t)(int64_t)error);
    if (existing) vnode_put(existing);
    if (mobile_parent) vnode_put(mobile_parent);
    if (parent) vnode_put(parent);
    if (root) vnode_put(root);
    return error;
}
