"""File patches for mods (docs/file-patches.md): change a file of the game's archive without shipping it.

    python tools/file_patch.py make GAME_COPY CHANGED OUT.xpatch [MARK=@flag:NAME ...]
                                                                  the patch that turns GAME_COPY into CHANGED
    python tools/file_patch.py apply GAME_COPY PATCH OUT [@flag:NAME=NUMBER ...]
                                                                  the file a patch makes (what the game will read)
    python tools/file_patch.py check GAME_COPY PATCH              that it applies, and that it holds none of the game's
                                                                  content (no run of its added bytes is in GAME_COPY)

A patch copies runs of the game's bytes by offset and adds only bytes the game's copy doesn't have: `make` copies
every run of MIN_COPY bytes or more that the game's copy has anywhere, so what it adds holds no run that long from
the game's file.

MARK=@flag:NAME: the changed copy has the number MARK (4 or 8 hex digits: 2 or 4 bytes, in either byte order) wherever
the number the player's installation hands out for that flag of the mod's mod.json goes. A mark is a number neither
the game's copy nor the rest of the changed one has, in either byte order.

The runtime (runtime/file_patch.c) reads the same layout:
  0 "XPAT", 4 u32 version (2 with operation 3, else 1), 8 u32 size and 12 u64 FNV-1a of the game's copy, 20 u32 size and
  24 u64 FNV-1a of the operations 3 and then the result with 0 for each number, then operations: 1 = copy (u32 offset,
  u32 length), 2 = add (u32 length, the bytes), 3 = a name's number (u8 width, u8 order: 0 little-, 1 big-endian, u8
  length, the name).
"""
import re
import struct
import sys
from array import array

MIN_COPY = 8
HEAD = 32


def fnv64(d):
    h = 0xcbf29ce484222325
    for b in d:
        h = ((h ^ b) * 0x100000001b3) & 0xffffffffffffffff
    return h


NONE = 0xffffffff
CHAIN = 64          # places of one 8-byte run looked at (long runs of one byte have many)
SEQUENTIAL = 32     # a match this long right after the last copy is taken without looking elsewhere


def _index(src):
    """For each 8-byte run of src: its last offset (a dict) and, per offset, the previous one with the same run."""
    head, chain = {}, array('I', [NONE]) * max(len(src) - MIN_COPY + 1, 0)
    for i in range(len(src) - MIN_COPY + 1):
        w = src[i:i + MIN_COPY]
        prev = head.get(w)
        if prev is not None:
            chain[i] = prev
        head[w] = i
    return head, chain


def _extend(src, dst, off, i, n):
    """How far src[off:] and dst[i:] agree, given that the first n bytes do: slice compares of growing length."""
    lim, step = min(len(src) - off, len(dst) - i), 64
    while n < lim:
        s = min(step, lim - n)
        if src[off + n:off + n + s] == dst[i + n:i + n + s]:
            n += s
            step *= 2
        elif s == 1:
            break
        else:
            step = s // 2
    return n


def _ops(src, dst, index):
    head, chain = index
    ops, add, i, after = [], bytearray(), 0, -1
    while i < len(dst):
        w = dst[i:i + MIN_COPY]
        best_off, best_len = -1, 0
        if 0 <= after and src[after:after + MIN_COPY] == w:   # the game's bytes going on from the last copy
            best_off, best_len = after, _extend(src, dst, after, i, MIN_COPY)
        off = head.get(w) if best_len < SEQUENTIAL and len(w) == MIN_COPY else None
        for _ in range(CHAIN):
            if off is None or off == NONE or i + best_len == len(dst):
                break
            if off != best_off:
                n = _extend(src, dst, off, i, MIN_COPY)
                if n > best_len:
                    best_off, best_len = off, n
            off = chain[off]
        if best_len >= MIN_COPY:
            if add:
                ops.append((2, bytes(add)))
                add = bytearray()
            ops.append((1, best_off, best_len))
            i += best_len
            after = best_off + best_len
        else:
            add.append(dst[i])
            i += 1
            after = -1
    if add:
        ops.append((2, bytes(add)))
    return ops


def _named(op):
    """Operation 3 as a patch holds it."""
    name = op[3].encode(errors='surrogateescape')
    return struct.pack('<4B', 3, op[1], op[2], len(name)) + name


def _result_hash(ops, dst):
    """The header's hash of the result: the operations 3 in their order, then dst (0 for each number)."""
    return fnv64(b''.join(_named(op) for op in ops if op[0] == 3) + dst)


