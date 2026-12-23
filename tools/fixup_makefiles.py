#!/usr/bin/env python3
"""Fix the generated vendor/letv/max1 makefiles for LineageOS 23.2. Idempotent.
Run after every `extract-files.py --regenerate_makefiles`.

Usage: fixup_makefiles.py [TREE_ROOT]   (default: the tree this repository is checked out in)

 - drop the Android 6 IMS apps (they crash com.android.phone) and libCB (it breaks OpenCL and with it
   the camera daemon) from max1-vendor.mk
 - drop dependencies that fixup_blobs.py removed from the blobs
 - drop dependencies that soong cannot see (Android.mk modules, namespaces that are not imported) and
   disable check_elf_files for these prebuilts
"""
import os
import re
import sys

TOP = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else
                      os.path.join(os.path.dirname(os.path.realpath(__file__)), '../../../..'))
V = f'{TOP}/vendor/letv/max1'
PACKAGES = ('ims', 'imssettings', 'rcsimssettings', 'libCB')
DROP = {
    'libril-qc-qmi-1': ['libmedia'],
    'libmm-abl': ['libpowermanager'],
    'libOpenCL': ['libCB'],
    'libmputility': ['libjnigraphics'],
    'libmpstream': ['libjnigraphics'],
    'libmpkernel': ['libjnigraphics'],
}
# built by Android.mk in device/letv/max1/gps, or in a namespace that is not imported
UNREACHABLE = {'libloc_eng', 'libcld80211', 'libgps.utils', 'libloc_core'}
SKIP = {'out', '.repo', '.git'}


def write(path, old, new):
    print(os.path.relpath(path, TOP), 'edited' if new != old else 'already clean')
    if new != old:
        open(path, 'w').write(new)


def known_modules():
    names = set()
    for base, dirs, files in os.walk(TOP):
        dirs[:] = [d for d in dirs if d not in SKIP and
                   not (base == TOP and d.startswith('.'))]
        if 'Android.bp' in files:
            s = open(os.path.join(base, 'Android.bp'), errors='replace').read()
            names.update(re.findall(r'^\s*name:\s*"([^"]+)"', s, re.M))
    return names


def main():
    mk = f'{V}/max1-vendor.mk'
    s = open(mk).read()
    write(mk, s, re.sub(r'^    (?:%s) \\\n' % '|'.join(PACKAGES), '', s, flags=re.M))

    bp = f'{V}/Android.bp'
    s = open(bp).read()
    known = known_modules()
    blocks = re.split(r'(?m)^(?=[a-z_]+ \{)', s)
    for i, b in enumerate(blocks):
        m = re.search(r'name: "([^"]+)"', b)
        if not m:
            continue
        name = m.group(1)
        for lib in DROP.get(name, []):
            b = re.sub(r'^\s*"%s",\n' % re.escape(lib), '', b, flags=re.M)
        deps = re.findall(r'"([^"]+)",',
                          ''.join(re.findall(r'shared_libs: \[([^\]]*)\]', b, re.S)))
        bad = {d for d in deps if d not in known or d in UNREACHABLE}
        for d in bad:
            b = re.sub(r'\s*"%s",' % re.escape(d), '', b)
        if bad:
            print(f'{name}: dropped {sorted(bad)}')
            if 'check_elf_files' not in b:
                b = re.sub(r'\n\}\s*$', '\n    check_elf_files: false,\n}\n\n', b)
        blocks[i] = b
    write(bp, s, ''.join(blocks))


if __name__ == '__main__':
    main()
