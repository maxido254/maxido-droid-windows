"""Step 2: read an APK's binary AndroidManifest.xml: package name and start screen."""
import struct, sys, zipfile

ANDROID_NAME = 0x01010003  # resource id of android:name

def read_length(data, pos, utf8):
    if utf8:
        n = data[pos]; pos += 1
        if n & 0x80:
            n = ((n & 0x7F) << 8) | data[pos]; pos += 1
    else:
        n = struct.unpack_from('<H', data, pos)[0]; pos += 2
        if n & 0x8000:
            n = ((n & 0x7FFF) << 16) | struct.unpack_from('<H', data, pos)[0]; pos += 2
    return n, pos

def read_strings(data, start):
    count, _, flags, strings_start = struct.unpack_from('<IIII', data, start + 8)
    utf8 = bool(flags & 0x100)
    out = []
    for i in range(count):
        pos = start + strings_start + struct.unpack_from('<I', data, start + 28 + 4 * i)[0]
        n, pos = read_length(data, pos, utf8)
        if utf8:
            n, pos = read_length(data, pos, utf8)  # second length is the byte count
        else:
            n *= 2
        out.append(data[pos:pos + n].decode('utf-8' if utf8 else 'utf-16-le', 'replace'))
    return out

def elements(data):
    """Yield ('start', tag, attributes) and ('end', tag, None)."""
    strings, ids = [], []
    pos = 8
    while pos < len(data):
        kind, header, size = struct.unpack_from('<HHI', data, pos)
        if size < 8:
            raise ValueError('damaged manifest')
        if kind == 0x0001:
            strings = read_strings(data, pos)
        elif kind == 0x0180:
            ids = struct.unpack_from(f'<{(size - header) // 4}I', data, pos + header)
        elif kind == 0x0102:
            _, name, first, each, count = struct.unpack_from('<IIHHH', data, pos + 16)
            attrs = {}
            for i in range(count):
                a = pos + 16 + first + i * each
                _, key, raw, _, _, vtype, value = struct.unpack_from('<IIIHBBI', data, a)
                label = 'name' if key < len(ids) and ids[key] == ANDROID_NAME else strings[key]
                if raw != 0xFFFFFFFF:
                    attrs[label] = strings[raw]
                elif vtype == 0x03:
                    attrs[label] = strings[value]
                else:
                    attrs[label] = value
            yield 'start', strings[name], attrs
        elif kind == 0x0103:
            yield 'end', strings[struct.unpack_from('<I', data, pos + 20)[0]], None
        pos += size

def inspect(path):
    with zipfile.ZipFile(path) as z:
        data = z.read('AndroidManifest.xml')
    package, activity, launchers = None, None, []
    actions, categories = set(), set()
    for event, tag, attrs in elements(data):
        if event == 'start':
            if tag == 'manifest':
                package = attrs.get('package')
            elif tag == 'activity':
                activity = attrs.get('name')
            elif tag == 'activity-alias':
                activity = attrs.get('targetActivity')
            elif tag == 'intent-filter':
                actions, categories = set(), set()
            elif tag == 'action':
                actions.add(attrs.get('name'))
            elif tag == 'category':
                categories.add(attrs.get('name'))
        elif tag == 'intent-filter':
            if activity and 'android.intent.action.MAIN' in actions and 'android.intent.category.LAUNCHER' in categories:
                launchers.append(activity)
        elif tag in ('activity', 'activity-alias'):
            activity = None
    full = [package + n if n.startswith('.') else n if '.' in n else f'{package}.{n}' for n in launchers]
    return package, full

if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit('usage: python manifest.py app.apk')
    package, launchers = inspect(sys.argv[1])
    print('Package:', package)
    print('Start screen:', ', '.join(launchers) or 'none found')
