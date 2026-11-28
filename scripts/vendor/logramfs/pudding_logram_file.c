#include "pudding_logram_file.h"

#include <kern/assert.h>
#include <kern/kalloc.h>
#include <libkern/libkern.h>
#include <sys/errno.h>
#include <sys/systm.h>
#include <sys/ubc.h>
#include <sys/uio_internal.h>

#define CAP PUDDING_LOGRAM_FILE_CAPACITY
#define READ_CHUNK 512u
#define STAGE PUDDING_LOGRAM_FILE_WRITE_LIMIT
#define FIRST_ALLOCATION (16u * 1024u)

static LCK_GRP_DECLARE(logram_file_locks, "pudding logram file");

int
pudding_logram_file_init(struct pudding_logram_file *file)
{
    bzero(file, sizeof(*file));
    file->stage = kalloc_data(STAGE, Z_WAITOK | Z_ZERO);
    if (!file->stage) {
        return ENOMEM;
    }
    lck_mtx_init(&file->lock, &logram_file_locks, LCK_ATTR_NULL);
    return 0;
}

void
pudding_logram_file_destroy(struct pudding_logram_file *file)
{
    assert(!file->mutating);
    lck_mtx_destroy(&file->lock, &logram_file_locks);
    if (file->contents) {
        bzero(file->contents, file->allocated);
        kfree_data(file->contents, file->allocated);
    }
    bzero(file->stage, STAGE);
    kfree_data(file->stage, STAGE);
    bzero(file, sizeof(*file));
}

static void
claim_mutation(struct pudding_logram_file *file)
{
    lck_mtx_lock(&file->lock);
    while (file->mutating) {
        /* Condition and wakeup are under the same lock. msleep drops and
         * reacquires it; no namespace lock may be held by the caller. */
        (void)msleep(&file->mutating, &file->lock, PINOD, "pdlogram", NULL);
    }
    file->mutating = true;
    lck_mtx_unlock(&file->lock);
}

static void
release_mutation(struct pudding_logram_file *file)
{
    lck_mtx_lock(&file->lock);
    file->mutating = false;
    wakeup(&file->mutating);
    lck_mtx_unlock(&file->lock);
}

/* Mutation claim is held. Publish replacement with the reader mutex; no
 * reader can retain the old buffer outside it. Charge per-inode backing from
 * 16 KiB to 8 MiB, with at most the current and next allocation during growth. */
static int
reserve_capacity(struct pudding_logram_file *file, size_t need)
{
    size_t old_allocated = file->allocated;
    if (need <= old_allocated) return 0;
    assert(need <= CAP);
    size_t next = old_allocated ? old_allocated : FIRST_ALLOCATION;
    while (next < need) next *= 2;
    char *memory = kalloc_data(next, Z_WAITOK | Z_ZERO);
    if (!memory) return ENOMEM;

    char *old = file->contents;
    if (file->size) memcpy(memory, old, file->size);
    lck_mtx_lock(&file->lock);
    file->contents = memory;
    file->allocated = next;
    lck_mtx_unlock(&file->lock);
    if (old) {
        bzero(old, old_allocated);
        kfree_data(old, old_allocated);
    }
    return 0;
}

size_t
pudding_logram_file_size(struct pudding_logram_file *file)
{
    lck_mtx_lock(&file->lock);
    size_t size = file->size;
    lck_mtx_unlock(&file->lock);
    return size;
}

int
pudding_logram_file_read(struct pudding_logram_file *file, uio_t uio)
{
    char bounce[READ_CHUNK];
    if (uio_rw(uio) != UIO_READ || uio_offset(uio) < 0 || uio_resid(uio) < 0) {
        return EINVAL;
    }
    while (uio_resid(uio) > 0) {
        uint64_t offset = (uint64_t)uio_offset(uio);
        user_ssize_t before = uio_resid(uio);
        lck_mtx_lock(&file->lock);
        if (offset >= file->size) {
            lck_mtx_unlock(&file->lock);
            break;
        }
        size_t count = (size_t)(file->size - offset);
        if (count > (uint64_t)before) count = (size_t)before;
        if (count > sizeof(bounce)) count = sizeof(bounce);
        memcpy(bounce, file->contents + offset, count);
        lck_mtx_unlock(&file->lock);
        int error = uiomove(bounce, (int)count, uio);
        if (error) return error;
        if (uio_resid(uio) != before - (user_ssize_t)count) return EIO;
    }
    return 0;
}

/* Resizing UBC can call back into VM. The data mutex is not held and the
 * owner must reject paging/mapping operations; the mutation claim prevents
 * a second writer from reordering published UBC sizes. On a shrink error
 * XNU may already have changed the UBC size, so restore it before returning. */
