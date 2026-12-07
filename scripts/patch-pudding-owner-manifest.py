#!/usr/bin/env python3
"""Install only pudding APFS identity and owner publisher support (no device I/O).
Run after normal pudding source assembly. --check is read-only; --self-test
checks patch invariants; --compile replays just affected existing XNU recipes.
"""
import argparse
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
RESEARCH_ROOT = ROOT.parent
TREE = RESEARCH_ROOT / 'UniXNU/out/pudding/ipados-17.7.11-21H461/pudding/tree'
GATE = '#if defined(XNU_OWNER_BOOT_MANIFEST) && XNU_OWNER_BOOT_MANIFEST'
MARKER = '/* PUDDING_OWNER_BOOT_MANIFEST: target-local authenticated mount publication. */'
READY = r'''#include <libkern/crypto/crypto_internal.h>
#include <corecrypto/ccdigest.h>
extern "C" int pudding_owner_crypto_ready(void);
extern "C" int
pudding_owner_crypto_ready(void)
{
    // Registration is one-shot; never call a wrapper before its provider exists.
    crypto_functions_t f = g_crypto_funcs;
    if (!f || !f->ccsha256_di || !f->ccsha384_di ||
        !f->ccdigest_init_fn || !f->ccdigest_update_fn ||
        !f->ccrsa_make_pub_fn || !f->ccrsa_verify_pkcs1v15_fn) return 0;
    const struct ccdigest_info *a = f->ccsha256_di, *b = f->ccsha384_di;
    return a->initial_state && a->compress && a->final &&
        b->initial_state && b->compress && b->final &&
        a->output_size == 32 && b->output_size == 48 &&
        a->state_size == 32 && b->state_size == 64 &&
        a->block_size == 64 && b->block_size == 128 &&
        ccdigest_di_size(a) <= sizeof(SHA256_CTX) &&
        ccdigest_di_size(b) <= sizeof(SHA384_CTX);
}
'''

def canonical():
    patch = (RESEARCH_ROOT / 'UniXNU/patches/xnu/offline-owner-boot-manifest.patch').read_text()
    added = ''.join(line[1:] + '\n' for line in patch.splitlines()
                    if line.startswith('+') and not line.startswith('+++'))
    if not (added.startswith(GATE + '\n') and added.endswith('#endif\n\n')):
        raise ValueError('canonical owner patch framing changed')
    return added

def publisher():
    old = canonical()
    new = old.replace(GATE, MARKER + '\n#define PUDDING_OWNER_BOOT_MANIFEST 1\n' +
                      '#if PUDDING_OWNER_BOOT_MANIFEST', 1)
    new = new.replace('#include <libkern/crypto/sha2.h>\n',
                      '#include <libkern/crypto/sha2.h>\n' + READY, 1)
    new = new.replace('native_verified_block_manifest_sha384',
                      'pudding_verified_block_manifest_sha384')
    new = new.replace('if (rootDevice == cacheDevice ||',
                      'if (!pudding_owner_crypto_ready() || rootDevice == cacheDevice ||', 1)
    # Keep domain/role framing, readback and failure cleanup byte-for-byte.
    if new[new.index('\tSHA384_CTX context;'):] != old[old.index('\tSHA384_CTX context;'):]:
        raise ValueError('owner digest framing or publication semantics changed')
    return new

def transform(text):
    old, new = canonical(), publisher()
    if MARKER in text:
        if text.count(new) != 1 or text.count(MARKER) != 1:
            raise ValueError('installed owner publisher drifted; refusing overwrite')
        return text
    if text.count(old) != 1:
        raise ValueError('expected exactly one pristine owner publisher block')
    return text.replace(old, new, 1)

def self_test():
    original = 'before\n' + canonical() + 'after\n'
    changed = transform(original)
    assert transform(changed) == changed
    assert changed.startswith('before\n') and changed.endswith('after\n')
    for bad in ['missing', original + canonical(), changed.replace('rootRole = 1', 'rootRole = 3')]:
        try:
            transform(bad)
        except ValueError:
            pass
        else:
            raise AssertionError('failed to refuse missing/duplicate/drifted block')
    assert '#define XNU_OWNER_BOOT_MANIFEST' not in publisher()
    print('PASS installer idempotence, refusal, unchanged digest/readback, isolated gate')
    readiness_test()
    mounted_helper_test()

