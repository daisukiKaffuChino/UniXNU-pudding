/* Included only in pudding_ufs.c, after its read-only file-block transport. */
extern const struct vr_crypto vr_xnu_crypto;
extern int pudding_owner_crypto_ready(void);
extern int pudding_owner_publish_mounted_boot_manifest(const char *cache_path);
static struct {
    uint8_t *envelope;
    size_t envelope_bytes;
    struct vr_view view;
    uint8_t envelope_sha384[48];
    int authenticated;
} pudding_vr[2];

static int pudding_vr_hash(const void *p, size_t n, uint8_t out[32])
{
    return pudding_owner_crypto_ready() && vr_xnu_crypto.sha256 &&
        vr_xnu_crypto.sha256(p, n, out);
}
static int pudding_vr_rsa(const uint8_t key[VR_KEY_BYTES], const uint8_t digest[32],
    const uint8_t signature[VR_SIGNATURE_BYTES])
{
    return pudding_owner_crypto_ready() && vr_xnu_crypto.rsa3072_sha256 &&
        vr_xnu_crypto.rsa3072_sha256(key, digest, signature);
}
static const struct vr_crypto pudding_vr_crypto = {pudding_vr_hash, pudding_vr_rsa};
static int pudding_vr_read(void *ctx, uint64_t block, uint32_t count, uint8_t *dst)
{
    (void)ctx;
    return count && count <= DATA_BYTES / VR_BLOCK_BYTES &&
        block < PUDDING_UFS_IMAGE_BLOCKS && count <= PUDDING_UFS_IMAGE_BLOCKS - block &&
        ufs_read_file_blocks(block, count, dst) == 0;
}
static int pudding_vr_begin(void *ctx)
{
    if (!pudding_owner_crypto_ready()) return 0;
    SHA256_Init((SHA256_CTX *)ctx); return 1;
}
static int pudding_vr_update(void *ctx, const void *p, size_t n)
{
    if (!pudding_owner_crypto_ready()) return 0;
    SHA256_Update((SHA256_CTX *)ctx, p, n); return 1;
}
static int pudding_vr_end(void *ctx, uint8_t digest[32])
{
    if (!pudding_owner_crypto_ready()) return 0;
    SHA256_Final(digest, (SHA256_CTX *)ctx); return 1;
}
static void pudding_vr_discard(void)
{
    for (unsigned i = 0; i < 2; ++i) {
        pudding_vr[i].authenticated = 0;
        bzero(&pudding_vr[i].view, sizeof(pudding_vr[i].view));
        if (pudding_vr[i].envelope)
            kmem_free(kernel_map, (vm_offset_t)pudding_vr[i].envelope, pudding_vr[i].envelope_bytes);
        pudding_vr[i].envelope = NULL;
        pudding_vr[i].envelope_bytes = 0;
        bzero(pudding_vr[i].envelope_sha384, 48);
    }
}
/* Probe holds pudding_ufs_lock; no published reader or logger can use bounce. */
static int pudding_vr_authenticate(void)
{
    const uint8_t *prefix[2] = {pudding_vr_prefix_0, pudding_vr_prefix_1};
    const uint8_t *expected[2] = {pudding_vr_envelope_sha384_0, pudding_vr_envelope_sha384_1};
    uint8_t digest[32];
    const char *phase = "header";
    pudding_vr_discard();
    if (!pudding_owner_crypto_ready()) {
        pudding_fbcon_mark("vr: crypto not ready");
        return EAUTH;
    }
    if (
        PUDDING_VR_SOURCE_BYTES != PUDDING_UFS_IMAGE_BLOCKS * PUDDING_UFS_BLOCK ||
        !pudding_vr_hash(pudding_ufs.bounce, 4096, digest) ||
        !pv_same(digest, pudding_vr_header_sha256, 32) ||
        pv_le(pudding_ufs.bounce + 8, 4) != 1 ||
        pv_le(pudding_ufs.bounce + 12, 4) != 2 ||
        pv_le(pudding_ufs.bounce + 16, 8) != PUDDING_VR_SOURCE_BYTES) goto fail;
    for (unsigned i = 0; i < 2; ++i) {
        const uint8_t *e = pudding_ufs.bounce + 24 + 128 * i;
        if (!pv_geometry_valid(&pudding_vr_geometry[i], PUDDING_VR_SOURCE_BYTES) ||
            pv_le(e + 32, 8) != pudding_vr_geometry[i].raw_base ||
            pv_le(e + 40, 8) != pudding_vr_geometry[i].raw_bytes) goto fail;
    }
    if (pudding_vr_geometry[0].raw_base + pudding_vr_geometry[0].raw_bytes >
        pudding_vr_geometry[1].raw_base) goto fail;
    for (unsigned i = 0; i < 2; ++i) {
        const struct pv_geometry *g = &pudding_vr_geometry[i];
        uint64_t count = g->raw_bytes / VR_BLOCK_BYTES + (g->raw_bytes % VR_BLOCK_BYTES != 0);
        size_t bytes = PV_PREFIX_BYTES + (size_t)count * 32;
        vm_offset_t va = 0;
        SHA256_CTX context;
        SHA384_CTX manifest_context;
        struct pv_io io = {&context, pudding_vr_read, pudding_vr_begin, pudding_vr_update, pudding_vr_end};
        uint64_t started = mach_absolute_time(), elapsed;
        pudding_ufs_hex("vr: scan begin window", i);
        phase = "allocation";
        if (count > (SIZE_MAX - PV_PREFIX_BYTES) / 32 ||
            kmem_alloc(kernel_map, &va, bytes, KMA_NONE, VM_KERN_MEMORY_BSD) != KERN_SUCCESS || !va) goto fail;
        pudding_vr[i].envelope = (uint8_t *)va;
        pudding_vr[i].envelope_bytes = bytes;
        phase = "rebuild authentication";
        if (!pv_rebuild(g, PUDDING_VR_SOURCE_BYTES, prefix[i], pudding_vr_key,
            (uint8_t *)va, bytes, pudding_ufs.bounce, DATA_BYTES, &io,
            &pudding_vr_crypto, &pudding_vr[i].view)) goto fail;
        phase = "envelope crypto readiness";
        if (!pudding_owner_crypto_ready()) goto fail;
        SHA384_Init(&manifest_context);
        if (!pudding_owner_crypto_ready()) goto fail;
        SHA384_Update(&manifest_context, (const void *)va, bytes);
        if (!pudding_owner_crypto_ready()) goto fail;
        SHA384_Final(pudding_vr[i].envelope_sha384, &manifest_context);
        phase = "envelope digest mismatch";
        if (!pv_same(pudding_vr[i].envelope_sha384, expected[i], 48)) goto fail;
        absolutetime_to_nanoseconds(mach_absolute_time() - started, &elapsed);
        pudding_ufs_hex("vr: scan done window", i);
        pudding_ufs_hex("vr: scan elapsed ms", elapsed / 1000000);
    }
    pudding_vr[0].authenticated = pudding_vr[1].authenticated = 1;
    return 0;
fail:
    pudding_fbcon_mark("vr: failed ");
    pudding_fbcon_mark(phase);
    pudding_ufs_hex("vr: error", EAUTH);
    pudding_vr_discard();
    return EAUTH;
}
static int pudding_vr_verify(unsigned window, uint64_t file_block, uint32_t count, const uint8_t *data)
{
    return window < 2 && pudding_vr[window].authenticated &&
        pv_verify_range(&pudding_vr_geometry[window], &pudding_vr[window].view,
            file_block, count, data, &pudding_vr_crypto);
}
static int pudding_vr_hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
int pudding_verified_block_manifest_sha384(dev_t device, const char *actual_volume_uuid, uint8_t out[48]);
int pudding_verified_block_manifest_sha384(dev_t device, const char *actual_volume_uuid, uint8_t out[48])
{
    uint8_t uuid[16];
    unsigned byte = 0;
    int w = minor(device);
    if (out) bzero(out, 48);
    if (!out || !actual_volume_uuid || !pudding_ufs.ready || w < 0 || w > 1 ||
        major(device) != pudding_ufs.bmajor || !pudding_ufs.win[w].valid ||
        !pudding_vr[w].authenticated || pudding_vr[w].view.generation != 1 ||
        strnlen(actual_volume_uuid, 37) != 36) return 0;
    for (unsigned pos = 0; pos < 36;) {
        if (pos == 8 || pos == 13 || pos == 18 || pos == 23) {
            if (actual_volume_uuid[pos++] != '-') return 0;
        } else {
            int hi = pudding_vr_hex(actual_volume_uuid[pos++]);
            int lo = pudding_vr_hex(actual_volume_uuid[pos++]);
            if (hi < 0 || lo < 0) return 0;
            uuid[byte++] = (uint8_t)((hi << 4) | lo);
        }
    }
    if (!pv_same(uuid, pudding_vr[w].view.volume_uuid, 16)) return 0;
    bcopy(pudding_vr[w].envelope_sha384, out, 48);
    return 1;
}

#if defined(XNU_PUDDING_UFS_OWNER_MANIFEST) && XNU_PUDDING_UFS_OWNER_MANIFEST
int native_verified_block_manifest_sha384(dev_t device, const char *actual_volume_uuid, uint8_t out[48]);
int native_verified_block_manifest_sha384(dev_t device, const char *actual_volume_uuid, uint8_t out[48])
{
    return pudding_verified_block_manifest_sha384(device, actual_volume_uuid, out);
}
#endif
