/* M2b: populate a writable tmpfs copy of the pinned 21H461 /private/var tree. */
#include <libkern/libkern.h>
#include <libkern/zlib.h>
#include <mach/vm_param.h>
#include <pexpert/pexpert.h>
#include <sys/dirent.h>
#include <sys/errno.h>
#include <sys/fcntl.h>
#include <sys/kauth.h>
#include <sys/mount_internal.h>
#include <sys/namei.h>
#include <sys/sysproto.h>
#include <sys/systm.h>
#include <sys/uio.h>
#include <sys/vnode_internal.h>
#include <sys/vnode_if.h>

#define VAR_OVERLAY_BYTES (384u * 1024u * 1024u)
#define VAR_OVERLAY_NODES 32768u
#define VAR_OVERLAY_FLAGS (MNT_NOSUID | MNT_NODEV)
#define VAR_OVERLAY_PATH_MAX 1024u
#define VAR_OVERLAY_DIRENT_BYTES 8192u
#define VAR_OVERLAY_COPY_BYTES (16u * 1024u)
#define VAR_OVERLAY_MKDIR_PATH (0xc00u)
#define VAR_OVERLAY_SYMLINK_TARGET (0x100u)
#define VAR_OVERLAY_SYMLINK_PATH (0x600u)

struct pudding_var_overlay_tmpfs_args {
    uint64_t max_pages;
    uint64_t max_nodes;
    uint64_t flags;
};
_Static_assert(sizeof(struct pudding_var_overlay_tmpfs_args) == 24, "21H461 tmpfs mount ABI");

struct pudding_var_overlay_entry {
    const char *path;
    char type;
};
#include "pudding_var_overlay_manifest.h"

extern int unlink1(vfs_context_t, vnode_t, user_addr_t, enum uio_seg, int);
extern volatile int native_bindfs_boot_mount;
extern int pudding_gpu_addon_memory(const uint8_t **data, uint64_t *bytes);
extern int pudding_tz_authenticated_lower(vnode_t root, vnode_t lower);
extern int pudding_caches_load_tmpfs(void);
extern int pudding_caches_boot_prepare(user_addr_t scratch);
extern int pudding_tempdirs_boot_prepare(user_addr_t scratch);
extern int pudding_logram_unmount_for_var_overlay(void);
extern int pudding_logram_reset_after_var_overlay_failure(void);
extern int pudding_logram_boot_prepare(void);
extern void pudding_fbcon_mark(const char *text);
extern void pudding_ufs_hex(const char *tag, uint64_t value);
extern void pudding_log_puls(const char *stage);
extern void pudding_log_pump(void);
extern vnode_t pudding_cryptex_alias_parent;
extern vnode_t pudding_cryptex_alias_vp;
extern vnode_t pudding_cache_parent;
extern vnode_t pudding_cache_dir_vp;
extern void cache_purge(vnode_t);
extern void cache_purge_negatives(vnode_t);
extern int vn_getpath(vnode_t vp, char *path, int *len);

__attribute__((noinline)) int pudding_var_overlay_boot_prepare(proc_t p, user_addr_t scratch);

#define VAR_OVERLAY_PREBOOT_BYTES (4u * 1024u * 1024u)
#define VAR_OVERLAY_PREBOOT_NODES 128u

static const char var_overlay_path[] = "/private/var";
static const char var_overlay_probe_path[] = "/private/var/db/.puvar-overlay-probe";
static const char var_overlay_probe_name[] = ".puvar-overlay-probe";
static const char var_overlay_caches_path[] = "/private/var/root/Library/Caches";
static const char var_overlay_mobile_tmp_path[] = "/private/var/mobile/tmp";
static const char var_overlay_cleaner_path[] = "/private/var/dirs_cleaner";
static const char var_overlay_log_mount[] = "/private/var/log/com.apple.xpc.launchd";
static const char var_overlay_run_mount[] = "/private/var/run";
static const char var_overlay_preboot_path[] = "/private/preboot";
static const char var_overlay_cryptexes_path[] = "/private/preboot/Cryptexes";
static const char var_overlay_cryptex_os_path[] = "/private/preboot/Cryptexes/OS";
static const char var_overlay_cryptex_dyld_path[] =
    "/private/preboot/Cryptexes/OS/System/Library/Caches/com.apple.dyld";
static const char var_overlay_cryptex_tramp_probe[] =
    "/System/Cryptexes/OS/usr/lib/libobjc-trampolines.dylib";
static const char var_overlay_cryptex_tramp_expect[] =
    "/private/preboot/Cryptexes/OS/usr/lib/libobjc-trampolines.dylib";
static const char var_overlay_cryptex_dsc_probe[] =
    "/System/Cryptexes/OS/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64";
static const char var_overlay_alias_dsc_probe[] =
    "/System/Library/Caches/com.apple.dyld/dyld_shared_cache_arm64";
static const char var_overlay_launchd_disabled_path[] =
    "/private/var/db/com.apple.xpc.launchd/disabled.plist";
static const char var_overlay_launchd_migrated_path[] =
    "/private/var/db/com.apple.xpc.launchd/disabled.migrated";
static const char var_overlay_skip_containers_dirs[][48] = {
    "/private/var/containers",
    "/private/var/containers/Bundle",
    "/private/var/containers/Data",
    "/private/var/containers/Data/System",
    "/private/var/containers/Shared",
    "/private/var/containers/Shared/SystemGroup",
    "/private/var/containers/Temp",
};
static const char var_overlay_skip_purplebuddy_path[] =
    "/private/var/mobile/Library/Preferences/com.apple.purplebuddy.plist";
