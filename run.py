"""Steps 4-6: run simple Java methods with calls, objects and fields, from a dex file. Needs dexfind.py and manifest.py."""
import operator, sys, zipfile
from dexfind import Dex, uleb

def s(v, bits):  # read v as a signed number
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v

def div(a, b):  # Java rounds toward zero
    q = abs(a) // abs(b)
    return q if (a < 0) == (b < 0) else -q

OPS = [operator.add, operator.sub, operator.mul, div,
       lambda a, b: a - b * div(a, b), operator.and_, operator.or_, operator.xor,
       lambda a, b: a << (b & 31), lambda a, b: a >> (b & 31),
       lambda a, b: (a & 0xFFFFFFFF) >> (b & 31)]
LIT = OPS[:]
LIT[1] = lambda a, b: b - a  # rsub
TESTS = [operator.eq, operator.ne, operator.lt, operator.ge, operator.gt, operator.le]

def find_code(dex, cls_name, method):
    for i in range(dex.class_count):
        base = dex.class_off + 32 * i
        if dex.type_name(dex.u32(base)) != cls_name:
            continue
        p, counts = dex.u32(base + 24), []
        for _ in range(4):
            n, p = uleb(dex.d, p); counts.append(n)
        for _ in range(2 * (counts[0] + counts[1])):
            _, p = uleb(dex.d, p)
        for group in counts[2:]:
            index = 0
            for _ in range(group):
                diff, p = uleb(dex.d, p)
                flags, p = uleb(dex.d, p)
                code, p = uleb(dex.d, p)
                index += diff
                if dex.string(dex.u32(dex.meth_off + 8 * index + 4)) == method and flags & 8 and code:
                    return code
    raise LookupError(f'static method {cls_name}.{method} not found')

def code_by_index(dex, wanted):
    """Find the bytecode of a method from its number in the dex method table."""
    owner = dex.type_name(int.from_bytes(dex.d[dex.meth_off + 8 * wanted:][:2], 'little'))
    for i in range(dex.class_count):
        base = dex.class_off + 32 * i
        if dex.type_name(dex.u32(base)) != owner:
            continue
        p, counts = dex.u32(base + 24), []
        for _ in range(4):
            n, p = uleb(dex.d, p); counts.append(n)
        for _ in range(2 * (counts[0] + counts[1])):
            _, p = uleb(dex.d, p)
        for group in counts[2:]:
            index = 0
            for _ in range(group):
                diff, p = uleb(dex.d, p)
                _, p = uleb(dex.d, p)
                code, p = uleb(dex.d, p)
                index += diff
                if index == wanted and code:
                    return code
    raise NotImplementedError(f'call into {owner} (not in this dex file) not supported yet')

def field_name(dex, i):
    return dex.string(dex.u32(dex.u32(0x54) + 8 * i + 4))

def virtual_code(dex, obj, wanted):
    """Pick the object's own version of a method, then look in its parent classes."""
    ids = lambda i: dex.d[dex.meth_off + 8 * i + 2:dex.meth_off + 8 * i + 8]  # signature and name
    cls = obj['class']
    while cls is not None:
        parent = None
        for i in range(dex.class_count):
            base = dex.class_off + 32 * i
            if dex.u32(base) != cls:
                continue
            up = dex.u32(base + 8)
            parent = None if up == 0xFFFFFFFF else up
            p, counts = dex.u32(base + 24), []
            if not p:
                break
            for _ in range(4):
                n, p = uleb(dex.d, p); counts.append(n)
            for _ in range(2 * (counts[0] + counts[1])):
                _, p = uleb(dex.d, p)
            for group in counts[2:]:
                index = 0
                for _ in range(group):
                    diff, p = uleb(dex.d, p)
                    _, p = uleb(dex.d, p)
                    code, p = uleb(dex.d, p)
                    index += diff
                    if ids(index) == ids(wanted) and code:
                        return code
        cls = parent
    raise NotImplementedError('virtual method outside this dex file not supported yet')

