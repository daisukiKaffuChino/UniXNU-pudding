#!/usr/bin/env python3
"""Compile IOStorageFamily's block device classes into a kernel archive.

The kernel itself no longer ships iokit/storage; the classes live in the
IOStorageFamily kext. Our XNU keeps the storage sources in refer/IOStorageFamily,
so we rebuild the portable subset against the kernel ABI and link it in.
"""
import json
import subprocess
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ROOT / 'refer/IOStorageFamily'
OUT = ROOT / 'build/iostorage'
RECORD = ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json'

FILES = [
    'IOStorage.cpp',
    'IORequest.cpp',
    'IORequestsPool.cpp',
    'IOMedia.cpp',
    'IOBlockStorageDevice.cpp',
    'IOBlockStorageDriver.cpp',
    'IOMediaBSDClient.cpp',
    'IOFilterScheme.cpp',
    'IOPartitionScheme.cpp',
    'IOGUIDPartitionScheme.cpp',
    'IOApplePartitionScheme.cpp',
    'IOAppleLabelScheme.cpp',
    'IOFDiskPartitionScheme.cpp',
]


def compile_one(source: Path, record: dict) -> Path:
    destination = OUT / (source.stem + '.o')
    arguments = record['arguments']
    command = []
    index = 0
    while index < len(arguments):
        value = arguments[index]
        if value == record['file']:
            command.append(str(source))
        elif value == '-o':
            command.extend(['-o', str(destination)])
            index += 1
        elif value in ('-MF', '-MJ'):
            index += 1
        elif value not in ('-MD', '-MP') and not value.startswith('-Werror'):
            command.append(value)
        index += 1
    command += [
        '-I', str(ROOT / 'build/storage-abi/include'),
        '-I', str(ROOT / '.cache/xnu-work/osfmk'),
        '-I', str(OUT / 'stub'),
        '-I', str(SOURCES),
        '-Wno-everything',
    ]
    (OUT / (source.stem + '.command.json')).write_text(json.dumps(command, indent=2) + '\n')
    result = subprocess.run(command, cwd=record['directory'], capture_output=True, text=True)
    (OUT / (source.stem + '.log')).write_text(result.stdout + result.stderr)
    if result.returncode:
        tail = (result.stdout + result.stderr)[-3000:]
        raise SystemExit(f'{source.name}: compile failed\n{tail}')
    return destination


def main() -> None:
    if not RECORD.is_file():
        raise SystemExit(f'missing compile record: {RECORD}')
    OUT.mkdir(parents=True, exist_ok=True)
    stub = OUT / 'stub'
    stub.mkdir(parents=True, exist_ok=True)
    # DriverKit's IOUserBlockStorageDevice header is not part of the kernel source;
    # the kernel subset we compile never instantiates that class, it only has to parse
    # IOUserBlockStorageDevice_kext.h, so DeviceParams can stay opaque.
    (stub / 'IOUserBlockStorageDevice.h').write_text(
        '#ifndef _IOUSERBLOCKSTORAGEDEVICE_STUB_H\n'
        '#define _IOUSERBLOCKSTORAGEDEVICE_STUB_H\n'
        '/* DriverKit class: only its declaration is needed to parse the kext header. */\n'
        'struct DeviceParams { char opaque[64]; };\n'
        'struct IOUserBlockStorageDevice_Methods { };\n'
        'struct IOUserBlockStorageDevice_KernelMethods { };\n'
        '#endif\n')
    record = json.loads(RECORD.read_text().strip().rstrip(','))
    objects = []
    for name in FILES:
        source = SOURCES / name
        if not source.is_file():
            raise SystemExit(f'missing source: {source}')
        objects.append(compile_one(source, record))
    archive = OUT / 'libIOStorageFamily.a'
    archive.unlink(missing_ok=True)
    subprocess.run(['xcrun', 'ar', 'rcs', str(archive), *[str(path) for path in objects]], check=True)
    print(f'IOStorageFamily: {len(objects)} objects -> {archive.relative_to(ROOT)}')


if __name__ == '__main__':
    main()