static const char var_overlay_skip_purplebuddy_plist[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\"><dict>"
    "<key>SetupDone</key><true/>"
    "<key>SetupFinishedAllSteps</key><true/>"
    "<key>SetupVersion</key><integer>11</integer>"
    "<key>daemonizeNeedsToRun</key><false/>"
    "</dict></plist>\n";
static const char var_overlay_skip_pb_nb_path[] =
    "/private/var/mobile/Library/Preferences/com.apple.purplebuddy.notbackedup.plist";
static const char var_overlay_skip_pb_nb_plist[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\"><dict>"
    "<key>ShouldRunDiagnosticsMiniBuddy</key><false/>"
    "<key>ShouldRunHSA2MiniBuddy</key><false/>"
    "<key>ShouldRunKeychainSyncMiniBuddy</key><false/>"
    "<key>ShouldRunMesaMiniBuddy</key><false/>"
    "<key>ShouldRunPaymentMiniBuddy</key><false/>"
    "<key>ShouldRunStandardMiniBuddy</key><false/>"
    "<key>SilentICDPUpgrade</key><false/>"
    "</dict></plist>\n";
static const char var_overlay_skip_mc_nb_path[] =
    "/private/var/mobile/Library/Preferences/com.apple.managedconfiguration.notbackedup.plist";
static const char var_overlay_skip_mc_nb_plist[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\"><dict>"
    "<key>LockdownActivationIndicatesCloudConfigurationAvailable</key><false/>"
    "</dict></plist>\n";
static const char var_overlay_skip_sb_path[] =
    "/private/var/mobile/Library/Preferences/com.apple.springboard.plist";
static const char var_overlay_skip_sb_plist[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\"><dict>"
    "<key>BKNoWatchdogs</key><true/>"
    "<key>FBLaunchWatchdogExceptions</key><dict><key>com.apple.purplebuddy</key><real>100.0</real></dict>"
    "<key>MCForceShowCloudConfigurationUI</key><false/>"
    "<key>SBDisableAutoDim</key><true/>"
    "<key>SBDontDimOrLockOnAC</key><true/>"
    "<key>SBDisableIdleSleep</key><true/>"
    "</dict></plist>\n";
static const char var_overlay_skip_mig_path[] =
    "/private/var/mobile/Library/Preferences/com.apple.migration.plist";
static const char var_overlay_skip_mig_plist[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\"><dict>"
    "<key>LastSystemVersion</key><string>21H461</string>"
    "<key>DMUserDataDisposition</key><dict><key>SyntheticDidUpgrade</key><false/><key>buildVersion</key><string>21H461</string></dict>"
    "</dict></plist>\n";
static const char var_overlay_skip_global_mobile_path[] =
    "/private/var/mobile/Library/Preferences/.GlobalPreferences.plist";
static const char var_overlay_skip_global_root_dir[] =
    "/private/var/root/Library/Preferences";
static const char var_overlay_skip_global_root_path[] =
    "/private/var/root/Library/Preferences/.GlobalPreferences.plist";
static const char var_overlay_skip_global_plist[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\"><dict>"
    "<key>AppleLanguages</key><array><string>zh-Hans-CN</string><string>zh-Hans</string><string>en-US</string></array>"
    "<key>AppleLocale</key><string>zh_CN</string>"
    "<key>AppleKeyboards</key><array><string>zh_Hans-Pinyin@sw=Pinyin-Simplified;hw=Automatic</string><string>en_US@sw=QWERTY;hw=Automatic</string><string>emoji@sw=Emoji</string></array>"
    "<key>AppleLanguagesDidMigrate</key><string>21H461</string>"
    "</dict></plist>\n";
static const char var_overlay_gpu_backboardd_path[] =
    "/private/var/mobile/Library/Preferences/com.apple.backboardd.plist";
static const char var_overlay_gpu_backboardd_plist[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\"><dict>"
    "<key>CAEnableDeepFramebuffer</key><false/>"
    "<key>CAEnableFramebufferCompression</key><false/>"
    "<key>CAEnableIOSurfaceCompression</key><false/>"
    "</dict></plist>\n";
static const char var_overlay_lite_plist[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\"><dict>"
    "<key>com.apple.identityservicesd</key><true/>"
    "<key>com.apple.locationd</key><true/>"
    "<key>com.apple.CommCenter</key><true/>"
    "<key>com.apple.bluetoothd</key><true/>"
    "<key>com.apple.telephonyutilities.callservicesd</key><true/>"
    "<key>com.apple.announced</key><true/>"
    "<key>com.apple.chronod</key><true/>"
    "<key>com.apple.photoanalysisd</key><true/>"
    "<key>com.apple.mediaanalysisd</key><true/>"
    "<key>com.apple.mediastream.mstreamd</key><true/>"
    "<key>com.apple.icloud.searchpartyd</key><true/>"
    "<key>com.apple.findmy.findmybeaconingd</key><true/>"
    "<key>com.apple.familycircled</key><true/>"
    "<key>com.apple.financed</key><true/>"
    "<key>com.apple.softwareupdateservicesd</key><true/>"
    "<key>com.apple.ndoagent</key><true/>"
    "<key>com.apple.biomesyncd</key><true/>"
    "<key>com.apple.email.maild</key><true/>"
    "<key>com.apple.amsengagementd</key><true/>"
    "<key>com.apple.adid</key><true/>"
    "<key>com.apple.eyereliefd</key><true/>"
    "<key>com.apple.fairplayd.A2</key><true/>"
    "<key>com.apple.passd</key><true/>"
    "<key>com.apple.mobile.obliteration</key><true/>"
    "<key>com.apple.coreduetd</key><true/>"
    "<key>com.apple.routined</key><true/>"
    "<key>com.apple.PerfPowerServices</key><true/>"
    "<key>com.apple.PerfPowerServicesExtended</key><true/>"
    "<key>com.apple.perfpowermetricd</key><true/>"
    "<key>com.apple.siriinferenced</key><true/>"
    "<key>com.apple.siriknowledged</key><true/>"
    "<key>com.apple.siriactionsd</key><true/>"
    "<key>com.apple.duetexpertd</key><true/>"
    "<key>com.apple.modelcatalogd</key><true/>"
    "<key>com.apple.cameracaptured</key><true/>"
    "</dict></plist>\n";
static mount_t var_overlay_mount;
static unsigned var_overlay_unexpected_logged;

int
pudding_var_overlay_owns(vnode_t vnode)
{
    return vnode && var_overlay_mount && vnode_mount(vnode) == var_overlay_mount;
}

static void
var_overlay_rc(const char *tag, int error)
{
    pudding_ufs_hex(tag, (uint64_t)(int64_t)error);
}

static int
var_overlay_find(const char *path)
{
    for (unsigned i = 0; i < PUDDING_VAR_OVERLAY_ENTRY_COUNT; ++i) {
        if (strcmp(path, pudding_var_overlay_entries[i].path) == 0) return (int)i;
    }
    return -1;
}

static int
var_overlay_child(const char *path, const char *parent)
{
    size_t parent_length = strlen(parent);
    const char *child = path;
    if (parent_length) {
        if (strncmp(path, parent, parent_length) || path[parent_length] != '/') return 0;
        child = path + parent_length + 1;
    }
    if (!*child || strchr(child, '/')) return 0;
    return 1;
}

static unsigned
var_overlay_expected_children(const char *parent)
{
    unsigned count = 0;
    for (unsigned i = 0; i < PUDDING_VAR_OVERLAY_ENTRY_COUNT; ++i) {
        count += (unsigned)var_overlay_child(pudding_var_overlay_entries[i].path, parent);
    }
    return count;
}

__attribute__((noinline)) static int
var_overlay_is_excluded_root_entry(const char *name)
{
    for (unsigned i = 0; i < PUDDING_VAR_OVERLAY_EXCLUDED_COUNT; ++i) {
        if (strcmp(name, pudding_var_overlay_excluded_entries[i]) == 0) return 1;
    }
    return 0;
}

__attribute__((noinline)) static void
var_overlay_log_unexpected_entry(const char *relative, const char *name)
{
    if (var_overlay_unexpected_logged >= 16) return;
    pudding_fbcon_mark("[PUVAR] unexpected entry /private/var");
    if (relative[0]) {
        pudding_fbcon_mark("/");
        pudding_fbcon_mark(relative);
    }
    pudding_fbcon_mark("/");
    pudding_fbcon_mark(name);
    pudding_fbcon_mark("\n");
    ++var_overlay_unexpected_logged;
}

__attribute__((noinline)) static int
var_overlay_lookup_source(vnode_t root, const char *relative, vnode_t *out, vfs_context_t ctx)
{
    char path[VAR_OVERLAY_PATH_MAX];
    size_t length = strlcpy(path, relative, sizeof(path));
    if (!length || length >= sizeof(path)) return ENAMETOOLONG;
    vnode_t current = root;
    char *component = path;
    for (;;) {
        char *slash = strchr(component, '/');
        if (slash) *slash = '\0';
        vnode_t next = NULLVP;
        int error = vnode_lookupat(component,
            VNODE_LOOKUP_NOFOLLOW | VNODE_LOOKUP_NOCROSSMOUNT, &next, ctx, current);
        if (error) {
            if (current != root) vnode_put(current);
            return error;
        }
        if (current != root) vnode_put(current);
        current = next;
        if (!slash) break;
        if (!vnode_isdir(current)) {
            vnode_put(current);
            return ENOTDIR;
        }
        component = slash + 1;
    }
    *out = current;
    return 0;
}

__attribute__((noinline)) static int
var_overlay_verify_directory(vnode_t directory, const char *relative, vfs_context_t ctx)
{
    uint8_t *bytes = kalloc_data(VAR_OVERLAY_DIRENT_BYTES, Z_WAITOK);
    if (!bytes) return ENOMEM;
    unsigned expected = var_overlay_expected_children(relative), found = 0;
    bool unexpected = false;
    off_t offset = 0;
    int error = 0;
    for (unsigned attempt = 0; !error && attempt < 1024; ++attempt) {
        memset(bytes, 0, VAR_OVERLAY_DIRENT_BYTES);
        uio_t uio = uio_create(1, offset, UIO_SYSSPACE, UIO_READ);
        if (!uio) { error = ENOMEM; break; }
        error = uio_addiov(uio, CAST_USER_ADDR_T(bytes), VAR_OVERLAY_DIRENT_BYTES);
        int eof = 0, count = 0;
        if (!error) error = vnode_readdir64(directory, uio, VNODE_READDIR_EXTENDED, &eof, &count, ctx);
        size_t used = VAR_OVERLAY_DIRENT_BYTES - (size_t)uio_resid(uio);
        off_t next_offset = uio_offset(uio);
        uio_free(uio);
        if (error) break;
        for (size_t cursor = 0; cursor + offsetof(struct direntry, d_name) < used;) {
            struct direntry *entry = (struct direntry *)(void *)(bytes + cursor);
            size_t record = entry->d_reclen;
            size_t header = offsetof(struct direntry, d_name);
            if (!record || record < header + 2 || record > used - cursor) { error = EIO; break; }
            size_t available = record - header;
            size_t name_length = strnlen(entry->d_name, available);
            if (!name_length || name_length == available) { error = EIO; break; }
            cursor += record;
            if ((name_length == 1 && entry->d_name[0] == '.') ||
                (name_length == 2 && entry->d_name[0] == '.' && entry->d_name[1] == '.')) continue;
            if (!relative[0] && var_overlay_is_excluded_root_entry(entry->d_name)) continue;
            ++found;
            char child[VAR_OVERLAY_PATH_MAX];
            int length = relative[0] ? snprintf(child, sizeof(child), "%s/%s", relative, entry->d_name) :
                snprintf(child, sizeof(child), "%s", entry->d_name);
            if (length < 0 || (size_t)length >= sizeof(child) || var_overlay_find(child) < 0) {
                var_overlay_log_unexpected_entry(relative, entry->d_name);
                unexpected = true;
                continue;
            }
        }
        if (error || eof) break;
        if (used == 0 || next_offset == offset) { error = EIO; break; }
        offset = next_offset;
    }
    if (unexpected || found != expected) {
        pudding_fbcon_mark("[PUVAR] directory validation failed /private/var");
        if (relative[0]) {
            pudding_fbcon_mark("/");
            pudding_fbcon_mark(relative);
        }
        pudding_fbcon_mark("\n");
        pudding_ufs_hex("PUVAR directory expected", expected);
        pudding_ufs_hex("PUVAR directory found", found);
        if (!error) error = EAUTH;
    }
    kfree_data(bytes, VAR_OVERLAY_DIRENT_BYTES);
    return error;
}

static int
var_overlay_expected_vtype(char type)
{
    return type == 'd' ? VDIR : (type == 'f' ? VREG : (type == 'l' ? VLNK : VNON));
}

__attribute__((noinline)) static int
var_overlay_validate_source(vnode_t lower, vfs_context_t ctx, uint64_t *file_bytes)
{
    unsigned directories = 0, files = 0, links = 0;
    uint64_t bytes = 0;
    int error = var_overlay_verify_directory(lower, "", ctx);
    for (unsigned i = 0; !error && i < PUDDING_VAR_OVERLAY_ENTRY_COUNT; ++i) {
        const struct pudding_var_overlay_entry *entry = &pudding_var_overlay_entries[i];
        vnode_t source = NULLVP;
        error = var_overlay_lookup_source(lower, entry->path, &source, ctx);
        if (error) break;
        if (vnode_vtype(source) != var_overlay_expected_vtype(entry->type)) error = EAUTH;
        if (!error && entry->type == 'd') {
            error = var_overlay_verify_directory(source, entry->path, ctx);
            ++directories;
        } else if (!error && entry->type == 'f') {
            struct vnode_attr attr;
            VATTR_INIT(&attr);
            VATTR_WANTED(&attr, va_data_size);
            error = vnode_getattr(source, &attr, ctx);
            if (!error && !VATTR_IS_SUPPORTED(&attr, va_data_size)) error = ENOTSUP;
            if (!error && (UINT64_MAX - bytes < attr.va_data_size)) error = EOVERFLOW;
            if (!error) bytes += attr.va_data_size;
            ++files;
        } else if (!error && entry->type == 'l') {
            ++links;
        }
        vnode_put(source);
    }
    if (!error && (directories != PUDDING_VAR_OVERLAY_DIRECTORY_COUNT ||
        files != PUDDING_VAR_OVERLAY_FILE_COUNT || links != PUDDING_VAR_OVERLAY_SYMLINK_COUNT ||
        bytes != PUDDING_VAR_OVERLAY_FILE_BYTES)) error = EAUTH;
    var_overlay_rc("PUVAR source manifest rc", error);
    pudding_ufs_hex("PUVAR source entries", PUDDING_VAR_OVERLAY_ENTRY_COUNT);
    pudding_ufs_hex("PUVAR source dirs", directories);
    pudding_ufs_hex("PUVAR source files", files);
    pudding_ufs_hex("PUVAR source symlinks", links);
    pudding_ufs_hex("PUVAR source bytes", bytes);
    if (!error) *file_bytes = bytes;
    return error;
}

static void
var_overlay_full_path(const char *relative, char *path, size_t path_size)
{
    snprintf(path, path_size, "%s/%s", var_overlay_path, relative);
}

static int
var_overlay_mkdir(proc_t p, user_addr_t scratch, const char *path, vfs_context_t ctx)
{
    size_t length = strlen(path) + 1;
    if (length > 0x400u) return ENAMETOOLONG;
    struct mkdir_args request = {.path = scratch + VAR_OVERLAY_MKDIR_PATH, .mode = 0755};
    int32_t result = 0;
    int error = copyout(path, request.path, length);
    if (!error) error = mkdir(p, &request, &result);
    if (error == EEXIST) error = 0;
    vnode_t created = NULLVP;
    if (!error) error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &created, ctx);
    if (!error && (!vnode_isdir(created) || !pudding_var_overlay_owns(created))) error = EAUTH;
    if (created) vnode_put(created);
    return error;
}

__attribute__((noinline)) static int
var_overlay_set_attrs(vnode_t vnode, const struct vnode_attr *source, vfs_context_t ctx)
{
    if (!VATTR_IS_SUPPORTED(source, va_uid) || !VATTR_IS_SUPPORTED(source, va_gid) ||
        !VATTR_IS_SUPPORTED(source, va_mode)) return ENOTSUP;
    struct vnode_attr target;
    VATTR_INIT(&target);
    VATTR_SET(&target, va_uid, source->va_uid);
    VATTR_SET(&target, va_gid, source->va_gid);
    VATTR_SET(&target, va_mode, source->va_mode & ALLPERMS);
    return vnode_setattr(vnode, &target, ctx);
}

__attribute__((noinline)) static int
var_overlay_copy_directory(proc_t p, user_addr_t scratch, vnode_t lower, const char *relative,
    vfs_context_t ctx)
{
    vnode_t source = NULLVP;
    int error = var_overlay_lookup_source(lower, relative, &source, ctx);
    struct vnode_attr attr;
    if (!error) {
        VATTR_INIT(&attr);
        VATTR_WANTED(&attr, va_uid);
        VATTR_WANTED(&attr, va_gid);
        VATTR_WANTED(&attr, va_mode);
        error = vnode_getattr(source, &attr, ctx);
        if (!error && (!VATTR_IS_SUPPORTED(&attr, va_uid) || !VATTR_IS_SUPPORTED(&attr, va_gid) ||
            !VATTR_IS_SUPPORTED(&attr, va_mode))) error = ENOTSUP;
    }
    char path[VAR_OVERLAY_PATH_MAX];
    var_overlay_full_path(relative, path, sizeof(path));
    if (!error) error = var_overlay_mkdir(p, scratch, path, ctx);
    if (!error) {
        vnode_t target = NULLVP;
        error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &target, ctx);
        if (!error && (!vnode_isdir(target) || !pudding_var_overlay_owns(target))) error = EAUTH;
        if (!error) error = var_overlay_set_attrs(target, &attr, ctx);
        if (target) vnode_put(target);
    }
    if (source) vnode_put(source);
    return error;
}

__attribute__((noinline)) static int
var_overlay_copy_file(vnode_t lower, const char *relative, vfs_context_t ctx, uint64_t *copied)
{
    vnode_t source = NULLVP, target = NULLVP;
    uint8_t *buffer = NULL;
    bool source_open = false;
    int error = var_overlay_lookup_source(lower, relative, &source, ctx);
    struct vnode_attr attr;
    if (!error) {
        VATTR_INIT(&attr);
        VATTR_WANTED(&attr, va_data_size);
        VATTR_WANTED(&attr, va_uid);
        VATTR_WANTED(&attr, va_gid);
        VATTR_WANTED(&attr, va_mode);
        error = vnode_getattr(source, &attr, ctx);
        if (!error && (!VATTR_IS_SUPPORTED(&attr, va_data_size) || !VATTR_IS_SUPPORTED(&attr, va_uid) ||
            !VATTR_IS_SUPPORTED(&attr, va_gid) || !VATTR_IS_SUPPORTED(&attr, va_mode))) error = ENOTSUP;
    }
    char path[VAR_OVERLAY_PATH_MAX];
    var_overlay_full_path(relative, path, sizeof(path));
    if (!error) {
        error = VNOP_OPEN(source, FREAD, ctx);
        source_open = error == 0;
    }
    if (!error) error = vnode_open(path, FWRITE | O_CREAT | O_EXCL | O_NOFOLLOW,
        attr.va_mode & ALLPERMS, 0, &target, ctx);
    if (!error && (!vnode_isreg(target) || !pudding_var_overlay_owns(target))) error = EAUTH;
    if (!error) {
        buffer = kalloc_data(VAR_OVERLAY_COPY_BYTES, Z_WAITOK);
        if (!buffer) error = ENOMEM;
    }
    uint64_t offset = 0;
    while (!error && offset < attr.va_data_size) {
        int amount = (int)(attr.va_data_size - offset < VAR_OVERLAY_COPY_BYTES ?
            attr.va_data_size - offset : VAR_OVERLAY_COPY_BYTES);
        int resid = amount;
        error = vn_rdwr(UIO_READ, source, (caddr_t)buffer, amount, (off_t)offset,
            UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));
        if (!error && resid) error = EIO;
        if (error) break;
        resid = amount;
        error = vn_rdwr(UIO_WRITE, target, (caddr_t)buffer, amount, (off_t)offset,
            UIO_SYSSPACE, IO_NOAUTH | IO_UNIT, vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));
        if (!error && resid) error = EIO;
        if (!error) offset += (uint64_t)amount;
    }
    if (!error) error = var_overlay_set_attrs(target, &attr, ctx);
    if (!error) error = VNOP_FSYNC(target, MNT_WAIT, ctx);
    if (buffer) kfree_data(buffer, VAR_OVERLAY_COPY_BYTES);
    if (target) {
        int close_error = vnode_close(target, FWRITE, ctx);
        if (!error) error = close_error;
    }
    if (source) {
        int close_error = source_open ? VNOP_CLOSE(source, FREAD, ctx) : 0;
        if (!error) error = close_error;
        vnode_put(source);
    }
    if (!error) *copied += attr.va_data_size;
    return error;
}

__attribute__((noinline)) static int
var_overlay_copy_symlink(proc_t p, user_addr_t scratch, vnode_t lower, const char *relative,
    vfs_context_t ctx)
{
    vnode_t source = NULLVP, target = NULLVP;
    int error = var_overlay_lookup_source(lower, relative, &source, ctx);
    uint8_t link_target[VAR_OVERLAY_PATH_MAX] = {0};
    if (!error) {
        uio_t uio = uio_create(1, 0, UIO_SYSSPACE, UIO_READ);
        if (!uio) error = ENOMEM;
        else {
            error = uio_addiov(uio, CAST_USER_ADDR_T(link_target), sizeof(link_target) - 1);
            if (!error) error = VNOP_READLINK(source, uio, ctx);
            size_t length = sizeof(link_target) - 1 - (size_t)uio_resid(uio);
            uio_free(uio);
            if (!error && (!length || length >= sizeof(link_target) - 1)) error = EINVAL;
            if (!error) link_target[length] = '\0';
        }
    }
    char path[VAR_OVERLAY_PATH_MAX];
    var_overlay_full_path(relative, path, sizeof(path));
    if (!error && (strlen(path) + 1 > 0x400u || strlen((char *)link_target) + 1 > 0x400u)) error = ENAMETOOLONG;
    if (!error) error = copyout(link_target, scratch + VAR_OVERLAY_SYMLINK_TARGET,
        strlen((char *)link_target) + 1);
    if (!error) error = copyout(path, scratch + VAR_OVERLAY_SYMLINK_PATH, strlen(path) + 1);
    struct symlink_args request = {
        .path = scratch + VAR_OVERLAY_SYMLINK_TARGET,
        .link = scratch + VAR_OVERLAY_SYMLINK_PATH,
    };
    int32_t result = 0;
    if (!error) error = symlink(p, &request, &result);
    if (!error) error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &target, ctx);
    if (!error && (vnode_vtype(target) != VLNK || !pudding_var_overlay_owns(target))) error = EAUTH;
    if (target) vnode_put(target);
    if (source) vnode_put(source);
    return error;
}

__attribute__((noinline)) static int
var_overlay_probe_db(vfs_context_t ctx)
{
    static const char payload[] = "pudding-var-overlay-writable-probe";
    char received[sizeof(payload)] = {0};
    vnode_t directory = NULLVP, file = NULLVP, check = NULLVP;
    int error = vnode_lookup("/private/var/db", VNODE_LOOKUP_NOFOLLOW, &directory, ctx);
    if (!error && (!vnode_isdir(directory) || !pudding_var_overlay_owns(directory))) error = EAUTH;
    if (!error) {
        int lookup_error = vnode_lookup(var_overlay_probe_path, VNODE_LOOKUP_NOFOLLOW, &check, ctx);
        if (!lookup_error) { vnode_put(check); check = NULLVP; error = EEXIST; }
        else if (lookup_error != ENOENT) error = lookup_error;
    }
    if (!error) error = vnode_open(var_overlay_probe_path, FREAD | FWRITE | O_CREAT | O_EXCL | O_NOFOLLOW,
        0600, 0, &file, ctx);
    if (!error && !pudding_var_overlay_owns(file)) error = EAUTH;
    int resid = sizeof(payload);
    if (!error) error = vn_rdwr(UIO_WRITE, file, (caddr_t)payload, sizeof(payload), 0,
        UIO_SYSSPACE, IO_NOAUTH | IO_UNIT, vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));
    if (!error && resid) error = EIO;
    var_overlay_rc("PUVAR probe write rc", error);
    resid = sizeof(received);
    if (!error) error = vn_rdwr(UIO_READ, file, received, sizeof(received), 0, UIO_SYSSPACE,
        IO_NOAUTH, vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));
    if (!error && (resid || memcmp(payload, received, sizeof(payload)))) error = EIO;
    var_overlay_rc("PUVAR probe read rc", error);
    if (file) {
        /* vnode_close() already releases the vnode_open() iocount via vnode_put(). */
        int close_error = vnode_close(file, FREAD | FWRITE, ctx);
        if (!error) error = close_error;
        file = NULLVP;
    }
    if (directory && vnode_mount(directory) == var_overlay_mount) {
        int delete_error = unlink1(ctx, directory, CAST_USER_ADDR_T(var_overlay_probe_name), UIO_SYSSPACE, 0);
        if (delete_error == ENOENT) delete_error = 0;
        var_overlay_rc("PUVAR probe delete rc", delete_error);
        if (!error) error = delete_error;
    }
    if (check) {
        vnode_put(check);
        check = NULLVP;
    }
    if (directory) {
        vnode_put(directory);
        directory = NULLVP;
    }
    pudding_fbcon_mark("[PUVAR] probe function return\n");
    return error;
}

static int
var_overlay_mountpoint(vfs_context_t ctx, const char *path)
{
    vnode_t vnode = NULLVP;
    int error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &vnode, ctx);
    if (!error && (!vnode_isvroot(vnode) || !vnode_mount(vnode) ||
        strcmp(vfs_statfs(vnode_mount(vnode))->f_fstypename, "pudding_logram"))) error = EAUTH;
    if (vnode) vnode_put(vnode);
    return error;
}

