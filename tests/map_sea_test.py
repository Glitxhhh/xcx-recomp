"""A mod's own sea (runtime/map_sea.c, tools/map_pieces.py sea_add) on a small made-up environment model: no game data.

Each case runs the C code through tests/map_sea_check.c and the Python twin on the same chunk and rectangles: both must
give the same chunk and leave out the same rectangles, or refuse with the same reason. Then the result is read back as
the game would find it: the game's own vertices and triangles first and unchanged, every rectangle covered once by
triangles seen from above, and everything else of the chunk as it was.

    python tests/map_sea_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / 'tools'), str(ROOT / 'tests')]
import map_pieces as mp  # noqa: E402
import map_place_test as mpt  # noqa: E402

VD, SHADERS, BLOCK = 4096, 12288, 12288          # vertex data, shaders, and the size of the block of both
MH, MESHES = 64, 64 + 128                        # model header and its mesh list
VREC, IREC = VD + 16, VD + 16 + 24 * 3           # the buffer records: 3 of vertices, 3 of indices
ATTRS = [(0, 12), (5, 8), (17, 4), (28, 4), (29, 4)]
HEIGHT = -80.0
SHARED = bytes(range(101, 113))                  # what every vertex of the sea's surface has
SIDE = 9000.0                                    # the made-up game's sea: this far each way from the middle


def grid(side, n, vert):
    at = [-side + 2 * side * k / (n - 1) for k in range(n)]
    v = b''.join(vert(x, z) for z in at for x in at)
    ix = []
    for j in range(n - 1):
        for i in range(n - 1):
            p = j * n + i
            ix += [p, p + n, p + n + 1, p, p + n + 1, p + 1]
    return v, struct.pack('<%dH' % len(ix), *ix)


def env_chunk():
    """Three meshes: a sky dome, the sea's lower layer (a vertex without normals) and the sea's surface, whose heights
    and uvs are a little off, as the game's are."""
    r = random.Random(1)
    d = bytearray(SHADERS)
    struct.pack_into('<7I', d, 0, MH, 700, 900, VD, BLOCK, 0, SHADERS)
    struct.pack_into('<6f2I', d, MH, 1, 2, 3, -1, -2, -3, 96, 1)
    struct.pack_into('<2I', d, MH + 96, MESHES - MH, 3)
    for k in range(3):
        struct.pack_into('<4I', d, MESHES + 64 * k, 3072, 4, k, k)
        struct.pack_into('<H', d, MESHES + 64 * k + 20, k)
    d[700:712], d[900:912] = b'made-up mat.', b'made-up bit.'
    low = grid(SIDE, 4, lambda x, z: struct.pack('<5f', x, HEIGHT - 35, z, x / 3, z / 3))
    top = grid(SIDE, 7, lambda x, z: struct.pack('<5f', x, HEIGHT + r.uniform(-1e-4, 1e-4), z, x / 3 + r.uniform(-9, 9),
                                                 z / 3 + r.uniform(-9, 9)) + SHARED)
    struct.pack_into('<4I', d, VD, VREC - VD, 3, IREC - VD, 3)
    at = IREC + 12 * 3
    for k, ((v, ix), attrs) in enumerate(((low, ATTRS[:2]), (low, ATTRS[:2]), (top, ATTRS))):
        a = at
        for q in attrs:
            struct.pack_into('<2H', d, at, *q)
            at += 4
        at += -at % 64
        stride = sum(s for _, s in attrs)
        struct.pack_into('<6I', d, VREC + 24 * k, at - VD, len(v) // stride, stride, a - VD, len(attrs), 0)
        d[at:at + len(v)] = v
        at += len(v)
        struct.pack_into('<3I', d, IREC + 12 * k, at - VD, len(ix) // 2, 0)
        d[at:at + len(ix)] = ix
        at += len(ix) + -len(ix) % 64
    assert at <= SHADERS and len(d) == SHADERS
    return bytes(d) + b'shaders!' * 512 + b'textures' * 40


SEA = env_chunk()


def put(data, at, fmt, *v):
    d = bytearray(data)
    struct.pack_into(fmt, d, at, *v)
    return bytes(d)


def surface(d):
    """The sea's surface as the game reads it: (vertices [(x, y, z, u, v, shared)], triangles)."""
    vd = mp.u32(d, 12)
    mesh = MESHES + 64 * 2
    vb, ib = struct.unpack_from('<2I', d, mesh + 8)
    vl, _, il, _ = struct.unpack_from('<4I', d, vd)
    at, n, stride, *_ = struct.unpack_from('<6I', d, vd + vl + 24 * vb)
    io, ni, _ = struct.unpack_from('<3I', d, vd + il + 12 * ib)
    assert len(d) == len(SEA) or (vd + at) % 64 == (vd + io) % 64 == 0
    ix = struct.unpack_from('<%dH' % ni, d, vd + io)
    return [struct.unpack_from('<5f12s', d, vd + at + stride * k) for k in range(n)], list(zip(*[iter(ix)] * 3))


class MapSeaTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='map_sea_test_'))
        cls.exe = None
        if not mpt.clang():
            return
        exe = cls.tmp / 'map_sea_check.exe'
        rt = ROOT / 'runtime'
        # AddressSanitizer where the toolchain has it (Linux); on Windows the two builds are only compared
        san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g'] if os.name != 'nt' else []
        subprocess.run([mpt.clang(), '-std=gnu11', '-O1', '-Wall', *san, f'-I{rt}', str(ROOT / 'tests/map_sea_check.c'),
                        str(rt / 'map_sea.c'), *([] if os.name == 'nt' else ['-lm']), '-o', str(exe)], check=True)
        cls.exe = exe

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def setUp(self):
        if not self.exe:
            self.skipTest('needs clang (MSYS2 UCRT64, or XCX_CLANG)')

    def both(self, rects, src=SEA):
        """Runs C and Python on the same chunk: (chunk, why each rectangle is left out) or the reason, after checking
        that they agree."""
        (self.tmp / 'out').unlink(missing_ok=True)
        (self.tmp / 'src').write_bytes(src)
        r = subprocess.run([str(self.exe), str(self.tmp / 'src'), str(self.tmp / 'out')] + [repr(x) for q in rects for x in q],
                           capture_output=True, text=True, timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        rects = [mp.sea_line(['sea', 'wismhd'] + ['%.7f' % x for x in q])[0] for q in rects]
        try:
            d, left = mp.sea_add(src, rects)
        except mp.SeaError as e:
            self.assertEqual(r.stdout, 'REFUSED %s\n' % e)
            return str(e)
        self.assertEqual(r.stdout.split(), ['OK'] + [str(x) for x in left])
        self.assertEqual((self.tmp / 'out').read_bytes(), d)
        return d, left

    def check_rest(self, d, src=SEA):
        """The rest of the chunk is the source's: before the shaders but for the records of the two buffers, and all from
        the shaders on."""
        grown = len(d) - len(src)
        self.assertEqual(grown % 4096, 0)
        self.assertEqual((mp.u32(d, 16), mp.u32(d, 24)), (BLOCK + grown, SHADERS + grown))
        self.assertEqual(d[SHADERS + grown:], src[SHADERS:])
        a, b = bytearray(d[:SHADERS]), bytearray(src[:SHADERS])
        for x in (a, b):
            x[16:20] = x[24:28] = bytes(4)
            x[VREC + 48:VREC + 56] = x[IREC + 24:IREC + 32] = bytes(8)
        self.assertEqual(a, b)

    def test_rectangles_read_back(self):
        rects = [(26000.0, -18600.0, 56000.0, 11400.0), (-40000.5, 0.25, -30000.0, 100.5), (9000.0, -500.0, 9100.0, 700.0)]
        d, left = self.both(rects)
        self.assertEqual(left, [0, 0, 0])
        self.check_rest(d)
        (verts, tris), (gv, gt) = surface(d), surface(SEA)
        self.assertEqual(verts[:len(gv)], gv)
        self.assertEqual(tris[:len(gt)], gt)
        v, t = len(gv), len(gt)
        for x0, z0, x1, z1 in rects:
            nx, nz = (int(-(-(b - a) // 2000)) + 1 for a, b in ((x0, x1), (z0, z1)))
            mine, cells = verts[v:v + nx * nz], tris[t:t + 2 * (nx - 1) * (nz - 1)]
            self.assertEqual((min(p[0] for p in mine), min(p[2] for p in mine), max(p[0] for p in mine),
                              max(p[2] for p in mine)), (x0, z0, x1, z1))
            for x, y, z, tu, tv, shared in mine:
                self.assertEqual((y, shared), (gv[0][1], SHARED))
                self.assertEqual((tu, tv), (mp.f32(x / 3), mp.f32(z / 3)))
            area = 0
            for tri in cells:
                self.assertTrue(all(v <= k < v + nx * nz for k in tri))
                a, b, c = (verts[k] for k in tri)
                s = (c[2] - a[2]) * (b[0] - a[0]) - (c[0] - a[0]) * (b[2] - a[2])
                self.assertLess(s, 0)                    # wound as the game's
                self.assertLessEqual(max(abs(b[0] - a[0]), abs(c[0] - a[0]), abs(b[2] - a[2]), abs(c[2] - a[2])), 2000.01)
                area -= s / 2
            self.assertAlmostEqual(area, (x1 - x0) * (z1 - z0), delta=1.0)
            v, t = v + nx * nz, t + len(cells)
        self.assertEqual((v, t), (len(verts), len(tris)))
        for tri in gt:                                   # and the made-up sea is wound the same way
            a, b, c = (gv[k] for k in tri)
            self.assertLess((c[2] - a[2]) * (b[0] - a[0]) - (c[0] - a[0]) * (b[2] - a[2]), 0)

    def test_left_out(self):
        # over the game's sea, over a rectangle before it that is made, and beside one (a shared edge is no overlap);
        # one over a rectangle that was itself left out is made
        far = (20000.0, 0.0, 30000.0, 10000.0)
        d, left = self.both([far, (8999.0, 0.0, 12000.0, 500.0), (29000.0, 9000.0, 31000.0, 12000.0),
                             (30000.0, 0.0, 40000.0, 10000.0), (30500.0, 10000.0, 31500.0, 11000.0)])
        self.assertEqual(left, [0, 1, 2, 0, 0])
        self.check_rest(d)
        d, left = self.both([(0.0, 0.0, 500.0, 500.0)])
        self.assertEqual(left, [1])
        self.assertEqual(surface(d), surface(SEA))
        # a sea that is an octagon, as the game's: sea fits in its empty corner up to the slanted edge, not past it
        d = bytearray(SEA)
        vat, iat, ni = VD + mp.u32(SEA, VREC + 48), VD + mp.u32(SEA, IREC + 24), mp.u32(SEA, IREC + 28)
        cell = 2 * SIDE / 6
        for t in range(0, ni, 3):                        # the triangles past x + z = 2 cells become ones without area
            ix = struct.unpack_from('<3H', SEA, iat + 2 * t)
            at = [struct.unpack_from('<f4xf', SEA, vat + 32 * k) for k in ix]
            if max(x + z for x, z in at) > 2 * cell + 1:
                struct.pack_into('<3H', d, iat + 2 * t, ix[0], ix[0], ix[0])
        edge = 2 * cell
        for at, why in ((0.0, 0), (-1.0, 1)):
            x = z = edge / 2 + at
            self.assertEqual(self.both([(x, z, x + 4000, z + 4000)], bytes(d))[1], [why])
            self.assertEqual(self.both([(x, z, x + 4000, z + 4000)])[1], [1])
        self.assertEqual([bool(w) for w in mp.SEA_LEFT_WHY], [False, True, True, True])

    def test_full(self):
        # more than the indices can name: the ones that don't fit are left out, and a small one after them still fits
        rects = [(x, 10000.0, x + 100000.0, 110000.0) for x in (-200000.0, -100000.0, 0.0, 100000.0)]
        d, left = self.both(rects)
        self.assertEqual(left, [0] * 4)
        wide = [(-200000.0, 10000.0 + 1000.0 * k, -100000.0, 11000.0 + 1000.0 * k) for k in range(190)]
        wide += [(0.0, 10000.0 + 1000.0 * k, 100000.0, 11000.0 + 1000.0 * k) for k in range(190)]
        wide += [(-100000.0, 10000.0 + 1000.0 * k, 0.0, 11000.0 + 1000.0 * k) for k in range(190)]
        wide += [(100000.0, 10000.0 + 1000.0 * k, 200000.0, 11000.0 + 1000.0 * k) for k in range(80)]
        small = [(-500.0, -11000.0, 500.0, -10000.0), (-500.0, -13000.0, 500.0, -12000.0)]
        d, left = self.both(small[:1] + wide + small[1:])
        fit = (0xffff - 49 - 4) // 102
        self.assertEqual(left, [0] * (1 + fit) + [3] * (len(wide) - fit) + [0])
        verts, tris = surface(d)
        self.assertEqual(len(verts), 49 + 102 * fit + 8)
        self.assertEqual(max(max(t) for t in tris), len(verts) - 1)
        self.check_rest(d)

        # exactly 65,535 vertices: 49 of the game's, 641 x 102, 10 x 10 and 4; not one rectangle more
        full = wide[:641] + [(0.0, -100000.0, 18000.0, -82000.0)] + small
        d, left = self.both(full)
        self.assertEqual(left, [0] * 643 + [3])
        verts, tris = surface(d)
        self.assertEqual((len(verts), max(max(t) for t in tris)), (0xffff, 0xfffe))

    def test_lines(self):
        line = lambda s: mp.sea_line(s.split())          # noqa: E731
        self.assertEqual(line('sea wismhd -5200.5 0 100 99.5')[1][:4], 'sea:')         # 99.5 m
        self.assertEqual(line('sea wismhd -5200.5 0 100 100'), ((-5200.5, 0.0, 100.0, 100.0), None))
        for s in ('sea wismhd 0 0 100', 'sea winvhe 0 0 100 100', 'sea wismhd 0 0 1e3 100', 'sea wismhd 0 0 x 100',
                  'sea wismhd 0 0 100 100 5'):
            self.assertIn('sea wismhd <x0>', line(s)[1])
        for s in ('sea wismhd 100 0 0 100', 'sea wismhd 0 0 100001 200', 'sea wismhd 199950 0 200050 100'):
            self.assertIn('low corner first', line(s)[1])

    def test_refused_chunks(self):
        r = [(20000.0, 0.0, 30000.0, 10000.0)]
        layout = 'the environment model is not laid out as this build knows it'
        none = "the environment model has 0 meshes like the game's sea, not 1"
        nan = float('nan')
        vat = VD + mp.u32(SEA, VREC + 48)
        mesh = MESHES + 128
        for src, why in [
                (b'', 'the environment model is not a chunk this build reads'),
                (SEA[:31], 'the environment model is not a chunk this build reads'),
                (SEA[:SHADERS], layout), (put(SEA, 0, '<I', SHADERS), layout), (put(SEA, 4, '<I', SHADERS), layout),
                (put(SEA, 12, '<I', VD + 4), layout), (put(SEA, 16, '<I', 0xffffffff), layout),
                (put(SEA, 24, '<I', SHADERS + 64), layout), (put(SEA, 24, '<I', VD), layout),
                (put(SEA, MH + 28, '<I', 2), 'the environment model holds 2 models, not 1, or its list is outside the chunk'),
                (put(SEA, MH + 100, '<I', 5000), "the environment model's meshes are outside its chunk"),
                (put(SEA, MH + 96, '<I', SHADERS), "the environment model's meshes are outside its chunk"),
                (put(SEA, mesh + 8, '<I', 9), none), (put(SEA, VREC + 48 + 8, '<I', 36), none),
                (put(SEA, VREC + 48 + 4, '<I', 60000), none), (put(SEA, vat + 32 * 3 + 4, '<f', HEIGHT + 1), none),
                (put(put(SEA, vat + 4, '<f', 3e38), vat + 32 * 3 + 4, '<f', -3e38), none),
                (put(SEA, vat + 32 * 3 + 4, '<f', nan), none), (put(SEA, vat + 32 * 3, '<f', nan), none), (put(SEA, vat + 32 * 3 + 12, '<f', 99999.0), none),
                (put(SEA, vat + 32 * 3 + 25, '<B', 1), none),
                (put(SEA, MESHES + 8, '<I', 2), "the environment model has 2 meshes like the game's sea, not 1"),
                (put(SEA, mesh + 40, '<I', 1), "the game's sea is drawn in the depth pass too"),
                (put(SEA, MESHES + 12, '<I', 2), "another mesh shares the game's sea"),
                (put(SEA, MESHES + 40, '<I', 2), "another mesh shares the game's sea"),
                (put(SEA, mesh + 12, '<I', 3), "the game's sea has no index buffer"),
                (put(SEA, IREC + 24 + 4, '<I', 217), "the game's sea's triangles are outside its chunk"),
                (put(SEA, IREC + 24 + 4, '<I', 65538), "the game's sea has more triangles than this build reads"),
                (put(SEA, IREC + 24 + 4, '<I', 0), "the game's sea's triangles are outside its chunk"),
                (put(SEA, VD + mp.u32(SEA, IREC + 24) + 10, '<H', 49), "the game's sea's triangles name vertices it doesn't have"),
                (put(SEA, IREC + 24, '<I', SHADERS), "the game's sea's triangles are outside its chunk")]:
            self.assertEqual(self.both(r, src), why)

    def test_sea_on_index_buffer_0(self):
        # a mesh's word 40 is its depth pass's index buffer, 0 for none: no mesh shares the sea's because of that 0
        d = bytearray(SEA)
        a, b = IREC, IREC + 24
        d[a:a + 12], d[b:b + 12] = SEA[b:b + 12], SEA[a:a + 12]
        struct.pack_into('<I', d, MESHES + 12, 2)
        struct.pack_into('<I', d, MESHES + 128 + 12, 0)
        got, left = self.both([(20000.0, 0.0, 30000.0, 10000.0)], bytes(d))
        self.assertEqual(left, [0])
        self.assertEqual(len(surface(got)[0]), 49 + 36)

    def test_endless_meshes(self):
        # 4,096 meshes on a buffer that looks like the sea's up to its last vertex: refused, not read through 4,096 times
        nv, at = 2000, SHADERS
        body = (struct.pack('<5f', 0, HEIGHT, 0, 0, 0) + SHARED) * (nv - 1) + struct.pack('<5f', 0, 0, 0, 0, 0) + SHARED
        meshes = at + len(body)
        body += (struct.pack('<4I', 3072, 4, 2, 0) + bytes(48)) * 4096
        body += bytes(-len(body) % 4096)
        d = bytearray(SEA[:SHADERS] + body + SEA[SHADERS:])
        struct.pack_into('<I', d, 16, BLOCK + len(body))
        struct.pack_into('<I', d, 24, SHADERS + len(body))
        struct.pack_into('<2I', d, VREC + 48, at - VD, nv)
        struct.pack_into('<2I', d, MH + 96, meshes - MH, 4096)
        self.assertEqual(self.both([(20000.0, 0.0, 30000.0, 10000.0)], bytes(d)),
                         'the environment model has more meshes like the sea than this build looks through')

    def test_hostile_chunks(self):
        # random words of the model header, the buffer records and the vertices overwritten: both twins say the same
        r, refused = random.Random(11), 0
        spots = list(range(0, 32, 4)) + list(range(MH, MESHES + 192, 4)) + list(range(VD, IREC + 100, 4)) * 2
        for _ in range(300):
            s = bytearray(SEA)
            for _ in range(r.randint(1, 3)):
                at = r.choice(spots) if r.random() < 0.9 else r.randrange(len(s) // 4) * 4
                struct.pack_into('<I', s, at, r.choice([0, 1, 2, 3, 0xffff, 0x7fffffff, 0xffffffff, 0x80000000, 4096, 8192,
                                                        len(s), len(s) - 4, r.randrange(len(s))]))
            refused += isinstance(self.both([(20000.0, 0.0, 30000.0, 10000.0)], bytes(s)), str)
        self.assertGreater(refused, 30)
        self.assertLess(refused, 300)


if __name__ == '__main__':
    unittest.main()