def mounted_helper_test():
    source = (ROOT / 'scripts/vendor/apfs/apfs_vfsops.c').read_text()
    begin = source.index('int\npudding_owner_publish_mounted_boot_manifest(')
    body = source[begin:source.index('/* Nothing is ever dirty. */', begin)]
    prefix = r'''
#include <assert.h>
#include <string.h>
#include <stdio.h>
typedef int dev_t;
typedef char uuid_string_t[37];
struct mount { int index; };
typedef struct mount *mount_t;
struct vnode { mount_t mp; int refs; };
typedef struct vnode *vnode_t;
#define NULLVP NULL
#define LK_NOWAIT 1
#define EAUTH 80
static struct mount mounts[2] = {{0}, {1}};
static struct vnode nodes[2];
static vnode_t rootvnode = &nodes[0];
static int lookup_fail, busy_fail, identity_fail, published, calls, busy[2], same_dev, same_uuid;
static int vfs_context_kernel(void) { return 0; }
static int vnode_lookup(const char *p, int f, vnode_t *v, int c) {
    (void)f; (void)c; int i = strcmp(p, "/") != 0;
    if (lookup_fail == i + 1) return 1;
    *v = &nodes[i]; (*v)->refs++; return 0;
}
static mount_t vnode_mount(vnode_t v) { return v->mp; }
static int vfs_busy(mount_t m, int f) {
    (void)f; if (busy_fail == m->index + 1) return 1;
    busy[m->index]++; return 0;
}
static void vfs_unbusy(mount_t m) { assert(busy[m->index] == 1); busy[m->index]--; }
static void vnode_put(vnode_t v) { assert(v->refs == 1); v->refs--; }
static int pudding_owner_mount_identity(vnode_t v, mount_t m, dev_t *d, uuid_string_t u) {
    (void)v; assert(busy[0] && busy[1]);
    if (identity_fail == m->index + 1) return 0;
    *d = same_dev ? 10 : 10 + m->index;
    strcpy(u, same_uuid || !m->index ? "root" : "cache"); return 1;
}
static int native_owner_publish_boot_manifest(dev_t r, const char *ru, dev_t c, const char *cu) {
    assert(busy[0] && busy[1] && r != c && strcmp(ru, cu)); calls++; return published;
}
'''
    main = r'''
int main(void) {
    for (int scenario = 0; scenario < 14; scenario++) {
        nodes[0] = (struct vnode){&mounts[0],0}; nodes[1] = (struct vnode){&mounts[1],0};
        rootvnode = &nodes[0]; lookup_fail = busy_fail = identity_fail = calls = 0;
        busy[0] = busy[1] = same_dev = same_uuid = 0; published = 1;
        const char *path = "/private/preboot";
        switch (scenario) {
            case 1: published = 0; break;
            case 2: path = NULL; break;
            case 3: path = "/wrong"; break;
            case 4: lookup_fail = 1; break;
            case 5: lookup_fail = 2; break;
            case 6: busy_fail = 1; break;
            case 7: busy_fail = 2; break;
            case 8: identity_fail = 1; break;
            case 9: identity_fail = 2; break;
            case 10: nodes[1].mp = nodes[0].mp; break;
            case 11: same_dev = 1; break;
            case 12: same_uuid = 1; break;
            case 13: rootvnode = &nodes[1]; break;
        }
        int error = pudding_owner_publish_mounted_boot_manifest(path);
        assert(scenario == 0 ? error == 0 : error != 0);
        assert(calls == (scenario < 2));
        assert(!nodes[0].refs && !nodes[1].refs && !busy[0] && !busy[1]);
    }
}
'''
    with tempfile.TemporaryDirectory(prefix='pudding-mount-test-') as temp:
        src, exe = Path(temp) / 'test.c', Path(temp) / 'test'
        src.write_text(prefix + body + main)
        subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', str(src), '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    print('PASS actual mounted helper: errno success/failure, 14 scenarios, balanced mount/vnode cleanup')

