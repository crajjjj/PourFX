# Writes PourFX's meshes and textures into dist\meshes\PourFX and dist\textures\PourFX,
# three meshes a liquid:
#
#   <liquid>_stream.nif  the tube, bones Tube00..31, mouth first
#   <liquid>_drops.nif   32 drops in one mesh (one draw call), bones Drop00..63, a pair
#                        a drop, one for each half, so a falling drop can be drawn long
#   <liquid>_puddle.nif  the pool, bones Pool00..36: centre, a ring of 12, an edge of 24
#
# Bone names and counts are shared with src/fluid/Pose.h: change both sides together.
#
#   python tools/make_meshes.py                       the shipped liquids
#   python tools/make_meshes.py potion 120 30 160 0.8 one more: name, red, green, blue, opacity
#
# A new one then needs its [liquid.potion] table in PourFX.toml or PourFX_User.toml.

import math
import os
import random
import sys

from nifkit import (ALPHA_BLEND, SLSF1_ENVIRONMENT_MAPPING, SLSF1_RECEIVE_SHADOWS, SLSF1_SKINNED, SLSF1_SPECULAR,
                    SLSF1_ZBUFFER_TEST, SLSF2_ENVMAP_LIGHT_FADE, SLSF2_ZBUFFER_WRITE, TEXTURE_DIR, build_skinned_nif, dds_bgra, f32,
                    i32, u32, unit_byte)

TUBE_BONES = 32
TUBE_SIDES = 10
TUBE_REPEAT = 3.0  # surface pattern repeats along a stream; Pours.cpp kTubeRepeat
DROPS = 32
DROP_SIDES = 8
POOL_SPOKES = 12
POOL_RIM = POOL_SPOKES * 2
POOL_RING = 0.55

CUBEMAP = 'textures\\cubemaps\\chrome_e.dds'  # vanilla

# colour, opacity. The game sets opacity, shine, gloss and reflection from PourFX.toml
# at run time; these only make the meshes read right in a NIF viewer.
LIQUIDS = {
    'water': ((206, 220, 228), 0.30),
    'ale': ((186, 112, 30), 0.72),
    'wine': ((96, 10, 24), 0.90),
    'milk': ((242, 238, 228), 0.97),
    'honey': ((222, 146, 24), 0.86),
    'blood': ((78, 3, 4), 0.95),
    'oil': ((20, 15, 12), 0.95),
    'diluted_milk': ((222, 226, 229), 0.62),
    'diluted_milk_yellow': ((228, 221, 178), 0.62),
    'diluted_milk_green': ((205, 222, 184), 0.62),
}


def normalize(p):
    length = math.sqrt(sum(v * v for v in p)) or 1.0
    return tuple(v / length for v in p)


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def facing(verts, tris):
    # wind every triangle so that it faces the way its vertex normals point
    out = []
    for a, b, c in tris:
        pa, pb, pc = verts[a][0], verts[b][0], verts[c][0]
        n = cross([pb[k] - pa[k] for k in range(3)], [pc[k] - pa[k] for k in range(3)])
        m = [verts[a][2][k] + verts[b][2][k] + verts[c][2][k] for k in range(3)]
        out.append((a, b, c) if sum(n[k] * m[k] for k in range(3)) >= 0 else (a, c, b))
    return out


def shader_of(opacity):
    def shader(texset):
        flags1 = SLSF1_SPECULAR | SLSF1_SKINNED | SLSF1_RECEIVE_SHADOWS | SLSF1_ENVIRONMENT_MAPPING | SLSF1_ZBUFFER_TEST
        # Only a liquid you cannot see through writes depth; a clear one would cut holes
        # into whatever clear thing is drawn after it.
        flags2 = SLSF2_ENVMAP_LIGHT_FADE | (SLSF2_ZBUFFER_WRITE if opacity >= 0.85 else 0)
        out = u32(1) + i32(-1) + u32(0) + i32(-1) + u32(flags1) + u32(flags2)  # shader type 1 = environment map
        out += f32(0.0, 0.0) + f32(1.0, 1.0) + i32(texset)
        out += f32(0.0, 0.0, 0.0) + f32(1.0)  # no light of its own
        out += u32(3)
        out += f32(opacity) + f32(0.0) + f32(200.0)
        out += f32(1.0, 1.0, 1.0) + f32(1.5)
        out += f32(0.3) + f32(2.0)
        out += f32(0.5)  # environment map scale
        return out
    return shader


def textures(diffuse, normal):
    # slots: 0 diffuse, 1 normal (alpha = specular mask), 4 cube map, 5 environment mask
    return [TEXTURE_DIR + diffuse, TEXTURE_DIR + normal, '', '', CUBEMAP, TEXTURE_DIR + 'mask.dds']


