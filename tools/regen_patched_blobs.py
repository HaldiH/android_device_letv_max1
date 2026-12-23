#!/usr/bin/env python3
"""Rebuild every binary-patched max1 vendor blob from the stock EUI 5.8 system.

Usage: regen_patched_blobs.py --stock <EUI 5.8 system dir> [--check | --write]
Run before fixup_blobs.py (--check reports DIFF on blobs that already have the 23.2 fixups).
  --check (default): patch into a temp dir and compare with vendor/letv/max1
  --write: also copy the results into vendor/letv/max1/proprietary

Patches (why: see docs/PORTING.md and the libshims/ sources):
  camera.msm8994.so      .dynstr HMI -> HMX (libshim_camera exports the wrapper HMI)
                         DT_NEEDED libcamera_client.so -> libcamera_clien6.so (A6 CameraMetadata)
  gatekeeper.msm8994.so  TA name kmota -> kmotX (load fails -> falls back to the keymaster TA,
                         whose HAT key the FPC TA verifies)  [lib and lib64]
  libmmcamera2_stats_modules.so  free -> qfre (libshim3a quarantine), libcutils.so -> libshim3a.so
"""
import filecmp
import os
import subprocess
import sys
import tempfile

TOP = os.path.abspath(os.path.join(os.path.dirname(os.path.realpath(__file__)), '../../../..'))
VENDOR = f'{TOP}/vendor/letv/max1/proprietary/vendor'
if '--stock' not in sys.argv[:-1]:
    sys.exit(__doc__)
STOCK = sys.argv[sys.argv.index('--stock') + 1]
STATS_PATCHER = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'patch_stats_modules.py')

# (stock path under system/, path under proprietary/vendor/, [(old, new), ...])
# each old string must occur exactly once
SIMPLE = [
    ('lib/hw/camera.msm8994.so', 'lib/hw/camera.msm8994.so', [(b'\0HMI\0', b'\0HMX\0'),
                                  (b'\0libcamera_client.so\0', b'\0libcamera_clien6.so\0')]),
    ('vendor/lib/hw/gatekeeper.msm8994.so', 'lib/hw/gatekeeper.msm8994.so', [(b'kmota\0', b'kmotX\0')]),
    ('vendor/lib64/hw/gatekeeper.msm8994.so', 'lib64/hw/gatekeeper.msm8994.so', [(b'kmota\0', b'kmotX\0')]),
]


def patch_simple(src, dst, reps):
    d = bytearray(open(src, 'rb').read())
    for old, new in reps:
        assert len(old) == len(new), (old, new)
        n = d.count(old)
        if n != 1:
            raise SystemExit(f'{src}: {old!r} found {n} times (expected 1)')
        i = d.index(old)
        d[i:i + len(old)] = new
    open(dst, 'wb').write(d)


def main():
    write = '--write' in sys.argv
    ok = True
    with tempfile.TemporaryDirectory() as tmp:
        jobs = [(src, rel, lambda s, t, r=reps: patch_simple(s, t, r)) for src, rel, reps in SIMPLE]
        jobs.append(('vendor/lib/libmmcamera2_stats_modules.so', 'lib/libmmcamera2_stats_modules.so',
                     lambda s, t: subprocess.run([sys.executable, STATS_PATCHER, s, t],
                                                 check=True, stdout=subprocess.DEVNULL)))
        for src, rel, fn in jobs:
            out = os.path.join(tmp, rel.replace('/', '_'))
            fn(os.path.join(STOCK, src), out)
            tgt = os.path.join(VENDOR, rel)
            same = os.path.exists(tgt) and filecmp.cmp(out, tgt, shallow=False)
            print(f'{"OK  " if same else "DIFF"} {rel}')
            ok &= same
            if write and not same:
                with open(out, 'rb') as f, open(tgt, 'wb') as g:
                    g.write(f.read())
                print(f'     written to {tgt}')
    sys.exit(0 if ok or write else 1)


if __name__ == '__main__':
    main()
