#!/usr/bin/env python3
"""Create a fresh, unencrypted, disposable sparse APFS seed for Pudding RAM Data."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import uuid


PACKAGE_SHA256 = 'b34a05c92dfd87da9fdf8224512319e44bfdc02eaed2acfd6963cd3d2b33b0f6'
TOOL_SHA256 = {
    'mkapfs': '931216970f27b68342d61719c88b301ee9a731b577da014f7dba26e5c0b2c23f',
    'apfsck': '4b3c8ee1d031973d3092738433ec1f52c37af0d8e160e709de91b82b7669e73f',
    'apfs-label': 'ba846c58d64bdadcf723c53f7aeefaa78878e96a564e09233051f5a92c4ad080',
}
DATA_VOLUME_UUID = uuid.UUID('18AB5557-DC2D-469B-8758-855E60F5B0DF')
DATA_LABEL = 'PuddingEphemeralData'
PAGE_SIZE = 4096
GIB = 1024 ** 3


def sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def default_unixnu_root():
    device_root = Path(__file__).resolve().parents[1]
    candidates = (device_root.parent / 'UniXNU', device_root.parent / 'unixnu-research/UniXNU')
    return next((path for path in candidates if (path / 'drivers/DarwinBoot/Test/packed_ramdisk.py').is_file()), candidates[0])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--package', type=Path, required=True, help='pinned Arch apfsprogs package')
    parser.add_argument('--tools', type=Path, required=True, help='directory containing mkapfs, apfsck, and apfs-label')
    parser.add_argument('--output', type=Path, required=True, help='new DBRDISK1 output; existing files are refused')
    parser.add_argument('--unixnu-root', type=Path, default=default_unixnu_root())
    parser.add_argument('--gib', type=int, default=3, help='logical APFS capacity, 3..1024 GiB')
    args = parser.parse_args()

    package = args.package.resolve(strict=True)
    tools = args.tools.resolve(strict=True)
    output = args.output.resolve()
    report_path = output.with_suffix('.json')
    if os.name == 'nt':
        raise SystemExit('Run this ELF-tool workflow under Linux or WSL')
    if not 3 <= args.gib <= 1024:
        raise SystemExit('--gib must be between 3 and 1024')
    if output.exists() or report_path.exists():
        raise SystemExit('Refuse to overwrite an existing seed or report')
    if sha256(package) != PACKAGE_SHA256:
        raise SystemExit('apfsprogs package differs from the pinned Arch package hash')

    mkapfs = tools / 'mkapfs'
    apfsck = tools / 'apfsck'
    apfs_label = tools / 'apfs-label'
    if not all(path.is_file() for path in (mkapfs, apfsck, apfs_label)):
        raise SystemExit('The tools directory must contain mkapfs, apfsck, and apfs-label')
    for path in (mkapfs, apfsck, apfs_label):
        if sha256(path) != TOOL_SHA256[path.name]:
            raise SystemExit(f'{path.name} differs from the binary in the pinned apfsprogs package')

    unixnu_root = args.unixnu_root.resolve(strict=True)
    test_tools = unixnu_root / 'drivers/DarwinBoot/Test'
    if not test_tools.is_dir():
        raise SystemExit(f'Packed seed validator not found: {test_tools}')
    sys.path.insert(0, str(test_tools))
    import packed_ramdisk

    logical_bytes = args.gib * GIB
    container_uuid = uuid.uuid4()
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='pudding-ram-data-', dir='/tmp') as temporary:
        raw = Path(temporary) / 'data.apfs'
        with raw.open('xb') as stream:
            stream.truncate(logical_bytes)
        subprocess.run([str(mkapfs), '-L', DATA_LABEL, '-U', str(container_uuid), '-u', str(DATA_VOLUME_UUID), str(raw)], check=True)
        subprocess.run([str(apfsck), str(raw)], check=True, capture_output=True, text=True)
        labels = subprocess.run([str(apfs_label), str(raw)], check=True, capture_output=True, text=True).stdout.splitlines()
        if labels != [f'0\t{DATA_LABEL}']:
            raise SystemExit(f'Unexpected APFS volume listing: {labels!r}')

        with raw.open('rb') as stream:
            header = stream.read(64)
        if header[32:36] != b'NXSB':
            raise SystemExit('APFS container superblock is missing')
        block_size = int.from_bytes(header[36:40], 'little')
        block_count = int.from_bytes(header[40:48], 'little')
        if block_size != PAGE_SIZE or block_count * block_size != logical_bytes:
            raise SystemExit('APFS container capacity differs from the requested seed size')

        packed_report = packed_ramdisk.pack(raw, output)
        encoded = output.read_bytes()
        parsed_bytes, extents = packed_ramdisk.regions(encoded)
        extent_data = b''.join(data for _, data in extents)
        if parsed_bytes != logical_bytes or b'APSB' not in extent_data:
            raise SystemExit('Packed seed does not contain the formatted APFS volume')
        if DATA_VOLUME_UUID.bytes not in extent_data or container_uuid.bytes not in extent_data:
            raise SystemExit('Packed seed UUIDs do not match the requested APFS identities')

    report = {
        'artifact': output.name,
        'format': 'DBRDISK1',
        'logical_bytes': logical_bytes,
        'logical_gib': args.gib,
        'packed_bytes': packed_report['encoded_bytes'],
        'extent_count': len(extents),
        'volume_label': DATA_LABEL,
        'volume_uuid': str(DATA_VOLUME_UUID).upper(),
        'container_uuid': str(container_uuid).upper(),
        'apfs_block_size_bytes': block_size,
        'apfs_block_count': block_count,
        'apfsck_passed': True,
        'apfs_volume_listing': labels,
        'package_sha256': sha256(package),
        'packed_sha256': packed_report['encoded_sha256'],
        'seed_identity_sha256': packed_report['sha256'],
        'classification': 'Fresh empty, unencrypted, disposable APFS volume; not a device capture and contains no owner data or keybag.',
        'ephemeral': True,
        'persistent_store': False,
        'hardware_tested': False,
        'production_qualified': False,
    }
    with report_path.open('x', encoding='utf-8', newline='\n') as stream:
        json.dump(report, stream, indent=2)
        stream.write('\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