def tube():
    verts, tris = [], []
    for i in range(TUBE_BONES):
        v = TUBE_REPEAT * i / (TUBE_BONES - 1)
        for j in range(TUBE_SIDES + 1):
            a = 2 * math.pi * j / TUBE_SIDES
            c, s = math.cos(a), math.sin(a)
            verts.append(((c, float(i), s), (j / TUBE_SIDES, v), (c, 0.0, s), (-s, 0.0, c), (0.0, 1.0, 0.0), i))
    ring = TUBE_SIDES + 1
    for i in range(TUBE_BONES - 1):
        for j in range(TUBE_SIDES):
            a = i * ring + j
            tris += [(a, a + 1, a + ring), (a + 1, a + ring + 1, a + ring)]
    for i, ny in ((0, -1.0), (TUBE_BONES - 1, 1.0)):
        cap = len(verts)
        verts.append(((0.0, i + 0.3 * ny, 0.0), (0.5, TUBE_REPEAT * i / (TUBE_BONES - 1)), (0.0, ny, 0.0), (1.0, 0.0, 0.0), (0.0, 0.0, 1.0), i))
        tris += [(cap, i * ring + j, i * ring + j + 1) for j in range(TUBE_SIDES)]
    return verts, facing(verts, tris)


def drops():
    verts, tris, offsets = [], [], []
    rings = (0.0, math.pi / 4)  # latitudes of a half: its equator and one more, then the pole
    for d in range(DROPS):
        x0 = 3.0 * d
        equators = []
        for half, sign in ((0, -1.0), (1, 1.0)):  # the first bone trails, the second leads
            bone = d * 2 + half
            offsets.append((x0, 0.0, 0.0))
            starts = []
            for latitude in rings:
                starts.append(len(verts))
                for j in range(DROP_SIDES + 1):
                    a = 2 * math.pi * j / DROP_SIDES
                    n = (math.cos(latitude) * math.cos(a), sign * math.sin(latitude), math.cos(latitude) * math.sin(a))
                    t = (-math.sin(a), 0.0, math.cos(a))
                    uv = (j / DROP_SIDES, 0.5 + sign * latitude / math.pi)
                    verts.append(((x0 + n[0], n[1], n[2]), uv, n, t, normalize(cross(n, t)), bone))
            pole = len(verts)
            verts.append(((x0, sign, 0.0), (0.5, 0.5 + sign * 0.5), (0.0, sign, 0.0), (1.0, 0.0, 0.0), (0.0, 0.0, 1.0), bone))
            for j in range(DROP_SIDES):
                a, b = starts[0] + j, starts[1] + j
                tris += [(a, a + 1, b), (a + 1, b + 1, b), (b, b + 1, pole)]
            equators.append(starts[0])
        # the belt between the halves has no width at rest, so it is wound by hand
        for j in range(DROP_SIDES):
            a, b = equators[0] + j, equators[1] + j
            tris += [('belt', a, b, a + 1), ('belt', a + 1, b, b + 1)]
    plain = facing(verts, [t for t in tris if t[0] != 'belt'])
    return verts, plain + [t[1:] for t in tris if t[0] == 'belt'], offsets


def puddle():
    verts = [((0.0, 0.0, 0.0), (0.5, 0.5), (0.0, 0.0, 1.0), (1.0, 0.0, 0.0), (0.0, 1.0, 0.0), 0)]
    tris = []

    def point(radius, turn, lean, bone):
        c, s = math.cos(2 * math.pi * turn), math.sin(2 * math.pi * turn)
        n = normalize((c * lean, s * lean, 1.0))  # the edge rounds off
        t = normalize((1.0 - n[0] * n[0], -n[0] * n[1], -n[0] * n[2]))
        verts.append(((radius * c, radius * s, 0.0), (0.5 + 0.5 * radius * c, 0.5 + 0.5 * radius * s), n, t, normalize(cross(n, t)), bone))

    for i in range(POOL_SPOKES):
        point(POOL_RING, i / POOL_SPOKES, 0.06, 1 + i)
    for i in range(POOL_RIM):
        point(1.0, i / POOL_RIM, 0.8, 1 + POOL_SPOKES + i)
    for i in range(POOL_SPOKES):
        a, b = 1 + i, 1 + (i + 1) % POOL_SPOKES
        r = [1 + POOL_SPOKES + (2 * i + k) % POOL_RIM for k in range(3)]
        tris += [(0, a, b), (a, r[0], r[1]), (a, r[1], b), (b, r[1], r[2])]
    return verts, facing(verts, tris)


