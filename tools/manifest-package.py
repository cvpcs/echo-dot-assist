"""The package of every APK in an unpacked Fire OS system image: the manifest root element's `package` attribute, read
out of the Android binary XML.  PC-side tooling for a model's device.conf (which directory is which package, so
ALEXA_PACKAGES / SETUP_PACKAGES / STOCK_APPS_OUT name what the image really holds):

    python3 tools/manifest-package.py firmware/<codename>/rootfs/system

Each line: <app|priv-app>/<Directory> <package>.  A library APK with no package attribute prints `-`.
"""
import os
import struct
import sys
import zipfile


def pool(data, off):
    """The string pool that follows a RES_XML_TYPE header: (strings, base offset)."""
    typ, hs, size, cnt, styles, flags, sstart, stystart = struct.unpack_from('<HHIIIIII', data, off)
    assert typ == 0x0001, 'no string pool at %d (%04x)' % (off, typ)
    base = off + sstart
    out = []
    for o in struct.unpack_from('<%dI' % cnt, data, off + 28):
        p = base + o
        if flags & (1 << 8):                                        # UTF-8: length bytes then the text
            n = data[p]
            ln = n & 0x7F
            p += 1 + (1 if n & 0x80 else 0)
            out.append(data[p:p + ln].decode('utf-8', 'replace'))
        else:                                                       # UTF-16: u16 length (pairs) then the text
            n = struct.unpack_from('<H', data, p)[0]
            p += 2
            out.append(data[p:p + (n & 0x7FFF) * 2].decode('utf-16-le', 'replace'))
    return out


def package(man):
    """The `package` attribute of the root <manifest> element, or None."""
    if man[:2] != b'\x03\x00':
        return None
    xtyp, xhs, xsize = struct.unpack_from('<HHI', man, 0)           # RES_XML_TYPE, whose header says where the pool is
    strings = pool(man, xhs)
    off = xhs + struct.unpack_from('<I', man, xhs + 4)[0]           # past the string pool chunk
    while off + 8 <= len(man):
        typ, hs, size = struct.unpack_from('<HHI', man, off)
        if size < 8:
            break
        if typ == 0x0102:                                           # RES_XML_START_ELEMENT
            ns, name, astart, asize, acount = struct.unpack_from('<IIHHH', man, off + 16)
            for i in range(acount):                        # attribute: namespace, name, rawValue, then typed value
                aoff = off + 16 + astart + i * asize
                aname = struct.unpack_from('<I', man, aoff + 4)[0]
                if aname >= len(strings) or strings[aname] != 'package':
                    continue                                        # its own name: the namespace index comes first
                raw = struct.unpack_from('<I', man, aoff + 8)[0]
                dtype, ddata = struct.unpack_from('<BI', man, aoff + 15)
                if dtype == 0x03:                                   # TYPE_STRING: an index into the pool
                    return strings[ddata] or None
                return None if raw == 0xFFFFFFFF or raw >= len(strings) else (strings[raw] or None)
            return None                                             # the root element: it holds `package`
        off += size
    return None


def main(root):
    for kind in ('app', 'priv-app'):
        base = os.path.join(root, kind)
        if not os.path.isdir(base):
            continue
        for d in sorted(os.listdir(base)):
            apks = [f for f in os.listdir(os.path.join(base, d)) if f.endswith('.apk')]
            if not apks:
                print('%s/%s -' % (kind, d))
                continue
            try:
                with zipfile.ZipFile(os.path.join(base, d, apks[0])) as z:
                    p = package(z.read('AndroidManifest.xml'))
            except Exception as e:                                  # noisily unreadable is worth seeing, not hiding
                p = 'ERROR %s' % e
            print('%s/%s %s' % (kind, d, p or '-'))


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else '.')
