#include "pudding_logram_namespace.h"

#include <libkern/libkern.h>
#include <sys/errno.h>

static const char * const names[LOGRAM_NAMES] = {
    [LOGRAM_CURRENT] = "launchd.log",
    [LOGRAM_ROT1] = "launchd.log.1",
    [LOGRAM_ROT2] = "launchd.log.2",
    [LOGRAM_SYSLOG] = "syslog",
};

static bool
allowed(const struct pudding_logram_namespace *ns, enum pudding_logram_name name)
{
    return ns->scope == LOGRAM_FILES ? (unsigned)name < LOGRAM_SYSLOG : name == LOGRAM_SYSLOG;
}

static unsigned
capacity(const struct pudding_logram_namespace *ns)
{
    return ns->scope == LOGRAM_FILES ? PUDDING_LOGRAM_SLOTS : PUDDING_LOGRAM_SOCKET_SLOTS;
}

static struct pudding_logram_entry *
validate(struct pudding_logram_namespace *ns, struct pudding_logram_id id)
{
    if (id.inode < PUDDING_LOGRAM_FIRST_INO || id.slot >= capacity(ns)) return NULL;
    struct pudding_logram_entry *entry = &ns->slots[id.slot];
    if (entry->phase == LOGRAM_FREE || entry->inode != id.inode) return NULL;
    return entry;
}

int
pudding_logram_ns_init(struct pudding_logram_namespace *ns, enum pudding_logram_scope scope)
{
    if (scope != LOGRAM_FILES && scope != LOGRAM_SOCKETS) return EINVAL;
    bzero(ns, sizeof(*ns));
    ns->next_inode = PUDDING_LOGRAM_FIRST_INO;
    ns->scope = scope;
    return 0;
}

const char *
pudding_logram_ns_spelling(enum pudding_logram_name name)
{
    return (unsigned)name < LOGRAM_NAMES ? names[name] : NULL;
}

int
pudding_logram_ns_name(const struct pudding_logram_namespace *ns, const char *s, size_t len,
    enum pudding_logram_name *name)
{
    for (unsigned i = 0; i < LOGRAM_NAMES; ++i) {
        if (allowed(ns, (enum pudding_logram_name)i) && len == strlen(names[i]) && !memcmp(s, names[i], len)) {
            *name = (enum pudding_logram_name)i;
            return 0;
        }
    }
    return ENOENT;
}

int
pudding_logram_ns_lookup(const struct pudding_logram_namespace *ns, enum pudding_logram_name name,
    struct pudding_logram_id *id)
{
    *id = (struct pudding_logram_id){0};
    if (!allowed(ns, name)) return ENOENT;
    for (unsigned i = 0; i < capacity(ns); ++i) {
        const struct pudding_logram_entry *entry = &ns->slots[i];
        if (entry->name != name) continue;
        if (entry->phase == LOGRAM_PENDING) return EAGAIN;
        if (entry->phase == LOGRAM_LINKED) {
            *id = (struct pudding_logram_id){.inode = entry->inode, .slot = i};
            return 0;
        }
    }
    return ENOENT;
}

int
pudding_logram_ns_reserve(struct pudding_logram_namespace *ns, enum pudding_logram_name name,
    enum pudding_logram_kind kind, struct pudding_logram_id *id)
{
    *id = (struct pudding_logram_id){0};
    if (!allowed(ns, name) || (ns->scope == LOGRAM_FILES ? kind != LOGRAM_REGULAR : kind != LOGRAM_SOCKET))
        return ENOTSUP;
    struct pudding_logram_id existing;
    int error = pudding_logram_ns_lookup(ns, name, &existing);
    if (error != ENOENT) return error ? error : EEXIST;
    if (ns->next_inode > UINT32_MAX) return ENOSPC;
    for (unsigned i = 0; i < capacity(ns); ++i) {
        struct pudding_logram_entry *entry = &ns->slots[i];
        if (entry->phase != LOGRAM_FREE) continue;
        entry->inode = (uint32_t)ns->next_inode++;
        entry->name = name;
        entry->phase = LOGRAM_PENDING;
        *id = (struct pudding_logram_id){.inode = entry->inode, .slot = i};
        return 0;
    }
    return ENOSPC;
}

int
pudding_logram_ns_publish(struct pudding_logram_namespace *ns, struct pudding_logram_id id)
{
    struct pudding_logram_entry *entry = validate(ns, id);
    if (!entry || entry->phase != LOGRAM_PENDING) return ESTALE;
    entry->phase = LOGRAM_LINKED;
    return 0;
}

int
pudding_logram_ns_unlink(struct pudding_logram_namespace *ns, enum pudding_logram_name name,
    struct pudding_logram_id id)
{
    struct pudding_logram_entry *entry = validate(ns, id);
    if (!entry || entry->phase != LOGRAM_LINKED || entry->name != name) return ESTALE;
    entry->phase = LOGRAM_UNLINKED;
    return 0;
}

int
pudding_logram_ns_rename(struct pudding_logram_namespace *ns, enum pudding_logram_name old_name,
    struct pudding_logram_id old_id, enum pudding_logram_name new_name, struct pudding_logram_id expected)
{
    if (ns->scope != LOGRAM_FILES || !allowed(ns, old_name) || !allowed(ns, new_name)) return ENOTSUP;
    struct pudding_logram_entry *source = validate(ns, old_id);
    if (!source || source->phase != LOGRAM_LINKED || source->name != old_name) return ESTALE;
    struct pudding_logram_id observed;
    int error = pudding_logram_ns_lookup(ns, new_name, &observed);
    if (error != 0 && error != ENOENT) return error;
    if (expected.inode != observed.inode || (expected.inode && expected.slot != observed.slot)) return ESTALE;
    if (old_name == new_name) return 0;
    if (observed.inode) ns->slots[observed.slot].phase = LOGRAM_UNLINKED;
    source->name = new_name;
    return 0;
}

int
pudding_logram_ns_retire(struct pudding_logram_namespace *ns, struct pudding_logram_id id)
{
    struct pudding_logram_entry *entry = validate(ns, id);
    if (!entry || (entry->phase != LOGRAM_PENDING && entry->phase != LOGRAM_UNLINKED)) return ESTALE;
    entry->phase = LOGRAM_RETIRING;
    return 0;
}

int
pudding_logram_ns_finish(struct pudding_logram_namespace *ns, struct pudding_logram_id id)
{
    struct pudding_logram_entry *entry = validate(ns, id);
    if (!entry || entry->phase != LOGRAM_RETIRING) return ESTALE;
    *entry = (struct pudding_logram_entry){0};
    return 0;
}