static int
var_overlay_rollback(vnode_t lower, vfs_context_t ctx, bool logram_active, bool logram_attempted)
{
    int error = 0;
    if (logram_active) error = pudding_logram_unmount_for_var_overlay();
    else if (logram_attempted) error = pudding_logram_reset_after_var_overlay_failure();
    var_overlay_rc("PUVAR logram rollback detach rc", error);
    if (error) return error;
    mount_t mounted = vnode_mountedhere(lower);
    if (mounted && strcmp(vfs_statfs(mounted)->f_fstypename, "tmpfs") == 0) {
        fsid_t fsid = vfs_statfs(mounted)->f_fsid;
        error = vfs_unmountbyfsid(&fsid, 0, ctx);
    }
    if (!error) var_overlay_mount = NULL;
    var_overlay_rc("PUVAR overlay rollback rc", error);
    int logram_error = pudding_logram_boot_prepare();
    var_overlay_rc("PUVAR logram rollback rc", logram_error);
    return error ? error : logram_error;
}

__attribute__((noinline)) static int
var_overlay_cryptex_mkdir(proc_t p, user_addr_t scratch, const char *path,
    mount_t expected_mp, vfs_context_t ctx)
{
    size_t length = strlen(path) + 1;
    if (length > 0x400u) return ENAMETOOLONG;
    struct mkdir_args request = {.path = scratch + VAR_OVERLAY_MKDIR_PATH, .mode = 0755};
    int32_t result = 0;
    int error = copyout(path, request.path, length);
    if (!error) error = mkdir(p, &request, &result);
    if (error == EEXIST) error = 0;
    vnode_t created = NULLVP;
    if (!error) error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &created, ctx);
    if (!error && (!vnode_isdir(created) || vnode_mount(created) != expected_mp)) error = EAUTH;
    if (!error) {
        struct vnode_attr attr;
        VATTR_INIT(&attr);
        VATTR_SET(&attr, va_uid, 0);
        VATTR_SET(&attr, va_gid, 0);
        VATTR_SET(&attr, va_mode, 0755);
        error = vnode_setattr(created, &attr, ctx);
    }
    if (created) vnode_put(created);
    return error;
}