static int
publish_size(vnode_t vp, size_t old_size, size_t new_size)
{
    if (old_size == new_size) return 0;
    int error = ubc_setsize_ex(vp, (off_t)new_size, 0);
    if (error && new_size < old_size && error != ENOENT) {
        /* Restore grows the size, so this cannot perform shrink invalidation. */
        (void)ubc_setsize_ex(vp, (off_t)old_size, UBC_SETSIZE_NO_FS_REENTRY);
    }
    return error;
}

/* Build from the active cursor, not its original capacity. Preserve the
 * source space class and only copy the requested residual (VFS may have
 * clipped it). Unsupported address-space classes do not enter copyin. */
static int
stage_write(struct pudding_logram_file *file, uio_t uio, size_t count)
{
    int segment = uio->uio_segflg;
    if (segment != UIO_USERSPACE32 && segment != UIO_USERSPACE64 && segment != UIO_SYSSPACE) {
        return ENOTSUP;
    }
    int iov_count = uio_iovcnt(uio);
    if (iov_count < 1 || iov_count > UIO_MAXIOV) return EINVAL;
    uio_t staging_uio = uio_create(iov_count, 0, segment, UIO_WRITE);
    if (!staging_uio) return ENOMEM;
    size_t remaining = count;
    int error = 0;
    for (int i = 0; i < iov_count && remaining; ++i) {
        user_addr_t addr;
        user_size_t len;
        if (uio_getiov(uio, i, &addr, &len)) {
            error = EINVAL;
            break;
        }
        if (len > remaining) len = remaining;
        if (len && uio_addiov(staging_uio, addr, len)) {
            error = EINVAL;
            break;
        }
        remaining -= (size_t)len;
    }
    if (!error && remaining) error = EINVAL;
    if (!error) error = uiomove(file->stage, (int)count, staging_uio);
    if (!error && uio_resid(staging_uio) != 0) error = EIO;
    uio_free(staging_uio);
    return error;
}

static void
consume_write(uio_t uio, off_t offset)
{
    /* uio_update updates one iovec, not a complete vector. The bounded
     * active source was just copied successfully, so each step has a span. */
    uio_setoffset(uio, offset);
    while (uio_resid(uio) > 0) {
        uio_update(uio, 0);
        user_size_t count = uio_curriovlen(uio);
        user_size_t left = (user_size_t)uio_resid(uio);
        assert(count != 0);
        if (!count) break;
        uio_update(uio, count < left ? count : left);
    }
}

int
pudding_logram_file_write(struct pudding_logram_file *file, vnode_t vp, uio_t uio, bool append)
{
    off_t requested = uio_offset(uio);
    user_ssize_t residual = uio_resid(uio);
    if (uio_rw(uio) != UIO_WRITE || requested < 0 || residual < 0) return EINVAL;
    if (!residual) return 0;
    if ((uint64_t)residual > STAGE) return EFBIG;

    claim_mutation(file);
    size_t old_size = pudding_logram_file_size(file);
    uint64_t offset = append ? old_size : (uint64_t)requested;
    size_t count = (size_t)residual;
    int error = ENOSPC;
    if (offset <= CAP && count <= CAP - offset) {
        error = stage_write(file, uio, count);
        if (!error) {
            size_t end = (size_t)offset + count;
            size_t size = end > old_size ? end : old_size;
            error = reserve_capacity(file, size);
            if (!error) error = publish_size(vp, old_size, size);
            if (!error) {
                lck_mtx_lock(&file->lock);
                if (offset > old_size) bzero(file->contents + old_size, (size_t)offset - old_size);
                memcpy(file->contents + offset, file->stage, count);
                file->size = size;
                lck_mtx_unlock(&file->lock);
                consume_write(uio, (off_t)offset);
            }
        }
        bzero(file->stage, count);
    }
    release_mutation(file);
    return error;
}

int
pudding_logram_file_resize(struct pudding_logram_file *file, vnode_t vp, uint64_t size)
{
    if (size > CAP) return ENOSPC;
    claim_mutation(file);
    size_t old_size = pudding_logram_file_size(file);
    int error = reserve_capacity(file, (size_t)size);
    if (!error) error = publish_size(vp, old_size, (size_t)size);
    if (!error && old_size != size) {
        lck_mtx_lock(&file->lock);
        if (size > old_size) bzero(file->contents + old_size, (size_t)size - old_size);
        else bzero(file->contents + size, old_size - (size_t)size);
        file->size = (size_t)size;
        lck_mtx_unlock(&file->lock);
    }
    release_mutation(file);
    return error;
}