def readiness_test():
    # Compile the actual installed predicate, with inert provider data. None of
    # these cases may call a crypto callback, including the fully ready case.
    prefix = r'''
#include <cassert>
#include <cstddef>
struct ccdigest_info {
    size_t output_size, state_size, block_size;
    void *initial_state;
    void (*compress)();
    void (*final)();
};
struct crypto_functions {
    ccdigest_info *ccsha256_di, *ccsha384_di;
    void (*ccdigest_init_fn)(); void (*ccdigest_update_fn)();
    void (*ccrsa_make_pub_fn)(); void (*ccrsa_verify_pkcs1v15_fn)();
};
using crypto_functions_t = crypto_functions *;
crypto_functions_t g_crypto_funcs;
struct SHA256_CTX { char ctx[112]; };
struct SHA384_CTX { char ctx[208]; };
size_t ccdigest_di_size(const ccdigest_info *d) {
    return d->state_size + d->block_size + 12;
}
void must_not_call() { assert(false); }
'''
    predicate = '\n'.join(line for line in READY.splitlines() if not line.startswith('#include'))
    main = r'''
int main() {
    assert(!pudding_owner_crypto_ready());
    crypto_functions f = {}; g_crypto_funcs = &f;
    assert(!pudding_owner_crypto_ready());
    int state = 1;
    ccdigest_info a = {32,32,64,&state,must_not_call,must_not_call};
    ccdigest_info b = {48,64,128,&state,must_not_call,must_not_call};
    f = {&a,&b,must_not_call,must_not_call,must_not_call,must_not_call};
    assert(pudding_owner_crypto_ready());
    auto good = f;
    f.ccsha256_di = nullptr; assert(!pudding_owner_crypto_ready()); f = good;
    f.ccsha384_di = nullptr; assert(!pudding_owner_crypto_ready()); f = good;
    f.ccdigest_init_fn = nullptr; assert(!pudding_owner_crypto_ready()); f = good;
    f.ccdigest_update_fn = nullptr; assert(!pudding_owner_crypto_ready()); f = good;
    f.ccrsa_make_pub_fn = nullptr; assert(!pudding_owner_crypto_ready()); f = good;
    f.ccrsa_verify_pkcs1v15_fn = nullptr; assert(!pudding_owner_crypto_ready()); f = good;
    for (auto d : {&a, &b}) {
        auto saved = *d;
        d->initial_state = nullptr; assert(!pudding_owner_crypto_ready()); *d = saved;
        d->compress = nullptr; assert(!pudding_owner_crypto_ready()); *d = saved;
        d->final = nullptr; assert(!pudding_owner_crypto_ready()); *d = saved;
        d->output_size++; assert(!pudding_owner_crypto_ready()); *d = saved;
        d->state_size++; assert(!pudding_owner_crypto_ready()); *d = saved;
        d->block_size++; assert(!pudding_owner_crypto_ready()); *d = saved;
    }
    assert(pudding_owner_crypto_ready());
}
'''
    with tempfile.TemporaryDirectory(prefix='pudding-readiness-test-') as temp:
        src, exe = Path(temp) / 'test.cpp', Path(temp) / 'test'
        src.write_text('#include <initializer_list>\n' + prefix + predicate + main)
        subprocess.run(['c++', '-std=c++11', '-Wall', '-Wextra', '-Werror', str(src), '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    print('PASS actual readiness predicate: absent provider, all missing callbacks, invalid descriptors, ready provider')

def install(xnu, check):
    source = ROOT / 'scripts/vendor/apfs'
    cpp = xnu / 'iokit/bsddev/IOKitBSDInit.cpp'
    targets = [(cpp, transform(cpp.read_text()))]
    for name in ['apfs_lib.h', 'apfs_lib.c', 'apfs_vfsops.c']:
        text = (source / name).read_text()
        targets.append((xnu / 'bsd/miscfs/apfs' / name, text))
        mirror = xnu.parent.parent / 'scripts/vendor/apfs' / name
        if mirror.exists():
            targets.append((mirror, text))
    # All preflights precede writes. Existing unrelated files are never touched.
    for path, _ in targets:
        if not path.is_file():
            raise ValueError('missing assembled source: ' + str(path))
    mismatch = []
    for path, text in targets:
        if path.read_text() != text:
            mismatch.append(str(path))
            if not check:
                path.write_text(text, newline='\n')
    if check and mismatch:
        raise ValueError('installation differs: ' + ', '.join(mismatch))
    print(('CHECK OK' if check else 'INSTALLED') + ': ' + str(len(targets)) + ' scoped sources')

def compile_focused(xnu, unit=None):
    obj = xnu.parent.parent / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837'
    paths = ['bsd/miscfs/apfs/apfs_lib.c', 'bsd/miscfs/apfs/apfs_vfsops.c',
             'iokit/bsddev/IOKitBSDInit.cpp']
    with tempfile.TemporaryDirectory(prefix='pudding-owner-compile-') as temp:
        for rel in paths:
            if unit and Path(rel).name != unit:
                continue
            src = xnu / rel
            recipes = list(obj.rglob(src.stem + ('.cpo.json' if src.suffix == '.cpp' else '.o.json')))
            if len(recipes) != 1:
                raise ValueError('expected one compile recipe for ' + rel)
            recipe = json.JSONDecoder().raw_decode(recipes[0].read_text())[0]
            args = recipe['arguments'][:]
            for flag in ['-o', '-MF', '-MJ']:
                if flag in args:
                    i = args.index(flag) + 1
                    args[i] = str(Path(temp) / (src.stem + { '-o': '.o', '-MF': '.d', '-MJ': '.json'}[flag]))
            args = [str(src) if a == recipe['file'] else a for a in args]
            subprocess.run(args, cwd=recipe['directory'], check=True)
            print('COMPILE PASS ' + rel)

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--xnu-work', type=Path, default=TREE / '.cache/xnu-work')
    p.add_argument('--check', action='store_true')
    p.add_argument('--self-test', action='store_true')
    p.add_argument('--compile', action='store_true')
    p.add_argument('--unit', choices=['apfs_lib.c', 'apfs_vfsops.c', 'IOKitBSDInit.cpp'])
    a = p.parse_args()
    if a.self_test:
        self_test()
        return
    install(a.xnu_work.resolve(), a.check)
    if a.compile:
        compile_focused(a.xnu_work.resolve(), a.unit)

if __name__ == '__main__':
    main()
