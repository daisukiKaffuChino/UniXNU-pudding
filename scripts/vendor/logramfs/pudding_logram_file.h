/* Pudding volatile log-file storage; not a standalone VFS implementation. */
#ifndef PUDDING_LOGRAM_FILE_H
#define PUDDING_LOGRAM_FILE_H

#include <kern/locks.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <sys/vnode.h>

/* Stock 21H461 initializes LogFileMaxSize to 7 MiB. Leave headroom for
 * the triggering write and stdio flush; configuration overrides are not
 * assumed to fit. These limits are independent of each other. */
#define PUDDING_LOGRAM_FILE_CAPACITY (8u * 1024u * 1024u)
#define PUDDING_LOGRAM_FILE_WRITE_LIMIT (128u * 1024u)

/* One object per regular inode, pinned by the caller throughout every op.
 * The enclosing filesystem must keep a hard limit on charged inode slots,
 * including outstanding vnodes for unlinked files. Never copy this object. */
struct pudding_logram_file {
    lck_mtx_t lock;
    char *contents;
    char *stage;
    size_t size;
    size_t allocated;
    bool mutating;
};

/* init/destroy are exclusive lifetime transitions, outside namespace locks.
 * Destroy only after all inode users are drained. */
int pudding_logram_file_init(struct pudding_logram_file *);
void pudding_logram_file_destroy(struct pudding_logram_file *);
size_t pudding_logram_file_size(struct pudding_logram_file *);
int pudding_logram_file_read(struct pudding_logram_file *, uio_t);
/* For a live VREG with UBC initialized; no mmap, pagein/out, or clustered I/O
 * may be admitted by the owning filesystem. All size changes go through this
 * API. Caller checks access, mount flags, and vnode type before entering. */
int pudding_logram_file_write(struct pudding_logram_file *, vnode_t, uio_t, bool append);
int pudding_logram_file_resize(struct pudding_logram_file *, vnode_t, uint64_t);

#endif
