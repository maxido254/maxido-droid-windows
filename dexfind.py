"""Step 3: find the start screen's class in the dex files. Needs manifest.py beside it."""
import struct, sys, zipfile
from manifest import inspect

def uleb(d, p):
    result = shift = 0
    while True:
        b = d[p]; p += 1
        result |= (b & 0x7F) << shift
        if b < 0x80:
            return result, p
        shift += 7

class Dex:
    def __init__(self, data):
        self.d = data
        h = struct.unpack_from('<12I', data, 0x38)
        self.str_off, self.type_off, self.meth_off = h[1], h[3], h[9]
        self.class_count, self.class_off = h[10], h[11]

    def u32(self, off):
        return struct.unpack_from('<I', self.d, off)[0]

    def string(self, i):
        _, p = uleb(self.d, self.u32(self.str_off + 4 * i))
        return self.d[p:self.d.index(0, p)].decode('utf-8', 'replace')

    def type_name(self, i):
        return self.string(self.u32(self.type_off + 4 * i))[1:-1].replace('/', '.')

    def find(self, name):
        for i in range(self.class_count):
            cls, _, parent, _, _, _, data_off, _ = struct.unpack_from('<8I', self.d, self.class_off + 32 * i)
            if self.type_name(cls) == name:
                parent_name = None if parent == 0xFFFFFFFF else self.type_name(parent)
                return parent_name, self.methods(data_off)

    def methods(self, p):
        if not p:
            return []
        counts = []
        for _ in range(4):
            n, p = uleb(self.d, p); counts.append(n)
        for _ in range(2 * (counts[0] + counts[1])):  # skip fields
            _, p = uleb(self.d, p)
        out = []
        for group in counts[2:]:
            index = 0
            for _ in range(group):
                diff, p = uleb(self.d, p)
                _, p = uleb(self.d, p)
                code, p = uleb(self.d, p)
                index += diff
                name = self.string(self.u32(self.meth_off + 8 * index + 4))
                size = self.u32(code + 12) if code else 0  # in 16-bit units
                out.append((name, size))
        return out

def main():
    if len(sys.argv) != 2:
        sys.exit('usage: python dexfind.py app.apk')
    _, launchers = inspect(sys.argv[1])
    if not launchers:
        sys.exit('No start screen found.')
    with zipfile.ZipFile(sys.argv[1]) as z:
        for entry in sorted(z.namelist()):
            if entry.startswith('classes') and entry.endswith('.dex'):
                found = Dex(z.read(entry)).find(launchers[0])
                if found:
                    parent, methods = found
                    print(f'{launchers[0]} is in {entry}\nExtends: {parent}')
                    for name, size in methods:
                        print(f'  {name}  ({size} code units)')
                    return
    print('Class not found (the app may be packed or protected).')

if __name__ == '__main__':
    main()
