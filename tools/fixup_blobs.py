#!/usr/bin/env python3
"""Apply the LineageOS 23.2 binary fixups to the max1 blobs. Idempotent.

Usage: fixup_blobs.py [--patchelf PATH] [PROPRIETARY_DIR]
Default directory: vendor/letv/max1/proprietary of the tree this repository is checked out in.

Input: the blobs as used by the lineage-18.1 branch (see regen_patched_blobs.py for the patches
that branch already carries).
"""
import argparse
import os
import subprocess
import sys

TOP = os.path.abspath(os.path.join(os.path.dirname(os.path.realpath(__file__)), '../../../..'))

# path: {'replace': [(old, new)], 'remove': [lib], 'add': [lib]} on DT_NEEDED
NEEDED = {
    'vendor/lib/libmmcamera2_stats_algorithm.so': {'add': ['libshim_atomic.so']},
    'vendor/lib/mediadrm/libwvdrmengine.so': {
        'replace': [('libprotobuf-cpp-lite.so', 'libprotobuf-cpp-lite-v28.so')],
        'add': ['libcrypto_shim.so']},
    'vendor/lib64/libsettings.so': {
        'replace': [('libprotobuf-cpp-full.so', 'libprotobuf-cpp-full-v28.so')]},
    'vendor/bin/pm-service': {'add': ['libutils-v33.so']},
    'vendor/lib64/com.quicinc.cne.api@1.0.so': {
        'replace': [('libhidlbase.so', 'libhidlbase-v32.so')]},
    'vendor/lib64/libcrypto_keystore.so': {'add': ['libcrypto_shim.so']},
    'vendor/lib64/lib-imsvt.so': {'add': ['libshims_ims.so']},
    'vendor/lib64/libimsmedia_jni.so': {'add': ['lib-imsvtshim.so']},
    # platform-only libraries that a vendor process cannot load, linked but not used
    'vendor/lib64/libmm-abl.so': {
        'remove': ['libpowermanager.so'], 'add': ['libshims_postproc.so']},
    'vendor/lib64/libril-qc-qmi-1.so': {
        'remove': ['libmedia.so'],
        'add': ['libaudioclient_shim.msm8994.so', 'rild_socket.so']},
    # was TARGET_LD_SHIM_LIBS on 18.1
    'vendor/lib/hw/camera.msm8994.so': {'add': ['libshim_camera.so']},
}
for _d in ('lib',):
    for _l in ('libmputility', 'libmpstream', 'libmpkernel'):
        NEEDED[f'vendor/{_d}/{_l}.so'] = {'remove': ['libjnigraphics.so']}

# path: [(offset, old, new, reason)]
CODE = {
    'vendor/lib/libmmcamera2_sensor_modules.so': [
        (0x544C, 'fff7a6e8', '012000bf',
         'skip port_sensor_aec_est_frame_skip: it drops 2 preview frames per flash shot and the '
         'preview freezes')],
}


def needed(pe, path):
    return subprocess.run([pe, '--print-needed', path], capture_output=True, text=True,
                          check=True).stdout.split()


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('dir', nargs='?', default=f'{TOP}/vendor/letv/max1/proprietary')
    ap.add_argument('--patchelf',
                    default=f'{TOP}/prebuilts/extract-tools/linux-x86/bin/patchelf-0_18')
    a = ap.parse_args()
    if not os.path.isdir(a.dir):
        sys.exit(f'{a.dir}: not a directory')
    missing = 0

    # bionic owns the libstdc++ module name: rename the blob and its users (same length)
    for base, _, files in os.walk(a.dir):
        for f in files:
            p = os.path.join(base, f)
            if not f.endswith('.so') or os.path.islink(p):
                continue
            b = open(p, 'rb').read()
            if b'libstdc++.so\0' in b:
                open(p, 'wb').write(b.replace(b'libstdc++.so\0', b'libstdcxx.so\0'))
                print(f'{os.path.relpath(p, a.dir)}: libstdc++ -> libstdcxx')
    for d in ('lib', 'lib64'):
        old = f'{a.dir}/vendor/{d}/libstdc++.so'
        if os.path.exists(old):
            os.rename(old, f'{a.dir}/vendor/{d}/libstdcxx.so')

    for rel, fx in NEEDED.items():
        p = os.path.join(a.dir, rel)
        if not os.path.exists(p):
            print(f'MISSING {rel}')
            missing += 1
            continue
        for old, new in fx.get('replace', []):
            if old in needed(a.patchelf, p):
                subprocess.run([a.patchelf, '--replace-needed', old, new, p], check=True)
                print(f'{rel}: {old} -> {new}')
        for lib in fx.get('add', []):
            if lib not in needed(a.patchelf, p):
                subprocess.run([a.patchelf, '--add-needed', lib, p], check=True)
                print(f'{rel}: +{lib}')
        for lib in fx.get('remove', []):
            if lib in needed(a.patchelf, p):
                subprocess.run([a.patchelf, '--remove-needed', lib, p], check=True)
                print(f'{rel}: -{lib}')

    for rel, patches in CODE.items():
        p = os.path.join(a.dir, rel)
        if not os.path.exists(p):
            print(f'MISSING {rel}')
            missing += 1
            continue
        b = bytearray(open(p, 'rb').read())
        for off, old, new, _ in patches:
            old, new = bytes.fromhex(old), bytes.fromhex(new)
            cur = bytes(b[off:off + len(old)])
            if cur == new:
                continue
            if cur != old:
                sys.exit(f'{rel}: unexpected bytes {cur.hex()} at {off:#x}, wrong blob version')
            b[off:off + len(new)] = new
            open(p, 'wb').write(b)
            print(f'{rel}: patched at {off:#x}')
    print(f'done, {missing} file(s) missing')
    sys.exit(1 if missing else 0)


if __name__ == '__main__':
    main()
