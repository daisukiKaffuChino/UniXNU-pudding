#!/usr/bin/env python3
# Host-only regression suite; active tree is read ONLY.
import contextlib, hashlib, importlib.util, io, json, sys, tempfile
from pathlib import Path
sys.dont_write_bytecode = True
BASE = Path(__file__).resolve().parents[3]
SCRIPT = BASE / 'UniXNU-pudding/scripts/patch-pudding-tzramfs.py'
spec = importlib.util.spec_from_file_location('installer', SCRIPT)
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
ACTIVE = m.DEFAULT_XNU_WORK
rels = ['bsd/vfs/vfs_conf.c', 'bsd/conf/files']
snap = {r: (ACTIVE / r).read_bytes() for r in rels}
source = m.SOURCE.read_bytes()
results = []

def run_case(name, mutate=None, expected=0):
    with tempfile.TemporaryDirectory(prefix='tzramfs-registration-') as d:
        tree = Path(d) / 'tree'
        for rel, data in snap.items():
            p = tree / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)
        candidate = Path(d) / 'tzramfs.c'
        candidate.write_bytes(source)
        m.SOURCE = candidate
        if mutate:
            mutate(tree, candidate)
        before = {str(p.relative_to(tree)): p.read_bytes() for p in tree.rglob('*') if p.is_file()}
        log = io.StringIO()
        with contextlib.redirect_stdout(log), contextlib.redirect_stderr(log):
            check = m.main(['--xnu-work', str(tree)])
            after_check = {str(p.relative_to(tree)): p.read_bytes() for p in tree.rglob('*') if p.is_file()}
            assert before == after_check, 'default check modified input'
            assert check == expected, (name, check, log.getvalue())
            written = m.main(['--xnu-work', str(tree), '--write'])
            assert written == expected, log.getvalue()
            after = {str(p.relative_to(tree)): p.read_bytes() for p in tree.rglob('*') if p.is_file()}
            if expected:
                assert before == after, 'refusal changed input'
            else:
                plan = m.validate_and_plan(tree)
                assert all(old == new for _, old, new in plan), 'not idempotent'
                assert m.main(['--xnu-work', str(tree), '--write']) == 0
                assert after == {str(p.relative_to(tree)): p.read_bytes() for p in tree.rglob('*') if p.is_file()}
                assert (tree / 'bsd/miscfs/tzramfs/tzramfs.c').read_bytes() == source
        results.append({'name': name, 'status': 'PASS', 'log': log.getvalue()})

def edit(tree, rel, func):
    p = tree / rel
    p.write_bytes(func(p.read_bytes().decode('utf-8')).encode('utf-8'))

def installed(tree, _):
    for rel, func in zip(rels, [m.transform_vfs, m.transform_files]):
        edit(tree, rel, func)
    p = tree / 'bsd/miscfs/tzramfs/tzramfs.c'
    p.parent.mkdir(parents=True)
    p.write_bytes(source)

run_case('fresh-default-check-write-idempotence')
run_case('exact-installed-noop', installed)
run_case('unrelated-edits', lambda t,c: edit(t, rels[0], lambda s: s+'\n/* unrelated preserved */\n'))
run_case('source-drift', lambda t,c: c.write_bytes(source+b' '), 2)
run_case('missing-anchor', lambda t,c: edit(t, rels[1], lambda s: s.replace('routefs_ops.c','missing.c')), 2)
run_case('type-collision', lambda t,c: edit(t, rels[0], lambda s: s+'\nenum { OTHER = 0x70747a72 };\n'), 2)
run_case('partial-extern', lambda t,c: edit(t, rels[0], lambda s: s+m.EXTERN), 2)
run_case('partial-across-files', lambda t,c: edit(t, rels[0], m.transform_vfs), 2)
for token in [m.EXTERN, m.TYPE, m.ENTRY, m.OPV_EXTERN, m.OPV_REF]:
    def damaged(t,c, token=token):
        installed(t,c)
        edit(t, rels[0], lambda s: s.replace(token,'',1))
    run_case('missing-block-'+str(len(results)), damaged, 2)
    def duplicate(t,c, token=token):
        installed(t,c)
        edit(t, rels[0], lambda s: s+token)
    run_case('duplicate-block-'+str(len(results)), duplicate, 2)
for mode in ['flags','compile-duplicate','source-missing']:
    def corrupt(t,c, mode=mode):
        installed(t,c)
        if mode == 'flags':
            edit(t, rels[0], lambda s: s.replace(m.ENTRY, m.ENTRY.replace('MNT_LOCAL','MNT_RDONLY')))
        elif mode == 'compile-duplicate':
            edit(t, rels[1], lambda s: s+m.FILE_LINE)
        else:
            (t / 'bsd/miscfs/tzramfs/tzramfs.c').unlink()
    run_case(mode, corrupt, 2)
assert all((ACTIVE / r).read_bytes() == b for r,b in snap.items())
report = {'python': sys.version, 'installer_sha256': hashlib.sha256(SCRIPT.read_bytes()).hexdigest(),
          'candidate_sha256': hashlib.sha256(source).hexdigest(),
          'active_inputs_sha256': {r: hashlib.sha256(b).hexdigest() for r,b in snap.items()},
          'active_inputs_unchanged': True, 'results': results,
          'limitations': 'No build, device operations or activation. Multi-file writes are not crash atomic; exclusive tree ownership required.'}
Path(__file__).with_name('results.json').write_text(json.dumps(report, indent=2), encoding='utf-8')
print(str(len(results))+' cases PASS; active inputs unchanged')
