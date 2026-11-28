/* Scoped RAM namespace. The owning mount serializes every call and keeps
 * the storage slot charged until vnode and backing teardown both finish. */
#ifndef PUDDING_LOGRAM_NAMESPACE_H
#define PUDDING_LOGRAM_NAMESPACE_H

#include <sys/types.h>
#include <stdint.h>

#define PUDDING_LOGRAM_SLOTS 5u
#define PUDDING_LOGRAM_SOCKET_SLOTS 3u
#define PUDDING_LOGRAM_FIRST_INO 3u

enum pudding_logram_scope { LOGRAM_FILES, LOGRAM_SOCKETS };
enum pudding_logram_kind { LOGRAM_REGULAR, LOGRAM_SOCKET };
enum pudding_logram_name { LOGRAM_CURRENT, LOGRAM_ROT1, LOGRAM_ROT2, LOGRAM_SYSLOG, LOGRAM_NAMES };
enum pudding_logram_phase { LOGRAM_FREE, LOGRAM_PENDING, LOGRAM_LINKED, LOGRAM_UNLINKED, LOGRAM_RETIRING };

/* inode 0 is the distinguished absence token, not any live vnode. */
struct pudding_logram_id { uint32_t inode; unsigned slot; };
struct pudding_logram_entry {
    uint32_t inode;
    enum pudding_logram_phase phase;
    enum pudding_logram_name name;
};
struct pudding_logram_namespace {
    uint64_t next_inode;
    enum pudding_logram_scope scope;
    struct pudding_logram_entry slots[PUDDING_LOGRAM_SLOTS];
};

int pudding_logram_ns_init(struct pudding_logram_namespace *, enum pudding_logram_scope);
/* A returned canonical index is only valid in the given scope. */
int pudding_logram_ns_name(const struct pudding_logram_namespace *, const char *, size_t, enum pudding_logram_name *);
const char *pudding_logram_ns_spelling(enum pudding_logram_name);
/* Lookup returns EAGAIN while the name is reserved and ENOENT if missing. */
int pudding_logram_ns_lookup(const struct pudding_logram_namespace *, enum pudding_logram_name,
    struct pudding_logram_id *);
/* Reservation is invisible until publish; finish is the only free operation.
 * A failed create uses retire on its pending id, then finishes after cleanup. */
int pudding_logram_ns_reserve(struct pudding_logram_namespace *, enum pudding_logram_name,
    enum pudding_logram_kind, struct pudding_logram_id *);
int pudding_logram_ns_publish(struct pudding_logram_namespace *, struct pudding_logram_id);
int pudding_logram_ns_unlink(struct pudding_logram_namespace *, enum pudding_logram_name,
    struct pudding_logram_id);
int pudding_logram_ns_rename(struct pudding_logram_namespace *, enum pudding_logram_name,
    struct pudding_logram_id, enum pudding_logram_name, struct pudding_logram_id);
/* Owner must prove no vnode/open/in-flight references before retiring an
 * unlinked inode; for pending inserts only the creator may initiate abort. */
int pudding_logram_ns_retire(struct pudding_logram_namespace *, struct pudding_logram_id);
int pudding_logram_ns_finish(struct pudding_logram_namespace *, struct pudding_logram_id);

#endif