def _join(ops, src_n, src_hash, dst_n, dst_hash):
    version = 2 if any(op[0] == 3 for op in ops) else 1   # a patch without names stays readable by every build
    out = bytearray(b'XPAT' + struct.pack('<IIQIQ', version, src_n, src_hash, dst_n, dst_hash))
    for op in ops:
        if op[0] == 1:
            out += struct.pack('<BII', 1, op[1], op[2])
        elif op[0] == 2:
            out += struct.pack('<BI', 2, len(op[1])) + op[1]
        else:
            out += _named(op)
    return bytes(out)


def _piece(src, op, numbers=None):
    """The bytes an operation puts into the result; a name's number is 0 without numbers ({name: number})."""
    if op[0] == 1:
        return src[op[1]:op[1] + op[2]]
    if op[0] == 2:
        return op[1]
    if numbers is None:
        return bytes(op[1])
    if op[3] not in numbers:
        raise ValueError('"%s" has no number' % op[3])
    if not 0 <= numbers[op[3]] < 1 << 8 * op[1]:
        raise ValueError('the number of "%s" doesn\'t fit %d bytes' % (op[3], op[1]))
    return numbers[op[3]].to_bytes(op[1], 'big' if op[2] else 'little')


def _rebuilt(src, ops):
    return b''.join(_piece(src, op) for op in ops)


def _slots(src, dst, marks):
    """Where dst has each mark: [(offset, width, order, name)] in order of offset. marks: {'F1A60001': '@flag:name'}."""
    slots = []
    for mark, name in marks.items():
        digits = mark[2:] if mark[:2].lower() == '0x' else mark
        if not re.fullmatch('[0-9A-Fa-f]{4}|[0-9A-Fa-f]{8}', digits):
            raise ValueError('mark %s: 4 or 8 hex digits' % mark)
        if not re.fullmatch('@flag:[^\\x00-\\x1f\\x7f]+', name) or len(name.encode()) > 255:
            raise ValueError('mark %s: "%s" is not @flag:<name>' % (mark, name))
        both = [bytes.fromhex(digits)[::-1], bytes.fromhex(digits)]
        if both[0] == both[1]:
            raise ValueError('mark %s reads the same in both byte orders; take another' % mark)
        if any(b in src for b in both):
            raise ValueError("mark %s is in the game's copy; take another" % mark)
        found = [(m.start(), len(both[o]), o, name) for o in (0, 1) for m in re.finditer(re.escape(both[o]), dst)]
        if not found:
            raise ValueError('mark %s is not in the changed copy' % mark)
        if len({f[2] for f in found}) > 1:
            raise ValueError('mark %s is in the changed copy in both byte orders; take another' % mark)
        slots += found
    slots.sort()
    if any(a[0] + a[1] > b[0] for a, b in zip(slots, slots[1:])):
        raise ValueError('two marks overlap in the changed copy; take others')
    return slots


def make(src, dst, marks=None):
    """The patch that turns src into dst. Every 8-byte run of dst that src has anywhere is copied by offset, so the
    bytes it adds hold no such run of src. marks ({'F1A60001': '@flag:name'}): the numbers in dst that stand for the
    one handed out for a name."""
    index, ops, at = _index(src), [], 0
    for off, width, order, name in _slots(src, dst, marks or {}):
        ops += _ops(src, dst[at:off], index) + [(3, width, order, name)]
        at = off + width
        dst = dst[:off] + bytes(width) + dst[at:]
    ops += _ops(src, dst[at:], index)
    if _rebuilt(src, ops) != dst:   # the operations themselves, without hashing the result a second time
        raise AssertionError('the patch does not make the changed copy')
    return _join(ops, len(src), fnv64(src), len(dst), _result_hash(ops, dst))


OUT_MAX = (1 << 30) - 1   # the largest result the runtime makes (runtime/file_patch.c)


