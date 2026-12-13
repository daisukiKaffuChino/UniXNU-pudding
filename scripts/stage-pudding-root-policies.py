#!/usr/bin/env python3
"""Stage pudding's signed root policies into build/verified-root-<build> before storage steps run.

Usage (archive step in board.toml):
    stage-pudding-root-policies.py scripts/policies/ios-27.0.1-24A446
"""
import json
import os
import shutil
import sys
from pathlib import Path

if len(sys.argv) != 2:
    sys.exit(__doc__)

build = os.environ.get('UNIXNU_IPSW_BUILD')
if not build:
    sys.exit('UNIXNU_IPSW_BUILD is not set; run through unixnu build kernel')

source = Path(sys.argv[1]).resolve()
target = Path.cwd() / f'build/verified-root-{build}'

for name, prefix in (('OS', 'UNIXNU_ROOT_OS'), ('SystemOS', 'UNIXNU_ROOT_SYSTEMOS')):
    verification = json.loads((source / name / 'verification.json').read_text(encoding='utf-8'))
    expected_sha = os.environ.get(prefix + '_SHA256', '')
    expected_uuid = os.environ.get(prefix + '_UUID', '').upper()
    if verification['image_sha256'] != expected_sha or verification['volume_uuid'].upper() != expected_uuid:
        sys.exit(f'{source / name} does not match profile {name} image ({expected_sha} / {expected_uuid})')

if target.exists():
    shutil.rmtree(target)

for name in ('OS', 'SystemOS'):
    (target / name).mkdir(parents=True)
    for filename in ('manifest.header.bin', 'trusted-key.bin', 'verification.json'):
        shutil.copyfile(source / name / filename, target / name / filename)

print(f'staged {source.name} into {target.relative_to(Path.cwd())}')