__attribute__((noinline)) static int
var_overlay_relocate_cryptex(proc_t p, user_addr_t scratch, vnode_t root,
    vfs_context_t kernel_ctx, vfs_context_t ctx)
{
    const struct pudding_var_overlay_tmpfs_args preboot_args = {
        .max_pages = VAR_OVERLAY_PREBOOT_BYTES / PAGE_SIZE,
        .max_nodes = VAR_OVERLAY_PREBOOT_NODES,
    };
    vnode_t old_root = NULLVP, preboot_parent = NULLVP, preboot_lower = NULLVP;
    vnode_t preboot_root = NULLVP, new_cache_vp = NULLVP, probe_vp = NULLVP;
    mount_t preboot_mp = NULL;
    fsid_t old_fsid = {{0, 0}};
    int error = 0;

    pudding_fbcon_mark("[PUCRX] relocate begin\n");
    error = vnode_lookup(var_overlay_preboot_path, VNODE_LOOKUP_NOFOLLOW, &old_root, kernel_ctx);
    if (error) {
        var_overlay_rc("PUCRX old lk rc", error);
        goto out;
    }
    if (!vnode_isvroot(old_root) || !vnode_mount(old_root) ||
        strcmp(vfs_statfs(vnode_mount(old_root))->f_fstypename, "apfs") != 0) {
        vnode_put(old_root);
        old_root = NULLVP;
        error = EAUTH;
        var_overlay_rc("PUCRX old check rc", error);
        goto out;
    }
    old_fsid = vfs_statfs(vnode_mount(old_root))->f_fsid;
    vnode_put(old_root);
    old_root = NULLVP;

    {
        vnode_t old_alias_vp = pudding_cryptex_alias_vp;
        vnode_t old_cache_vp = pudding_cache_dir_vp;
        pudding_cryptex_alias_vp = NULLVP;
        pudding_cache_dir_vp = NULLVP;
        if (pudding_cryptex_alias_parent != NULLVP) {
            cache_purge(pudding_cryptex_alias_parent);
            cache_purge_negatives(pudding_cryptex_alias_parent);
        }
        if (pudding_cache_parent != NULLVP) {
            cache_purge(pudding_cache_parent);
            cache_purge_negatives(pudding_cache_parent);
        }
        if (old_cache_vp != NULLVP) {
            cache_purge(old_cache_vp);
            vnode_put(old_cache_vp);
        }
        if (old_alias_vp != NULLVP) {
            cache_purge(old_alias_vp);
            vnode_put(old_alias_vp);
        }
    }

    error = vfs_unmountbyfsid(&old_fsid, 0, kernel_ctx);
    var_overlay_rc("PUCRX umount rc", error);
    if (error == EBUSY) {
        error = vfs_unmountbyfsid(&old_fsid, MNT_FORCE, kernel_ctx);
        var_overlay_rc("PUCRX force umount rc", error);
    }
    if (error) goto out;

    error = vnode_lookup("/private", VNODE_LOOKUP_NOFOLLOW, &preboot_parent, kernel_ctx);
    if (!error) error = vnode_lookup(var_overlay_preboot_path, VNODE_LOOKUP_NOFOLLOW, &preboot_lower, kernel_ctx);
    if (!error && (!vnode_isdir(preboot_parent) || !vnode_isdir(preboot_lower) ||
        vnode_mount(preboot_parent) != vnode_mount(preboot_lower) ||
        pudding_tz_authenticated_lower(root, preboot_lower) != 0 ||
        vnode_mountedhere(preboot_lower) != NULL)) {
        error = EAUTH;
    }
    if (error) {
        var_overlay_rc("PUCRX lower rc", error);
        goto out;
    }

    error = copyout(&preboot_args, scratch, sizeof(preboot_args));
    if (!error) {
        error = kernel_mount("tmpfs", preboot_parent, preboot_lower, var_overlay_preboot_path,
            CAST_DOWN(void *, scratch), sizeof(preboot_args), VAR_OVERLAY_FLAGS, 0, kernel_ctx);
    }
    var_overlay_rc("PUCRX tmpfs rc", error);
    if (error) goto out;

    preboot_mp = vnode_mountedhere(preboot_lower);
    if (!preboot_mp || strcmp(vfs_statfs(preboot_mp)->f_fstypename, "tmpfs") != 0) {
        error = EAUTH;
        goto out;
    }

    error = vnode_lookup(var_overlay_preboot_path, VNODE_LOOKUP_NOFOLLOW, &preboot_root, kernel_ctx);
    if (!error && (!vnode_isvroot(preboot_root) || vnode_mount(preboot_root) != preboot_mp)) error = EAUTH;
    if (!error) {
        struct vnode_attr attr;
        VATTR_INIT(&attr);
        VATTR_SET(&attr, va_uid, 0);
        VATTR_SET(&attr, va_gid, 0);
        VATTR_SET(&attr, va_mode, 0755);
        error = vnode_setattr(preboot_root, &attr, ctx);
    }
    if (preboot_root) { vnode_put(preboot_root); preboot_root = NULLVP; }
    if (error) {
        var_overlay_rc("PUCRX root attr rc", error);
        goto out;
    }

    error = var_overlay_cryptex_mkdir(p, scratch, var_overlay_cryptexes_path, preboot_mp, ctx);
    if (!error) error = var_overlay_cryptex_mkdir(p, scratch, var_overlay_cryptex_os_path, preboot_mp, ctx);
    var_overlay_rc("PUCRX mkdir rc", error);
    if (error) goto out;

    {
        char devpath[] = "/dev/puddingufs1";
        error = kernel_mount("apfs", NULLVP, NULLVP, var_overlay_cryptex_os_path,
            devpath, strlen(devpath) + 1, MNT_RDONLY | MNT_DONTBROWSE,
            KERNEL_MOUNT_NOAUTH, kernel_ctx);
    }
    var_overlay_rc("PUCRX apfs rc", error);
    if (error) goto out;

    if (pudding_cryptex_alias_parent != NULLVP) {
        cache_purge(pudding_cryptex_alias_parent);
        cache_purge_negatives(pudding_cryptex_alias_parent);
    }

    error = vnode_lookup(var_overlay_cryptex_dyld_path, 0, &new_cache_vp, kernel_ctx);
    var_overlay_rc("PUCRX cache lk rc", error);
    if (!error && new_cache_vp != NULLVP) {
        pudding_cache_dir_vp = new_cache_vp;
        new_cache_vp = NULLVP;
    }
    if (pudding_cache_parent != NULLVP) {
        cache_purge(pudding_cache_parent);
        cache_purge_negatives(pudding_cache_parent);
    }
    if (error) goto out;

    {
        int tramp_err = vnode_lookup(var_overlay_cryptex_tramp_probe, 0, &probe_vp, kernel_ctx);
        var_overlay_rc("PUCRX tramp rc", tramp_err);
        if (tramp_err == 0 && probe_vp != NULLVP) {
            char pbuf[256];
            int plen = (int)sizeof(pbuf);
            if (vn_getpath(probe_vp, pbuf, &plen) == 0 && plen > 0) {
                pbuf[plen - 1] = '\0';
                pudding_fbcon_mark("[PUCRX] trampolines=");
                pudding_fbcon_mark(pbuf);
                pudding_fbcon_mark("\n");
                if (strcmp(pbuf, var_overlay_cryptex_tramp_expect) != 0) {
                    tramp_err = EAUTH;
                }
            } else {
                tramp_err = ENOENT;
            }
            vnode_put(probe_vp);
            probe_vp = NULLVP;
        }
        int dsc_err = vnode_lookup(var_overlay_cryptex_dsc_probe, 0, &probe_vp, kernel_ctx);
        var_overlay_rc("PUCRX dsc rc", dsc_err);
        if (dsc_err == 0 && probe_vp != NULLVP) {
            vnode_put(probe_vp);
            probe_vp = NULLVP;
        }
        int alias_dsc_err = vnode_lookup(var_overlay_alias_dsc_probe, 0, &probe_vp, kernel_ctx);
        var_overlay_rc("PUCRX alias dsc rc", alias_dsc_err);
        if (alias_dsc_err == 0 && probe_vp != NULLVP) {
            vnode_put(probe_vp);
            probe_vp = NULLVP;
        }
        if (tramp_err) error = tramp_err;
        else if (dsc_err) error = dsc_err;
        else if (alias_dsc_err) error = alias_dsc_err;
    }
    if (!error) pudding_fbcon_mark("[PUCRX] relocate ok\n");

out:
    if (probe_vp) vnode_put(probe_vp);
    if (new_cache_vp) vnode_put(new_cache_vp);
    if (preboot_root) vnode_put(preboot_root);
    if (preboot_lower) vnode_put(preboot_lower);
    if (preboot_parent) vnode_put(preboot_parent);
    if (old_root) vnode_put(old_root);
    return error;
}