def run(dex, code, args):
    word = lambda off: int.from_bytes(dex.d[off:off + 2], 'little')
    total, ins, size = word(code), word(code + 2), dex.u32(code + 12)
    if len(args) != ins:
        raise ValueError(f'method takes {ins} argument(s)')
    insns = [word(code + 16 + 2 * i) for i in range(size)]
    r = [0] * total
    r[total - ins:] = args
    pc = 0
    result = 0
    while True:
        unit = insns[pc]
        op, hi = unit & 0xFF, unit >> 8
        a, b = hi & 0xF, hi >> 4
        step = 1
        if op == 0x00: pass
        elif op in (0x01, 0x07): r[a] = r[b]
        elif op == 0x02: r[hi] = r[insns[pc + 1]]; step = 2
        elif op in (0x0A, 0x0C): r[hi] = result
        elif op == 0x0E: return None
        elif op in (0x0F, 0x11): return r[hi]
        elif op == 0x22:  # new-instance
            r[hi] = {'class': insns[pc + 1], 'fields': {}}; step = 2
        elif 0x52 <= op <= 0x58:  # iget
            r[a] = r[b]['fields'].get(field_name(dex, insns[pc + 1]), 0); step = 2
        elif 0x59 <= op <= 0x5F:  # iput
            r[b]['fields'][field_name(dex, insns[pc + 1])] = r[a]; step = 2
        elif op in (0x6E, 0x70, 0x71, 0x74, 0x76, 0x77):  # virtual, direct, static calls
            target, regs = insns[pc + 1], insns[pc + 2]
            if op < 0x74:
                five = [regs & 0xF, regs >> 4 & 0xF, regs >> 8 & 0xF, regs >> 12, a]
                call = [r[n] for n in five[:b]]
            else:
                call = r[regs:regs + hi]
            owner = dex.type_name(int.from_bytes(dex.d[dex.meth_off + 8 * target:][:2], 'little'))
            if owner != 'java.lang.Object':  # Object's constructor does nothing
                if op in (0x6E, 0x74):
                    callee = virtual_code(dex, call[0], target)
                else:
                    callee = code_by_index(dex, target)
                result = run(dex, callee, call)
            step = 3
        elif op == 0x12: r[a] = s(b, 4)
        elif op == 0x13: r[hi] = s(insns[pc + 1], 16); step = 2
        elif op == 0x14: r[hi] = s(insns[pc + 1] | insns[pc + 2] << 16, 32); step = 3
        elif op == 0x15: r[hi] = s(insns[pc + 1] << 16, 32); step = 2
        elif op == 0x28: step = s(hi, 8)
        elif op == 0x29: step = s(insns[pc + 1], 16)
        elif 0x32 <= op <= 0x37:
            step = s(insns[pc + 1], 16) if TESTS[op - 0x32](r[a], r[b]) else 2
        elif 0x38 <= op <= 0x3D:
            step = s(insns[pc + 1], 16) if TESTS[op - 0x38](r[hi], 0) else 2
        elif 0x90 <= op <= 0x9A:
            x = insns[pc + 1]
            r[hi] = s(OPS[op - 0x90](r[x & 0xFF], r[x >> 8]), 32); step = 2
        elif 0xB0 <= op <= 0xBA: r[a] = s(OPS[op - 0xB0](r[a], r[b]), 32)
        elif 0xD0 <= op <= 0xD7:
            r[a] = s(LIT[op - 0xD0](r[b], s(insns[pc + 1], 16)), 32); step = 2
        elif 0xD8 <= op <= 0xE2:
            x = insns[pc + 1]
            r[hi] = s(LIT[op - 0xD8](r[x & 0xFF], s(x >> 8, 8)), 32); step = 2
        else:
            raise NotImplementedError(f'opcode 0x{op:02x} not supported yet')
        pc += step

def main():
    if len(sys.argv) < 4:
        sys.exit('usage: python run.py file.dex|app.apk ClassName method [numbers]')
    path, cls, method, *args = sys.argv[1:]
    if path.endswith('.dex'):
        files = [open(path, 'rb').read()]
    else:
        with zipfile.ZipFile(path) as z:
            files = [z.read(n) for n in z.namelist() if n.startswith('classes') and n.endswith('.dex')]
    for data in files:
        dex = Dex(data)
        try:
            code = find_code(dex, cls, method)
        except LookupError:
            continue
        print(run(dex, code, [int(x) for x in args]))
        return
    sys.exit('Method not found.')

if __name__ == '__main__':
    main()
