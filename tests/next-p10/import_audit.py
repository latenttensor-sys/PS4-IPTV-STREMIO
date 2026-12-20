#!/usr/bin/env python3
# next cycle P10 (§19): does every system function the program imports exist in older system software?
# The PS4 loader binds imports by NID (the first 8 bytes of SHA-1(name + a fixed suffix), base64 with + and -); a NID the
# firmware's modules do not export keeps the program from starting (or crashes it at the first call). This checks the
# program's imported names (readelf of the linked ELF, build/.../verify-player/imports.txt) against the exported NIDs
# of firmware dumps from ps4libdoc (github.com/idc/ps4libdoc, one branch per firmware, JSON per module).
#   import_audit.py <imports.txt> <ps4libdoc firmware dir>...
# Prints, per firmware, the imports it does not export. Run with python3 -I (the dumps are downloaded data).
import base64, hashlib, json, os, struct, sys

SUFFIX = bytes.fromhex('518D64A635DED8C1E6B039B1C3E55230')


def nid(name):
    h = hashlib.sha1(name.encode() + SUFFIX).digest()[:8]
    v = struct.unpack('<Q', h)[0]
    return base64.b64encode(struct.pack('>Q', v), altchars=b'+-').decode()[:11]


def imports(path):
    out = []
    for line in open(path, encoding='utf-8', errors='replace'):
        f = line.split()
        if len(f) >= 8 and f[6] == 'UND' and f[7]:
            out.append(f[7].split('@')[0])
    return sorted(set(out))


def exported(root):
    ids = {}
    for d, _, files in os.walk(root):
        for f in files:
            if not f.endswith('.json'):
                continue
            try:
                doc = json.load(open(os.path.join(d, f), encoding='utf-8-sig'))
            except Exception:
                continue
            for m in doc.get('modules', []):
                for lib in m.get('libraries', []):
                    if not lib.get('is_export'):
                        continue
                    for s in lib.get('symbols', []):
                        ids.setdefault(s.get('encoded_id'), set()).add(f[:-5] + ':' + lib.get('name', '?'))
    return ids


def main():
    names = imports(sys.argv[1])
    assert nid('__error') == '9BcDykPmo1I', nid('__error')   # the NID formula, checked against a known export
    print('%d imported names' % len(names))
    for root in sys.argv[2:]:
        ids = exported(root)
        missing = [n for n in names if nid(n) not in ids]
        print('%s: %d of %d exported; missing: %s' % (os.path.basename(root.rstrip('/')), len(names) - len(missing),
                                                      len(names), ' '.join(missing) if missing else 'none'))


main()
