"""Run under host WSL Python; syntax only, no generated output writes."""
import json, pathlib, subprocess, sys
here = pathlib.Path(__file__).resolve().parent
root = pathlib.Path('/mnt/c/Users/Konoh/Documents/unixnu-research/UniXNU/out/pudding/ipados-17.7.11-21H461/pudding/tree')
recipe = root/'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/bsd/DEVELOPMENT/vfs_conf.o.json'
base = json.JSONDecoder().raw_decode(recipe.read_text())[0]
a=[]
skip=False
for arg in base['arguments']:
    if skip:
        skip=False
        continue
    if arg in ('-o','-MF','-MT','-MQ','-MJ','-serialize-diagnostics'):
        skip=True
        continue
    if arg in ('-c','-MD','-MMD','-MP'):
        continue
    if arg == base['file']:
        arg = str(here/'tzramfs.c')
    a.append(arg)
a += ['-fsyntax-only','-Werror=implicit-function-declaration','-Werror=incompatible-pointer-types']
assert '-o' not in a and '-c' not in a
(here/'compile-command.json').write_text(json.dumps({'arguments':a,'directory':base['directory']}, indent=2))
r=subprocess.run(a,cwd=base['directory'],capture_output=True,text=True)
(here/'compile.stdout.txt').write_text(r.stdout)
(here/'compile.stderr.txt').write_text(r.stderr)
print(r.stdout)
print(chr(10).join(x for x in r.stderr.splitlines() if 'error:' in x or 'generated.' in x))
print('syntax-only exit:',r.returncode)
sys.exit(r.returncode)
