#!/usr/bin/env python3
"""max1: patch EUI libmmcamera2_stats_modules.so for the q3a msg use-after-free.

 - import "free" (UND, free@LIBC) -> "qfre", made unversioned (versym 1)
 - DT_NEEDED libcutils.so -> libshim3a.so (the shim depends on libcutils)
Usage: patch_stats_modules.py <in.so> <out.so>
"""
import struct
import sys

src, dst = sys.argv[1], sys.argv[2]
d = bytearray(open(src, 'rb').read())

e_shoff, = struct.unpack_from('<I', d, 0x20)
e_shentsize, e_shnum, e_shstrndx = struct.unpack_from('<HHH', d, 0x2e)
secs = []
for i in range(e_shnum):
    secs.append(struct.unpack_from('<IIIIIIIIII', d, e_shoff + i * e_shentsize))
shstr = secs[e_shstrndx][4]
def name(s):
    o = shstr + s[0]
    return d[o:d.index(b'\0', o)].decode()
S = {name(s): s for s in secs}
dynsym, dynstr, versym = S['.dynsym'], S['.dynstr'], S['.gnu.version']
stroff = dynstr[4]

def cstr(off):
    return bytes(d[stroff + off:d.index(b'\0', stroff + off)])

nsym = dynsym[5] // 16
idx = [i for i in range(nsym)
       if cstr(struct.unpack_from('<I', d, dynsym[4] + i * 16)[0]) == b'free'
       and struct.unpack_from('<H', d, dynsym[4] + i * 16 + 14)[0] == 0]
assert len(idx) == 1, idx
i = idx[0]
st_name = struct.unpack_from('<I', d, dynsym[4] + i * 16)[0]
users = [j for j in range(nsym) if struct.unpack_from('<I', d, dynsym[4] + j * 16)[0] == st_name]
assert users == [i], users
d[stroff + st_name:stroff + st_name + 4] = b'qfre'
struct.pack_into('<H', d, versym[4] + 2 * i, 1)

old, new = b'\0libcutils.so\0', b'\0libshim3a.so\0'
assert len(old) == len(new) and d.count(old) == 1
o = d.index(old)
d[o:o + len(old)] = new

open(dst, 'wb').write(d)
print('patched sym %d (free -> qfre), DT_NEEDED libcutils.so -> libshim3a.so' % i)