def ops_of(patch):
    """The operations of a patch; ValueError for one the runtime refuses (a cut-off operation, an unknown one)."""
    if len(patch) < HEAD or patch[:4] != b'XPAT' or struct.unpack_from('<I', patch, 4)[0] not in (1, 2):
        raise ValueError('not a file patch of version 1 or 2')
    at, ops = HEAD, []
    while at < len(patch):
        if patch[at] == 1 and len(patch) - at >= 9:
            ops.append((1,) + struct.unpack_from('<II', patch, at + 1))
            at += 9
        elif patch[at] == 2 and len(patch) - at >= 5:
            n = struct.unpack_from('<I', patch, at + 1)[0]
            if n > len(patch) - at - 5:
                raise ValueError("damaged (its operations don't make the file it names)")
            ops.append((2, patch[at + 5:at + 5 + n]))
            at += 5 + n
        elif patch[at] == 3 and patch[4] == 2 and len(patch) - at >= 4:
            width, order, n = patch[at + 1:at + 4]
            name = patch[at + 4:at + 4 + n]
            if width not in (2, 4) or order > 1 or not 0 < n == len(name) or any(b < 32 or b == 127 for b in name):
                raise ValueError("damaged (its operations don't make the file it names)")
            ops.append((3, width, order, name.decode(errors='surrogateescape')))
            at += 4 + n
        else:
            raise ValueError("damaged (its operations don't make the file it names)")
    return ops


def apply(src, patch, numbers=None):
    """The file a patch makes from src, refusing exactly what the runtime's file_patch_apply refuses. Its names' numbers
    are 0, as there, unless numbers ({'@flag:name': number}) gives them."""
    ops = ops_of(patch)
    ssize, sh, dsize, dh = struct.unpack_from('<IQIQ', patch, 8)
    if ssize != len(src) or sh != fnv64(src):
        raise ValueError('made from another copy of the file')
    if dsize > OUT_MAX:
        raise ValueError('damaged (a result of %d bytes)' % dsize)
    out = bytearray()
    for op in ops:
        n = op[2] if op[0] == 1 else len(op[1]) if op[0] == 2 else op[1]
        if (op[0] == 1 and op[1] + op[2] > len(src)) or n > dsize - len(out):
            raise ValueError("damaged (its operations don't make the file it names)")
        out += _piece(src, op)
    if len(out) != dsize or _result_hash(ops, bytes(out)) != dh:
        raise ValueError("damaged (its operations don't make the file it names)")
    return bytes(out) if numbers is None else b''.join(_piece(src, op, numbers) for op in ops)


def longest_game_run(src, patch):
    """The longest run of the patch's added bytes that the game's copy also has, counted up to MIN_COPY (MIN_COPY
    means that long or longer). Looks runs of one length up in a set of the game's runs of that length."""
    added = [op[1] for op in ops_of(patch) if op[0] == 2]
    best = 0
    while best < MIN_COPY:
        n = best + 1
        if not any(len(d) >= n for d in added):
            break
        runs = {src[i:i + n] for i in range(len(src) - n + 1)}
        if not any(d[i:i + n] in runs for d in added for i in range(len(d) - n + 1)):
            break
        best = n
    return best


def main(argv):
    try:
        return run(argv)
    except ValueError as e:   # a patch the runtime would refuse: its reason, as the game's log gives it
        print('refused: %s' % e)
        return 1


def _pairs(args):
    if not all('=' in a for a in args):
        raise ValueError('expected MARK=@flag:NAME (make) or @flag:NAME=NUMBER (apply)')
    return [a.split('=', 1) for a in args]


def run(argv):
    if len(argv) >= 4 and argv[0] == 'make':
        src, dst = open(argv[1], 'rb').read(), open(argv[2], 'rb').read()
        marks = _pairs(argv[4:])
        if len(dict(marks)) < len(marks):
            raise ValueError('a mark is given twice; take one mark per flag')
        p = make(src, dst, dict(marks))   # checks that its operations make the changed copy
        open(argv[3], 'wb').write(p)
        added = sum(len(o[1]) for o in ops_of(p) if o[0] == 2)
        print('%s: %d bytes (%d of them the mod\'s own, the rest offsets into the game\'s copy)' % (argv[3], len(p), added))
        names = [o[3] for o in ops_of(p) if o[0] == 3]
        for name in sorted(set(names)):
            print('  the number of %s goes in %d place(s)' % (name, names.count(name)))
    elif len(argv) >= 4 and argv[0] == 'apply':
        numbers = {name: int(v, 0) for name, v in _pairs(argv[4:])}
        open(argv[3], 'wb').write(apply(open(argv[1], 'rb').read(), open(argv[2], 'rb').read(), numbers or None))
    elif len(argv) == 3 and argv[0] == 'check':
        src, p = open(argv[1], 'rb').read(), open(argv[2], 'rb').read()
        apply(src, p)
        run = longest_game_run(src, p)
        print('applies; the longest run of added bytes the game\'s copy has: %s (must be under %d)' %
              (run if run < MIN_COPY else '%d or more' % run, MIN_COPY))
        return 0 if run < MIN_COPY else 1
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
