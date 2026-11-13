#!/usr/bin/env python3
"""Build the ShengUfs (NativeUfs) block driver without signed-volume verification.

The stock component build hard-codes -DNATIVE_VERIFIED_BLOCK=1 and expects the
VerifiedRoot kit to provide vr_open()/vr_verify_block()/verified_root_policy*.
This board has no owner-signed policy, so the driver is compiled without that
path: reads are served straight from the UFS transport.
"""

import json
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / 'build' / 'sheng-ufs'
SRC = ROOT / 'scripts' / 'vendor' / 'ShengUfs' / 'NativeUfs.cpp'

RECORD = (ROOT / 'build' / 'xnu' / 'ios-obj' / 'DEVELOPMENT_ARM64_BCM2837' /
          'iokit' / 'DEVELOPMENT' / 'IOPlatformExpert.cpo.json')


def main() -> int:
    if not SRC.exists():
        print(f'missing {SRC}', file=sys.stderr)
        return 2
    record, _ = json.JSONDecoder().raw_decode(RECORD.read_text())
    args = list(record['arguments'])
    text = SRC.read_text()
    OUT.mkdir(parents=True, exist_ok=True)
    if 'pudding: unverified diagnostics' not in text:
        anchor = 'volatile uint32_t native_ufs_status = 0;'
        if anchor not in text:
            print('cannot find diagnostics anchor', file=sys.stderr)
            return 2
        patch = (anchor + '\n'
                 '/* pudding: unverified diagnostics (the stock block lives under NATIVE_VERIFIED_BLOCK) */\n'
                 'volatile uint64_t native_ufs_verified_blocks = 0;\n'
                 'volatile uint64_t native_ufs_verify_ticks = 0, native_ufs_read_ticks = 0;\n'
                 'volatile uint32_t native_ufs_integrity_failures = 0;\n'
                 'static inline uint64_t timerTicks (void) { return 0; }')
        text = text.replace(anchor, patch, 1)
    if 'pudding: progress marks' not in text:
        text = text.replace(
            '#include <IOKit/IOLib.h>',
            '#include <IOKit/IOLib.h>\n'
            'extern "C" void pudding_fbcon_mark (const char *s);  /* pudding: progress marks */',
            1)
        marks = [
            ('IOService *NativeUfs::probe (IOService *provider, SInt32 *score)',
             'pudding_fbcon_mark ("[UFS] probe\\n");'),
            ('bool NativeUfs::start (IOService *provider)',
             'pudding_fbcon_mark ("[UFS] start\\n");'),
            ('bool NativeUfsBlock::start (IOService *provider)',
             'pudding_fbcon_mark ("[UFS] block start\\n");'),
            ('bool NativeUfs::startRoot (IOService *provider)',
             'pudding_fbcon_mark ("[UFS] root start\\n");'),
        ]
        for signature, call in marks:
            at = text.find(signature)
            if at < 0:
                print(f'warning: signature not found: {signature}', file=sys.stderr)
                continue
            brace = text.find('{', at)
            if brace < 0:
                continue
            text = text[:brace + 1] + '\n  ' + call + text[brace + 1:]
    source = OUT / 'NativeUfs.cpp'
    source.write_text(text)
    command = [args[0]]
    index = 1
    while index < len(args):
        value = args[index]
        if value == record['file']:
            command.append(str(source))
        elif value == '-o':
            command.extend(['-o', str(OUT / 'NativeUfs.o')])
            index += 1
        elif value == '-Xclang':
            index += 1
        elif value.split('/')[-1] in ('-MD', '-MP', '-MF', '-MJ'):
            if value in ('-MF', '-MJ'):
                index += 1
        elif not value.startswith('-W'):
            command.append(value)
        index += 1
    command += [
        '-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-unused-variable',
        '-Wno-sign-compare', '-Wno-c99-designator', '-Wno-unnecessary-virtual-specifier',
        '-Wno-deprecated-enum-enum-conversion', '-mgeneral-regs-only',
        '-DNATIVE_VERIFIED_BLOCK=0',
        '-I', str(ROOT / 'build' / 'storage-abi' / 'include'),
        '-I', str(SRC.parent),
        '-I', str(ROOT / '.cache' / 'xnu-work' / 'osfmk'),
    ]
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / 'compile-command.json').write_text(json.dumps(command, indent=2) + '\n')
    result = subprocess.run(command, cwd=record.get('directory', '.'), capture_output=True, text=True)
    (OUT / 'compile.log').write_text(result.stdout + result.stderr)
    if result.returncode:
        sys.stdout.write((result.stdout + result.stderr)[-4000:])
        return result.returncode
    stub = OUT / 'pudding-ufs-stub.c'
    stub.write_text('/* symbols the stock verified-root build would provide */\n'
                    'void boot_progress_poll(void) { }\n')
    subprocess.run([command[0], '-x', 'c', str(stub), '-o', str(OUT / 'pudding-ufs-stub.o'),
                    '--target=arm64-apple-ios17.0', '-O2', '-c'], check=True)
    library = OUT / 'libShengUfs.a'
    if library.exists():
        library.unlink()
    subprocess.run(['xcrun', 'ar', 'rcs', str(library),
                    str(OUT / 'NativeUfs.o'), str(OUT / 'pudding-ufs-stub.o')], check=True)
    print(f'pudding-ufs: libShengUfs.a ({library.stat().st_size} bytes)')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