__attribute__((noinline)) static int
var_overlay_write_lite_policy(vfs_context_t ctx)
{
    int lite = 0;
    (void)PE_parse_boot_argn("pudding_lite", &lite, sizeof(lite));
    if (lite != 1) {
        return 0;
    }
    vnode_t plist_vp = NULLVP, migrated_vp = NULLVP;
    int error = vnode_open(var_overlay_launchd_disabled_path,
        FWRITE | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644, 0, &plist_vp, ctx);
    if (!error && !pudding_var_overlay_owns(plist_vp)) error = EAUTH;
    if (!error) {
        int len = (int)(sizeof(var_overlay_lite_plist) - 1);
        int resid = len;
        error = vn_rdwr(UIO_WRITE, plist_vp, (caddr_t)(uintptr_t)var_overlay_lite_plist,
            len, 0, UIO_SYSSPACE, IO_NOAUTH | IO_UNIT,
            vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));
        if (!error && resid) error = EIO;
    }
    if (!error) {
        struct vnode_attr attr;
        VATTR_INIT(&attr);
        VATTR_SET(&attr, va_uid, 0);
        VATTR_SET(&attr, va_gid, 0);
        VATTR_SET(&attr, va_mode, 0644);
        error = vnode_setattr(plist_vp, &attr, ctx);
    }
    if (!error) error = VNOP_FSYNC(plist_vp, MNT_WAIT, ctx);
    if (plist_vp) {
        int close_err = vnode_close(plist_vp, FWRITE, ctx);
        if (!error) error = close_err;
    }
    if (!error) {
        error = vnode_open(var_overlay_launchd_migrated_path,
            FWRITE | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644, 0, &migrated_vp, ctx);
        if (!error && !pudding_var_overlay_owns(migrated_vp)) error = EAUTH;
        if (!error) {
            struct vnode_attr attr;
            VATTR_INIT(&attr);
            VATTR_SET(&attr, va_uid, 0);
            VATTR_SET(&attr, va_gid, 0);
            VATTR_SET(&attr, va_mode, 0644);
            error = vnode_setattr(migrated_vp, &attr, ctx);
        }
        if (migrated_vp) {
            int close_err = vnode_close(migrated_vp, FWRITE, ctx);
            if (!error) error = close_err;
        }
    }
    if (!error) pudding_fbcon_mark("[PULITE] disabled.plist written\n");
    var_overlay_rc("PULITE rc", error);
    return error;
}

static int
var_overlay_write_pref(const char *path, const char *xml, int len, uid_t uid, gid_t gid, mode_t mode,
    vfs_context_t ctx)
{
    vnode_t vp = NULLVP;
    int error = vnode_open(path, FWRITE | O_CREAT | O_TRUNC | O_NOFOLLOW, (int)mode, 0, &vp, ctx);
    if (!error && !pudding_var_overlay_owns(vp)) error = EAUTH;
    if (!error) {
        int resid = len;
        error = vn_rdwr(UIO_WRITE, vp, (caddr_t)(uintptr_t)xml, len, 0,
            UIO_SYSSPACE, IO_NOAUTH | IO_UNIT, vfs_context_ucred(ctx), &resid,
            vfs_context_proc(ctx));
        if (!error && resid) error = EIO;
    }
    if (!error) {
        struct vnode_attr attr;
        VATTR_INIT(&attr);
        VATTR_SET(&attr, va_uid, uid);
        VATTR_SET(&attr, va_gid, gid);
        VATTR_SET(&attr, va_mode, mode);
        error = vnode_setattr(vp, &attr, ctx);
    }
    if (!error) error = VNOP_FSYNC(vp, MNT_WAIT, ctx);
    if (vp) {
        int close_err = vnode_close(vp, FWRITE, ctx);
        if (!error) error = close_err;
    }
    return error;
}

static int
var_overlay_write_mobile_pref(const char *path, const char *xml, int len, vfs_context_t ctx)
{
    return var_overlay_write_pref(path, xml, len, 501, 501, 0600, ctx);
}

__attribute__((noinline)) static int
var_overlay_write_skip_setup(proc_t p, user_addr_t scratch, vfs_context_t ctx)
{
    int skip = 0;
    (void)PE_parse_boot_argn("pudding_skip_setup", &skip, sizeof(skip));
    if (skip != 1) {
        return 0;
    }
    int error = 0;
    for (unsigned i = 0; !error && i < sizeof(var_overlay_skip_containers_dirs) / sizeof(var_overlay_skip_containers_dirs[0]); ++i) {
        error = var_overlay_mkdir(p, scratch, var_overlay_skip_containers_dirs[i], ctx);
    }
    if (!error) error = var_overlay_mkdir(p, scratch, var_overlay_skip_global_root_dir, ctx);
    if (!error) error = var_overlay_write_mobile_pref(var_overlay_skip_purplebuddy_path,
        var_overlay_skip_purplebuddy_plist, (int)(sizeof(var_overlay_skip_purplebuddy_plist) - 1), ctx);
    if (!error) error = var_overlay_write_mobile_pref(var_overlay_skip_pb_nb_path,
        var_overlay_skip_pb_nb_plist, (int)(sizeof(var_overlay_skip_pb_nb_plist) - 1), ctx);
    if (!error) error = var_overlay_write_mobile_pref(var_overlay_skip_mc_nb_path,
        var_overlay_skip_mc_nb_plist, (int)(sizeof(var_overlay_skip_mc_nb_plist) - 1), ctx);
    if (!error) error = var_overlay_write_mobile_pref(var_overlay_skip_sb_path,
        var_overlay_skip_sb_plist, (int)(sizeof(var_overlay_skip_sb_plist) - 1), ctx);
    if (!error) error = var_overlay_write_mobile_pref(var_overlay_skip_mig_path,
        var_overlay_skip_mig_plist, (int)(sizeof(var_overlay_skip_mig_plist) - 1), ctx);
    if (!error) error = var_overlay_write_pref(var_overlay_skip_global_mobile_path,
        var_overlay_skip_global_plist, (int)(sizeof(var_overlay_skip_global_plist) - 1), 501, 501, 0644, ctx);
    if (!error) error = var_overlay_write_pref(var_overlay_skip_global_root_path,
        var_overlay_skip_global_plist, (int)(sizeof(var_overlay_skip_global_plist) - 1), 0, 0, 0644, ctx);
    if (!error) pudding_fbcon_mark("[PUSKIP] skip-setup prefs written\n");
    var_overlay_rc("PUSKIP rc", error);
    return error;
}

