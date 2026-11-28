/* PROPOSED SOURCE ADDITION ONLY: include in apfs_vfsops.c immediately after
 * pudding_owner_mount_identity(). Not a stand-alone translation unit.
 * Caller holds iocounts on root/lower and vfs_busy(vnode_mount(root)).
 * Reuses the real APFS backend identity validator; never republishes manifest.
 */
extern int pudding_verified_block_manifest_sha384(dev_t, const char *, uint8_t [48]);
int pudding_tz_authenticated_lower(vnode_t root, vnode_t lower);
int
pudding_tz_authenticated_lower(vnode_t root, vnode_t lower)
{
    dev_t device = NODEV;
    uuid_string_t uuid;
    uint8_t digest[48];
    mount_t mp;
    if (root == NULLVP || lower == NULLVP || root != rootvnode)
        return EAUTH;
    mp = vnode_mount(root);
    if (mp == NULL || vnode_mount(lower) != mp ||
        !pudding_owner_mount_identity(root, mp, &device, uuid) ||
        strcmp(uuid, "04769d26-2ca0-4825-b443-e2e5f88300f2") != 0)
        return EAUTH;
    /* This validates authenticated generation 1, device and actual volume UUID.
     * No digest is synthesized, no boolean readiness global is trusted alone. */
    return pudding_verified_block_manifest_sha384(device, uuid, digest) ? 0 : EAUTH;
}
