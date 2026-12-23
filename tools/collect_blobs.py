#!/usr/bin/env python3
"""Collect the max1 proprietary blobs from their three sources into vendor/letv/max1/proprietary.

Usage: collect_blobs.py --eui DIR --op18 DIR --op23 DIR [--out DIR]

  --eui   /system of LeEco EUI 5.8 for the X900+ (holds etc/, lib/, vendor/, ...)
  --op18  oneplus2/proprietary of mukul2259/proprietary_vendor_oneplus, branch lineage-18.1
  --op23  the same directory, branch lineage-23.2
  --out   default: vendor/letv/max1/proprietary of the tree this repository is checked out in

The sections of proprietary-files.txt select the source. Next steps: see "Proprietary blobs" in
README.md. Existing files are overwritten.
"""
import argparse
import os
import shutil
import sys

HERE = os.path.dirname(os.path.realpath(__file__))
TOP = os.path.abspath(os.path.join(HERE, '../../../..'))


def order(header):
    """Sources to try for a section, best first."""
    if 'LeEco EUI' in header:
        return ('eui',)
    if 'OxygenOS' in header:
        return ('op18', 'op23')
    if 'lineage-23.2 additions' in header:
        return ('op23', 'op18')
    return ('op18', 'op23', 'eui')


def places(dst, src):
    """Where a file can be in a source: EUI keeps most vendor files outside of vendor/."""
    yield from (dst, src)
    if dst.startswith('vendor/firmware/'):
        yield dst.replace('vendor/', 'etc/', 1)
    if dst.startswith('vendor/'):
        yield dst[len('vendor/'):]
    if dst.endswith('/sensor_def_qcomdev.conf'):
        yield 'etc/sensors/sensor_def_letvdev.conf'  # renamed for the Qualcomm sensor daemon


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    for s in ('eui', 'op18', 'op23'):
        ap.add_argument(f'--{s}', required=True)
    ap.add_argument('--out', default=f'{TOP}/vendor/letv/max1/proprietary')
    a = ap.parse_args()
    roots = {'eui': a.eui, 'op18': a.op18, 'op23': a.op23}
    for name, d in roots.items():
        if not os.path.isdir(d):
            sys.exit(f'--{name} {d}: not a directory')

    sources, count, missing = (), {}, []
    for line in open(os.path.join(HERE, '../proprietary-files.txt')):
        line = line.strip()
        if line.startswith('# ====='):
            sources = order(line)
        if not line or line.startswith('#'):
            continue
        spec = line.lstrip('-').split('|')[0].split(';')[0]
        src, _, dst = spec.partition(':')
        dst = dst or src
        for name in sources:
            found = next((f'{roots[name]}/{p}' for p in places(dst, src)
                          if os.path.isfile(f'{roots[name]}/{p}')), None)
            if found:
                break
        else:
            missing.append(f'{dst} (looked in {", ".join(sources)})')
            continue
        out = f'{a.out}/{dst}'
        os.makedirs(os.path.dirname(out), exist_ok=True)
        shutil.copyfile(found, out)
        shutil.copymode(found, out)
        count[name] = count.get(name, 0) + 1
    print('copied:', ', '.join(f'{n} from {s}' for s, n in sorted(count.items())))
    for m in missing:
        print('MISSING', m)
    sys.exit(1 if missing else 0)


if __name__ == '__main__':
    main()