#define VAR_OVERLAY_GPU_INFLATE_CHUNK (256u * 1024u)

static voidpf
var_overlay_gpu_zalloc(voidpf opaque __unused, uInt items, uInt size)
{
    size_t bytes = (size_t)items * size + 16;
    uint8_t *block = kalloc_data(bytes, Z_WAITOK | Z_ZERO);
    if (!block) {
        return Z_NULL;
    }
    memcpy(block, &bytes, sizeof(bytes));
    return block + 16;
}

static void
var_overlay_gpu_zfree(voidpf opaque __unused, voidpf address)
{
    uint8_t *block = (uint8_t *)address - 16;
    size_t bytes = 0;
    memcpy(&bytes, block, sizeof(bytes));
    kfree_data(block, bytes);
}

__attribute__((noinline)) static int
var_overlay_gpu_addon_mkdirs(proc_t p, user_addr_t scratch, const char *fullpath, vfs_context_t ctx)
{
    char dir[256];
    if (strlcpy(dir, fullpath, sizeof(dir)) >= sizeof(dir)) {
        return ENAMETOOLONG;
    }
    int error = var_overlay_mkdir(p, scratch, "/private/var/ngpu", ctx);
    for (size_t i = sizeof("/private/var/ngpu") - 1; !error && dir[i]; ++i) {
        if (dir[i] != '/') {
            continue;
        }
        dir[i] = '\0';
        error = var_overlay_mkdir(p, scratch, dir, ctx);
        dir[i] = '/';
    }
    return error;
}

__attribute__((noinline)) static int
var_overlay_gpu_addon_unpack_file(const char *path, const uint8_t *packed, uint64_t packed_size,
    uint64_t raw_size, uint32_t mode, vfs_context_t ctx)
{
    vnode_t vp = NULLVP;
    uint8_t *chunk = NULL;
    z_stream stream;
    bool stream_init = false;
    int error = vnode_open(path, O_CREAT | O_TRUNC | FWRITE | O_NOFOLLOW, (int)(mode & 0777u), 0, &vp, ctx);
    if (!error && !pudding_var_overlay_owns(vp)) {
        error = EAUTH;
    }
    if (!error) {
        chunk = kalloc_data(VAR_OVERLAY_GPU_INFLATE_CHUNK, Z_WAITOK);
        if (!chunk) {
            error = ENOMEM;
        }
    }
    if (!error) {
        memset(&stream, 0, sizeof(stream));
        stream.zalloc = var_overlay_gpu_zalloc;
        stream.zfree = var_overlay_gpu_zfree;
        stream.next_in = (Bytef *)(uintptr_t)packed;
        stream.avail_in = (uInt)packed_size;
        if (inflateInit(&stream) != Z_OK) {
            error = ENOMEM;
        } else {
            stream_init = true;
        }
    }
    uint64_t written = 0;
    while (!error) {
        stream.next_out = chunk;
        stream.avail_out = VAR_OVERLAY_GPU_INFLATE_CHUNK;
        int zrc = inflate(&stream, Z_NO_FLUSH);
        if (zrc != Z_OK && zrc != Z_STREAM_END) {
            error = EINVAL;
            break;
        }
        uint32_t have = VAR_OVERLAY_GPU_INFLATE_CHUNK - stream.avail_out;
        if (have > 0) {
            if (written + have > raw_size) {
                error = EINVAL;
                break;
            }
            int resid = (int)have;
            error = vn_rdwr(UIO_WRITE, vp, (caddr_t)chunk, (int)have, (off_t)written,
                UIO_SYSSPACE, IO_NOAUTH | IO_UNIT, vfs_context_ucred(ctx), &resid,
                vfs_context_proc(ctx));
            if (!error && resid) {
                error = EIO;
            }
            if (!error) {
                written += have;
            }
        }
        if (zrc == Z_STREAM_END) {
            if (written != raw_size || stream.avail_in != 0) {
                error = EINVAL;
            }
            break;
        }
        if (have == 0 && stream.avail_in == 0) {
            error = EINVAL;
            break;
        }
    }
    if (stream_init) {
        inflateEnd(&stream);
    }
    if (chunk) {
        kfree_data(chunk, VAR_OVERLAY_GPU_INFLATE_CHUNK);
    }
    if (!error) {
        struct vnode_attr va;
        VATTR_INIT(&va);
        VATTR_SET(&va, va_uid, 0);
        VATTR_SET(&va, va_gid, 0);
        VATTR_SET(&va, va_mode, mode & 0777u);
        error = vnode_setattr(vp, &va, ctx);
    }
    if (!error) {
        error = VNOP_FSYNC(vp, MNT_WAIT, ctx);
    }
    if (vp) {
        int close_err = vnode_close(vp, FWRITE, ctx);
        if (!error) {
            error = close_err;
        }
    }
    return error;
}

__attribute__((noinline)) static void
var_overlay_prepare_gpu_addon(proc_t p, user_addr_t scratch, vfs_context_t ctx)
{
    uint32_t enabled = 0;
    if ((!PE_parse_boot_argn("sheng-gpu-addon", &enabled, sizeof(enabled)) || enabled != 1u) &&
        (!PE_parse_boot_argn("pudding_gpu_addon", &enabled, sizeof(enabled)) || enabled != 1u)) {
        return;
    }
    int pref_err = var_overlay_write_mobile_pref(var_overlay_gpu_backboardd_path,
        var_overlay_gpu_backboardd_plist, (int)(sizeof(var_overlay_gpu_backboardd_plist) - 1), ctx);
    var_overlay_rc("PUGPUADDON bbpref rc", pref_err);

    const uint8_t *addon = NULL;
    uint64_t bytes = 0;
    if (!pudding_gpu_addon_memory(&addon, &bytes)) {
        pudding_fbcon_mark("[PUGPU-ADDON] no /chosen/memory-map/GpuAddon\n");
        var_overlay_rc("PUGPUADDON rc", ENOENT);
        return;
    }
    uint32_t count = 0;
    uint64_t total = 0;
    if (bytes < 24 || memcmp(addon, "NGPUADD2", 8) != 0) {
        pudding_fbcon_mark("[PUGPU-ADDON] bad header\n");
        var_overlay_rc("PUGPUADDON rc", EINVAL);
        return;
    }
    memcpy(&count, addon + 8, 4);
    memcpy(&total, addon + 16, 8);
    if (total != bytes || !count || count > 4096u) {
        pudding_fbcon_mark("[PUGPU-ADDON] bad bounds\n");
        var_overlay_rc("PUGPUADDON rc", EINVAL);
        return;
    }
    uint64_t at = 24;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t name_bytes = 0, mode = 0;
        uint64_t size = 0, packed = 0;
        if (bytes - at < 24) {
            var_overlay_rc("PUGPUADDON rc", EINVAL);
            return;
        }
        memcpy(&name_bytes, addon + at, 4);
        memcpy(&mode, addon + at + 4, 4);
        memcpy(&size, addon + at + 8, 8);
        memcpy(&packed, addon + at + 16, 8);
        at += 24;
        uint64_t name_padded = (name_bytes + 7ull) & ~7ull;
        uint64_t packed_padded = (packed + 7ull) & ~7ull;
        const char *name = (const char *)(addon + at);
        if (name_bytes < 2 || name_bytes > 160 || bytes - at < name_padded ||
            name[name_bytes - 1] != '\0' || strnlen(name, name_bytes) != name_bytes - 1 ||
            name[0] == '/' || (mode & ~0777u) || size > INT32_MAX || !packed || packed > INT32_MAX ||
            bytes - at - name_padded < packed_padded) {
            var_overlay_rc("PUGPUADDON rc", EINVAL);
            return;
        }
        for (uint32_t k = 0; k + 1 < name_bytes - 1; ++k) {
            if (name[k] == '.' && name[k + 1] == '.') {
                var_overlay_rc("PUGPUADDON rc", EINVAL);
                return;
            }
        }
        at += name_padded + packed_padded;
    }
    if (at != bytes) {
        var_overlay_rc("PUGPUADDON rc", EINVAL);
        return;
    }

    uint32_t written_files = 0;
    uint64_t written_bytes = 0;
    int error = 0;
    at = 24;
    for (uint32_t i = 0; !error && i < count; ++i) {
        uint32_t name_bytes = 0, mode = 0;
        uint64_t size = 0, packed = 0;
        memcpy(&name_bytes, addon + at, 4);
        memcpy(&mode, addon + at + 4, 4);
        memcpy(&size, addon + at + 8, 8);
        memcpy(&packed, addon + at + 16, 8);
        at += 24;
        const char *name = (const char *)(addon + at);
        at += (name_bytes + 7ull) & ~7ull;
        char path[256];
        snprintf(path, sizeof(path), "/private/var/ngpu/%s", name);
        error = var_overlay_gpu_addon_mkdirs(p, scratch, path, ctx);
        if (!error) {
            error = var_overlay_gpu_addon_unpack_file(path, addon + at, packed, size, mode, ctx);
        }
        if (!error) {
            written_files++;
            written_bytes += size;
        }
        at += (packed + 7ull) & ~7ull;
    }
    var_overlay_rc("PUGPUADDON unpack rc", error);
    pudding_ufs_hex("PUGPUADDON files", written_files);
    pudding_ufs_hex("PUGPUADDON bytes", written_bytes);
    if (error) {
        var_overlay_rc("PUGPUADDON rc", error);
        return;
    }

    static const char ext_source[] = "/private/var/ngpu/addons";
    static const char ext_point[] = "/System/Library/Extensions";
    struct mount_args request = {
        .type = scratch + 0x400,
        .path = scratch + 0x420,
        .flags = MNT_RDONLY | MNT_UNION,
        .data = scratch + 0x500,
    };
    int32_t result = 0;
    error = copyout("bindfs", request.type, 7);
    if (!error) error = copyout(ext_point, request.path, sizeof(ext_point));
    if (!error) error = copyout(ext_source, request.data, sizeof(ext_source));
    if (!error) {
        native_bindfs_boot_mount = 1;
        error = mount(p, &request, &result);
        native_bindfs_boot_mount = 0;
    }
    var_overlay_rc("PUGPUADDON mount rc", error);

    int verify_err = error;
    if (!verify_err) {
        static const char *const checks[] = {
            "/System/Library/Extensions/AGXMetalA10.bundle",
            "/System/Library/Extensions/NativeAdrenoMetal.bundle/Info.plist",
            "/System/Library/Extensions/NativeAdrenoMetal.bundle/NativeAdrenoMetal",
            "/System/Library/Extensions/NativeAdrenoMetal.bundle/libvulkan_freedreno.dylib",
            "/System/Library/Extensions/NativeAdrenoMetal.publish",
            "/System/Library/Extensions/NativeAdrenoMetal.clients",
        };
        for (unsigned i = 0; !verify_err && i < sizeof(checks) / sizeof(checks[0]); ++i) {
            vnode_t probe = NULLVP;
            verify_err = vnode_lookup(checks[i], 0, &probe, ctx);
            if (!verify_err && probe != NULLVP) {
                vnode_put(probe);
            }
        }
    }
    var_overlay_rc("PUGPUADDON rc", verify_err);
    if (!verify_err) {
        pudding_fbcon_mark("[PUGPU-ADDON] NativeAdrenoMetal.bundle union-mounted over /System/Library/Extensions\n");
    } else {
        pudding_fbcon_mark("[PUGPU-ADDON] union mount/verify failed (continuing software fallback)\n");
    }
}

