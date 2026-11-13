#!/usr/bin/env python3
"""Host-only deterministic generation/installer checks; also effective under python -O."""
import argparse
import importlib.util
from pathlib import Path
import tempfile

HERE = Path(__file__).resolve().parent

def load(name):
    spec = importlib.util.spec_from_file_location(name, HERE / (name + '.py'))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

def require(ok, message):
    if not ok:
        raise RuntimeError(message)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input', type=Path, required=True)
    parser.add_argument('--report', type=Path, required=True)
    args = parser.parse_args()
    gen, install = load('gen-pudding-verified-root'), load('patch-pudding-ufs')
    text = gen.generate(args.input, args.report)
    require(text == gen.generate(args.input, args.report), 'nondeterministic header')
    require(text == (HERE / 'pudding_verified_root_data.h').read_text(), 'stale header')
    require(len(text) < 12000, 'unexpected embedded data growth')
    with tempfile.TemporaryDirectory(prefix='pudding-vr-test-') as temporary:
        root = Path(temporary)
        bad_report = root / 'report.json'
        bad_report.write_bytes(args.report.read_bytes() + b' ')
        try:
            gen.generate(args.input, bad_report)
        except ValueError:
            pass
        else:
            raise RuntimeError('unreviewed report accepted')
        (root / 'bsd/dev').mkdir(parents=True)
        (root / 'bsd/conf').mkdir()
        (root / 'bsd/conf/files').write_text('bsd/dev/memdev.c\t\t\tstandard\n')
        install.install_sources(root)
        install.install_conf_files(root)
        paths = list((root / 'bsd').rglob('*'))
        before = {p: (p.read_bytes(), p.stat().st_mtime_ns) for p in paths if p.is_file()}
        install.install_sources(root)
        install.install_conf_files(root)
        require(all((p.read_bytes(), p.stat().st_mtime_ns) == state for p, state in before.items()), 'installer rewrites unchanged files')
        conf = (root / 'bsd/conf/files').read_text()
        require(all(conf.count(source) == 1 for source in install.COMPILE_SOURCES), 'duplicate/missing registration')
    print('PASS deterministic compact header, pinned report rejection, unchanged originals, installer byte/mtime idempotence')

if __name__ == '__main__':
    main()