def waves(width, height, along, across, strength, seed):
    # A tiling ripple normal map. along and across bound the waves per tile down and
    # around the stream; its alpha is the specular mask, so highlights break up.
    rng = random.Random(seed)
    parts = [(rng.randint(*across) * rng.choice((-1, 1)), rng.randint(*along), rng.uniform(0, 2 * math.pi), rng.uniform(0.4, 1.0)) for _ in range(14)]
    field = []
    for y in range(height):
        row = []
        for x in range(width):
            h = du = dv = 0.0
            for fu, fv, phase, amp in parts:
                angle = 2 * math.pi * (fu * x / width + fv * y / height) + phase
                h += amp * math.sin(angle)
                du += amp * fu * math.cos(angle)
                dv += amp * fv * math.cos(angle)
            row.append((h, du, dv))
        field.append(row)
    slope = max(math.hypot(du, dv) for row in field for _, du, dv in row)
    low = min(h for row in field for h, _, _ in row)
    high = max(h for row in field for h, _, _ in row)

    def pixel(x, y):
        h, du, dv = field[y][x]
        nx, ny = -strength * du / slope, -strength * dv / slope
        nz = math.sqrt(max(1.0 - nx * nx - ny * ny, 0.0))
        return (unit_byte(nx), unit_byte(ny), unit_byte(nz), int(140 + 115 * (h - low) / (high - low)))
    return pixel


def pool_alpha(x, y, size):
    # solid to nine tenths of the radius, then a soft edge
    r = math.hypot((x + 0.5) / size - 0.5, (y + 0.5) / size - 0.5) * 2.0
    t = max(0.0, min(1.0, (1.0 - r) / 0.12))
    return int(round(255 * t * t * (3 - 2 * t)))


def write(path, data):
    with open(path, 'wb') as file:
        file.write(data)


def main():
    liquids = dict(LIQUIDS)
    if len(sys.argv) == 6:
        liquids = {sys.argv[1].lower(): (tuple(int(v) for v in sys.argv[2:5]), float(sys.argv[5]))}
    elif len(sys.argv) != 1:
        sys.exit('usage: make_meshes.py [name red green blue opacity]')
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'dist')
    meshes = os.path.join(root, 'meshes', 'PourFX')
    images = os.path.join(root, 'textures', 'PourFX')
    os.makedirs(meshes, exist_ok=True)
    os.makedirs(images, exist_ok=True)

    tube_verts, tube_tris = tube()
    drop_verts, drop_tris, drop_offsets = drops()
    pool_verts, pool_tris = puddle()
    pool_offsets = [v[0] for v in pool_verts]
    length = TUBE_BONES - 1
    for name, (colour, opacity) in liquids.items():
        shader = shader_of(opacity)
        body = textures(name + '.dds', 'stream_n.dds')
        pool = textures(name + '_puddle.dds', 'puddle_n.dds')
        built = {
            'stream': build_skinned_nif('PourStream', ['Tube%02d' % i for i in range(TUBE_BONES)], [(0.0, float(i), 0.0) for i in range(TUBE_BONES)],
                                        'PourShape', tube_verts, tube_tris, (0.0, length / 2, 0.0, length / 2 + 1.5), 1.5, shader, body, ALPHA_BLEND),
            'drops': build_skinned_nif('PourDrops', ['Drop%02d' % i for i in range(DROPS * 2)], drop_offsets, 'PourShape', drop_verts, drop_tris,
                                       (1.5 * (DROPS - 1), 0.0, 0.0, 1.5 * DROPS), 1.0, shader, body, ALPHA_BLEND),
            'puddle': build_skinned_nif('PourPuddle', ['Pool%02d' % i for i in range(len(pool_verts))], pool_offsets, 'PourShape', pool_verts,
                                        pool_tris, (0.0, 0.0, 0.0, 1.0), 0.5, shader, pool, ALPHA_BLEND),
        }
        for kind, (data, verts, tris) in built.items():
            write(os.path.join(meshes, '%s_%s.nif' % (name, kind)), data)
            print('%s_%s.nif: %d vertices, %d triangles, %d bytes' % (name, kind, verts, tris, len(data)))
        r, g, b = colour
        write(os.path.join(images, name + '.dds'), dds_bgra(8, 8, lambda x, y: (r, g, b, 255)))
        write(os.path.join(images, name + '_puddle.dds'), dds_bgra(128, 128, lambda x, y: (r, g, b, pool_alpha(x, y, 128))))
    # Along a stream the ripples are drawn out lengthwise; on a puddle they go every way.
    write(os.path.join(images, 'stream_n.dds'), dds_bgra(64, 128, waves(64, 128, (0, 3), (1, 4), 0.45, 7), normal=True))
    write(os.path.join(images, 'puddle_n.dds'), dds_bgra(128, 128, waves(128, 128, (-3, 3), (1, 3), 0.12, 11), normal=True))
    write(os.path.join(images, 'mask.dds'), dds_bgra(4, 4, lambda x, y: (255, 255, 255, 255)))


if __name__ == '__main__':
    main()