static int
var_overlay_write_root_file(const char *path, const char *xml, int len, vfs_context_t ctx)
{
    vnode_t vp = NULLVP;
    int error = vnode_open(path, FWRITE | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644, 0, &vp, ctx);
    if (!error && !pudding_var_overlay_owns(vp)) error = EAUTH;
    if (!error) {
        int resid = len;
        error = vn_rdwr(UIO_WRITE, vp, (caddr_t)(uintptr_t)xml, len, 0,
            UIO_SYSSPACE, IO_NOAUTH | IO_UNIT, vfs_context_ucred(ctx), &resid,
            vfs_context_proc(ctx));
        if (!error && resid) error = EIO;
    }
    if (!error) {
        struct vnode_attr attr;
        VATTR_INIT(&attr);
        VATTR_SET(&attr, va_uid, 0);
        VATTR_SET(&attr, va_gid, 0);
        VATTR_SET(&attr, va_mode, 0644);
        error = vnode_setattr(vp, &attr, ctx);
    }
    if (!error) error = VNOP_FSYNC(vp, MNT_WAIT, ctx);
    if (vp) {
        int close_err = vnode_close(vp, FWRITE, ctx);
        if (!error) error = close_err;
    }
    return error;
}

static int
var_overlay_bindfs_union(proc_t p, user_addr_t scratch, const char *source, const char *point)
{
    struct mount_args request = {
        .type = scratch + 0x400,
        .path = scratch + 0x420,
        .flags = MNT_RDONLY | MNT_UNION,
        .data = scratch + 0x500,
    };
    int32_t result = 0;
    int error = copyout("bindfs", request.type, 7);
    if (!error) error = copyout(point, request.path, strlen(point) + 1);
    if (!error) error = copyout(source, request.data, strlen(source) + 1);
    if (!error) {
        native_bindfs_boot_mount = 1;
        error = mount(p, &request, &result);
        native_bindfs_boot_mount = 0;
    }
    return error;
}

/*
 * RAM-only /Library/Wallpaper phone-idiom catalog bridge (gated on pudding_phone_wall=1):
 * iPadOS 21H461 ships only *~ipad.plist manifests while already shipping the device-neutral
 * Stripe and iPhone-capable Bokeh collections. Under --phone-ui (iPhone11,2), PosterBoard and
 * CollectionsPoster abort in WKWallpaperRepresentingCollectionsManager looking for
 * Collections~iphone.plist / Collections.plist. Union-mount two tiny read-only bindfs overlays
 * (/Library/Wallpaper/Collections first, then /Library/Wallpaper) so both lower collections
 * and upper phone manifests are visible with zero changes to iosroot.img.
 */
__attribute__((noinline)) static void
var_overlay_prepare_phone_wallpaper(proc_t p, user_addr_t scratch, vfs_context_t ctx)
{
    uint32_t enabled = 0;
    if (!PE_parse_boot_argn("pudding_phone_wall", &enabled, sizeof(enabled)) || enabled != 1u) {
        return;
    }
    static const char collections_plist[] =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\"><dict><key>order</key><array>"
        "<string>2939274C-F444-4AA8-806E-6E3FAFBA79B1</string>"
        "<string>D4894D14-DB0F-4D04-AB02-07C39C5E5466</string>"
        "</array></dict></plist>\n";
    static const char default_wallpapers_plist[] =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\"><dict><key>default</key><dict>"
        "<key>collectionIdentifier</key><string>2939274C-F444-4AA8-806E-6E3FAFBA79B1</string>"
        "<key>wallpaperIdentifier</key><integer>7390</integer>"
        "</dict></dict></plist>\n";
    static const char wallpapers_plist[] =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\"><array><dict><key>wallpaperType</key><string>Dynamic</string></dict></array></plist>\n";

    int error = var_overlay_mkdir(p, scratch, "/private/var/nwall", ctx);
    if (!error) error = var_overlay_mkdir(p, scratch, "/private/var/nwall/root", ctx);
    if (!error) error = var_overlay_mkdir(p, scratch, "/private/var/nwall/collections", ctx);
    if (!error) error = var_overlay_write_root_file("/private/var/nwall/collections/Collections~iphone.plist",
        collections_plist, (int)(sizeof(collections_plist) - 1), ctx);
    if (!error) error = var_overlay_write_root_file("/private/var/nwall/collections/Collections.plist",
        collections_plist, (int)(sizeof(collections_plist) - 1), ctx);
    if (!error) error = var_overlay_write_root_file("/private/var/nwall/root/DefaultWallpapers~iphone.plist",
        default_wallpapers_plist, (int)(sizeof(default_wallpapers_plist) - 1), ctx);
    if (!error) error = var_overlay_write_root_file("/private/var/nwall/root/DefaultWallpapers.plist",
        default_wallpapers_plist, (int)(sizeof(default_wallpapers_plist) - 1), ctx);
    if (!error) error = var_overlay_write_root_file("/private/var/nwall/root/Wallpapers~iphone.plist",
        wallpapers_plist, (int)(sizeof(wallpapers_plist) - 1), ctx);
    if (!error) error = var_overlay_write_root_file("/private/var/nwall/root/Wallpapers.plist",
        wallpapers_plist, (int)(sizeof(wallpapers_plist) - 1), ctx);
    var_overlay_rc("PUWALL write rc", error);
    if (!error) {
        error = var_overlay_bindfs_union(p, scratch, "/private/var/nwall/collections", "/Library/Wallpaper/Collections");
        var_overlay_rc("PUWALL col mount rc", error);
    }
    if (!error) {
        error = var_overlay_bindfs_union(p, scratch, "/private/var/nwall/root", "/Library/Wallpaper");
        var_overlay_rc("PUWALL root mount rc", error);
    }
    if (!error) {
        static const char *const checks[] = {
            "/Library/Wallpaper/DefaultWallpapers~ipad.plist",
            "/Library/Wallpaper/DefaultWallpapers~iphone.plist",
            "/Library/Wallpaper/DefaultWallpapers.plist",
            "/Library/Wallpaper/Wallpapers~iphone.plist",
            "/Library/Wallpaper/Collections/Collections~ipad.plist",
            "/Library/Wallpaper/Collections/Collections~iphone.plist",
            "/Library/Wallpaper/Collections/Collections.plist",
            "/Library/Wallpaper/Collections/Stripe.wallpaperCollection",
            "/Library/Wallpaper/Collections/Bokeh.wallpaperCollection",
        };
        for (unsigned i = 0; !error && i < sizeof(checks) / sizeof(checks[0]); ++i) {
            vnode_t probe = NULLVP;
            error = vnode_lookup(checks[i], 0, &probe, ctx);
            if (!error && probe != NULLVP) {
                vnode_put(probe);
            }
        }
    }
    var_overlay_rc("PUWALL rc", error);
    if (!error) {
        pudding_fbcon_mark("[PUWALL] phone wallpaper collections union-mounted over /Library/Wallpaper\n");
    } else {
        pudding_fbcon_mark("[PUWALL] phone wallpaper union mount failed (continuing)\n");
    }
}

int
pudding_var_overlay_boot_prepare(proc_t p, user_addr_t scratch)
{
    int var_logram_arg = 0;
    (void)PE_parse_boot_argn("pudding_var_logram", &var_logram_arg, sizeof(var_logram_arg));
    if (var_logram_arg != 1) var_logram_arg = 0;
    pudding_ufs_hex("PUVAR logram mode", (uint64_t)var_logram_arg);
    pudding_log_puls("entry");
    if (!p || scratch == USER_ADDR_NULL) {
        pudding_fbcon_mark("[PUVAR] scratch/process unavailable\n");
        var_overlay_rc("PUVAR rc", EINVAL);
        return EINVAL;
    }
    const struct pudding_var_overlay_tmpfs_args args = {
        .max_pages = VAR_OVERLAY_BYTES / PAGE_SIZE,
        .max_nodes = VAR_OVERLAY_NODES,
    };
    vfs_context_t kernel_ctx = vfs_context_kernel();
    vfs_context_t ctx = vfs_context_current();
    vnode_t root = NULLVP, lower = NULLVP, parent = NULLVP, mounted = NULLVP;
    mount_t mount = NULL;
    uint64_t source_bytes = 0, copied_bytes = 0;
    unsigned directories = 0, files = 0, links = 0;
    bool logram_unmounted = false;
    bool logram_active = false;
    bool logram_attempted = false;
    int error = 0;
    const char *phase = "root";

    var_overlay_unexpected_logged = 0;
    pudding_fbcon_mark("[PUVAR] M2b prepare begin\n");
    error = vnode_lookup("/", 0, &root, kernel_ctx);
    if (error) goto out;
    phase = "data-guard";
    vnode_t data = NULLVP;
    error = vnode_lookup("/System/Volumes/Data", VNODE_LOOKUP_NOFOLLOW, &data, kernel_ctx);
    if (!error) { vnode_put(data); error = EBUSY; goto out; }
    if (error != ENOENT) goto out;
    error = 0;
    phase = "lower-var";
    error = vnode_lookup(var_overlay_path, VNODE_LOOKUP_NOFOLLOW, &lower, kernel_ctx);
    if (error) goto out;
    if (!vnode_isdir(lower) || !vnode_mount(lower) ||
        strcmp(vfs_statfs(vnode_mount(lower))->f_fstypename, "apfs") ||
        pudding_tz_authenticated_lower(root, lower) != 0 || vnode_mountedhere(lower)) {
        error = EAUTH;
        goto out;
    }
    phase = "validate-manifest";
    error = var_overlay_validate_source(lower, ctx, &source_bytes);
    if (error) goto out;
    phase = "mount-parent";
    error = vnode_lookup("/private", VNODE_LOOKUP_NOFOLLOW, &parent, kernel_ctx);
    if (error) goto out;
    if (!vnode_isdir(parent) || vnode_mount(parent) != vnode_mount(lower)) { error = EAUTH; goto out; }
    phase = "load-tmpfs";
    error = pudding_caches_load_tmpfs();
    if (error) goto out;
    phase = "copy-args";
    error = copyout(&args, scratch, sizeof(args));
    if (error) goto out;
    phase = "release-logram-lower";
    error = pudding_logram_unmount_for_var_overlay();
    var_overlay_rc("PUVAR logram detach rc", error);
    if (error) goto out;
    logram_unmounted = true;
    phase = "mount-tmpfs";
    pudding_log_puls("tmpfs-pre");
    error = kernel_mount("tmpfs", parent, lower, var_overlay_path, CAST_DOWN(void *, scratch),
        sizeof(args), VAR_OVERLAY_FLAGS, 0, kernel_ctx);
    pudding_log_puls("tmpfs-post");
    var_overlay_rc("PUVAR overlay mount rc", error);
    if (error) goto rollback;
    mount = vnode_mountedhere(lower);
    error = vnode_lookup(var_overlay_path, VNODE_LOOKUP_NOFOLLOW, &mounted, kernel_ctx);
    if (!error && (!mount || !vnode_isvroot(mounted) || vnode_mount(mounted) != mount ||
        strcmp(vfs_statfs(mount)->f_fstypename, "tmpfs") ||
        (vfs_flags(mount) & (VAR_OVERLAY_FLAGS | MNT_RDONLY | MNT_UNION)) != VAR_OVERLAY_FLAGS)) error = EAUTH;
    if (error) goto rollback;
    var_overlay_mount = mount;
    pudding_fbcon_mark("[PUVAR] statfs fstype=");
    pudding_fbcon_mark(vfs_statfs(mount)->f_fstypename);
    pudding_fbcon_mark("\n");
    pudding_ufs_hex("PUVAR statfs flags", (uint64_t)(uint32_t)vfs_flags(mount));

    phase = "copy-directories";
    pudding_log_puls("dirs-pre");
    for (unsigned i = 0; !error && i < PUDDING_VAR_OVERLAY_ENTRY_COUNT; ++i) {
        if (pudding_var_overlay_entries[i].type != 'd') continue;
        error = var_overlay_copy_directory(p, scratch, lower, pudding_var_overlay_entries[i].path, ctx);
        if (!error) ++directories;
    }
    pudding_log_puls("dirs-post");
    phase = "copy-files";
    pudding_log_puls("files-pre");
    for (unsigned i = 0; !error && i < PUDDING_VAR_OVERLAY_ENTRY_COUNT; ++i) {
        if (pudding_var_overlay_entries[i].type != 'f') continue;
        error = var_overlay_copy_file(lower, pudding_var_overlay_entries[i].path, ctx, &copied_bytes);
        if (!error) ++files;
    }
    pudding_log_puls("files-post");
    phase = "copy-symlinks";
    for (unsigned i = 0; !error && i < PUDDING_VAR_OVERLAY_ENTRY_COUNT; ++i) {
        if (pudding_var_overlay_entries[i].type != 'l') continue;
        error = var_overlay_copy_symlink(p, scratch, lower, pudding_var_overlay_entries[i].path, ctx);
        if (!error) ++links;
    }
    var_overlay_rc("PUVAR copy rc", error);
    pudding_ufs_hex("PUVAR copied entries", directories + files + links);
    pudding_ufs_hex("PUVAR copied dirs", directories);
    pudding_ufs_hex("PUVAR copied files", files);
    pudding_ufs_hex("PUVAR copied symlinks", links);
    pudding_ufs_hex("PUVAR copied bytes", copied_bytes);
    if (error) goto rollback;
    if (directories != PUDDING_VAR_OVERLAY_DIRECTORY_COUNT || files != PUDDING_VAR_OVERLAY_FILE_COUNT ||
        links != PUDDING_VAR_OVERLAY_SYMLINK_COUNT || copied_bytes != source_bytes) { error = EAUTH; goto rollback; }

    phase = "prepare-child-mountpoints";
    error = var_overlay_mkdir(p, scratch, var_overlay_caches_path, ctx);
    var_overlay_rc("PUVAR caches target rc", error);
    if (!error) error = var_overlay_mkdir(p, scratch, var_overlay_mobile_tmp_path, ctx);
    var_overlay_rc("PUVAR mobile tmp target rc", error);
    if (!error) error = var_overlay_mkdir(p, scratch, var_overlay_cleaner_path, ctx);
    var_overlay_rc("PUVAR cleaner target rc", error);
    if (error) goto rollback;

    phase = "write-probe";
    error = var_overlay_probe_db(ctx);
    pudding_fbcon_mark("[PUVAR] probe function returned\n");
    var_overlay_rc("PUVAR probe function rc", error);
    pudding_log_puls("probe-post");
    if (error) goto rollback;
    pudding_log_puls("logram-pre");
    if (var_logram_arg) {
        phase = "restore-logram";
        logram_attempted = true;
        error = pudding_logram_boot_prepare();
        logram_active = error == 0;
        var_overlay_rc("PUVAR logram remount rc", error);
        if (!error) error = var_overlay_mountpoint(ctx, var_overlay_log_mount);
        if (!error) error = var_overlay_mountpoint(ctx, var_overlay_run_mount);
        var_overlay_rc("PUVAR log access rc", error);
        if (error) goto rollback;
    } else {
        phase = "skip-logram";
        pudding_fbcon_mark("[PUVAR] logram remount skipped\n");
    }

    phase = "caches-child-mount";
    error = pudding_caches_boot_prepare(scratch);
    var_overlay_rc("PUVAR caches mount rc", error);
    if (error) goto out;
    phase = "tempdirs-child-mounts";
    error = pudding_tempdirs_boot_prepare(scratch);
    var_overlay_rc("PUVAR tempdirs mount rc", error);
    if (error) goto out;
    phase = "cryptex-relocate";
    error = var_overlay_relocate_cryptex(p, scratch, root, kernel_ctx, ctx);
    var_overlay_rc("PUCRX rc", error);
    if (error) goto out;
    phase = "lite-policy";
    error = var_overlay_write_lite_policy(ctx);
    if (error) goto out;
    phase = "skip-setup";
    error = var_overlay_write_skip_setup(p, scratch, ctx);
    if (error) goto out;
    phase = "gpu-addon";
    var_overlay_prepare_gpu_addon(p, scratch, ctx);
    phase = "phone-wallpaper";
    var_overlay_prepare_phone_wallpaper(p, scratch, ctx);
    phase = "complete";
    goto out;

rollback:
    if (mounted) { vnode_put(mounted); mounted = NULLVP; }
    if (logram_unmounted) (void)var_overlay_rollback(lower, kernel_ctx, logram_active, logram_attempted);
out:
    pudding_fbcon_mark(error ? "[PUVAR] M2b failed phase=" : "[PUVAR] M2b complete phase=");
    pudding_fbcon_mark(phase);
    pudding_fbcon_mark("\n");
    var_overlay_rc("PUVAR rc", error);
    if (mounted) vnode_put(mounted);
    if (parent) vnode_put(parent);
    if (lower) vnode_put(lower);
    if (root) vnode_put(root);
    pudding_log_puls("out-pre");
    pudding_log_pump();
    pudding_log_puls("exit");
    return error;
}
