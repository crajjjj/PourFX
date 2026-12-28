# Draws the frames the fluid test posed, with the shipped meshes: the NIFs are read back
# from dist\ and skinned by the bone poses the plugin would set. It checks the look of
# the shapes, not the game's lighting.
#
#   xmake run fluidtest <folder>          writes <folder>\*.pose
#   python tools/preview.py <folder>      writes <folder>\preview.png     (needs numpy and pillow)

import glob
import math
import os
import struct
import sys
from concurrent.futures import ProcessPoolExecutor

import numpy as np
from PIL import Image, ImageDraw

MESHES = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'dist', 'meshes', 'PourFX')
IMAGES = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'dist', 'textures', 'PourFX')
WIDTH, HEIGHT, SCALE = 330, 560, 2
OPACITY = {'water': 0.45, 'ale': 0.75, 'wine': 0.92, 'milk': 0.97, 'honey': 0.88, 'blood': 0.95, 'oil': 0.95,
           'diluted_milk': 0.62, 'diluted_milk_yellow': 0.62, 'diluted_milk_green': 0.62}


class Nif:
    # just enough of the format for the meshes make_meshes.py writes
    def __init__(self, path):
        data = open(path, 'rb').read()
        at = data.index(b'\n') + 1 + 4 + 1 + 4
        blocks, = struct.unpack_from('<I', data, at)
        at += 8
        for _ in range(3):
            at += 1 + data[at]
        types, = struct.unpack_from('<H', data, at)
        at += 2
        names = []
        for _ in range(types):
            size, = struct.unpack_from('<I', data, at)
            names.append(data[at + 4:at + 4 + size].decode())
            at += 4 + size
        kinds = [names[k] for k in struct.unpack_from('<%dH' % blocks, data, at)]
        at += 2 * blocks
        sizes = struct.unpack_from('<%dI' % blocks, data, at)
        at += 4 * blocks
        strings, _ = struct.unpack_from('<II', data, at)
        at += 8
        for _ in range(strings):
            size, = struct.unpack_from('<I', data, at)
            at += 4 + size
        at += 4
        body = {}
        for kind, size in zip(kinds, sizes):
            body[kind] = data[at:at + size]
            at += size
        assert len(data) - at == 8, 'footer expected after the last block'
        skin = body['NiSkinData']
        bones, = struct.unpack_from('<I', skin, 52)
        at, self.offset = 57, []
        for _ in range(bones):
            self.offset.append(struct.unpack_from('<3f', skin, at + 36))
            count, = struct.unpack_from('<H', skin, at + 68)
            at += 70 + 6 * count
        assert at == len(skin)
        part = body['NiSkinPartition']
        size, stride = struct.unpack_from('<II', part, 4)
        raw = np.frombuffer(part, np.uint8, size, 20).reshape(-1, stride)
        self.position = raw[:, 0:12].copy().view('<f4')
        self.uv = raw[:, 16:20].copy().view('<f2').astype(float)
        self.normal = raw[:, 20:23].astype(float) / 127.5 - 1.0
        self.bone = raw[:, 36].astype(int)
        at = 20 + size
        verts, tris, partition_bones, _, _ = struct.unpack_from('<5H', part, at)
        assert verts == len(raw) and partition_bones == bones <= 80
        at += 10 + 2 * bones + 1 + 2 * verts + 1 + 16 * verts + 1
        self.triangles = np.frombuffer(part, '<u2', tris * 3, at).reshape(-1, 3).astype(int)
        self.offset = np.array(self.offset)

    def posed(self, bones):
        local = self.position + self.offset[self.bone]
        pose = bones[self.bone]
        axes = pose[:, 3:12].reshape(-1, 3, 3)  # rows are the frame's x, y and z
        points = pose[:, :3] + np.einsum('ij,ijk->ik', local * pose[:, 12:13], axes)
        return points, np.einsum('ij,ijk->ik', self.normal, axes)


def texture(name):
    data = open(os.path.join(IMAGES, name + '.dds'), 'rb').read()
    height, width = struct.unpack_from('<II', data, 12)
    return np.frombuffer(data, np.uint8, width * height * 4, 128).reshape(height, width, 4)[:, :, [2, 1, 0, 3]] / 255.0


EYE, AIM = np.array([2.3, -0.75, 1.25]), np.array([0.0, 0.22, 0.47])
FORWARD = (AIM - EYE) / np.linalg.norm(AIM - EYE)
RIGHT = np.cross(FORWARD, [0, 0, 1.0])
RIGHT /= np.linalg.norm(RIGHT)
UP = np.cross(RIGHT, FORWARD)
FOCAL = 1.72 * HEIGHT * SCALE
LIGHT = np.array([0.45, -0.55, 0.75]) / np.linalg.norm([0.45, -0.55, 0.75])


def project(points):
    d = points - EYE
    depth = d @ FORWARD
    return np.stack([WIDTH * SCALE / 2 + FOCAL * (d @ RIGHT) / depth, HEIGHT * SCALE / 2 - FOCAL * (d @ UP) / depth, depth], 1)


def draw(image, zbuffer, points, normals, uv, triangles, shade, write):
    screen = project(points)
    for triangle in triangles:
        (x0, y0, z0), (x1, y1, z1), (x2, y2, z2) = screen[triangle]
        area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0)
        if area >= -1e-9:  # back faces, as the game culls them (the screen's y points down)
            continue
        left, right = max(int(min(x0, x1, x2)), 0), min(int(max(x0, x1, x2)) + 2, image.shape[1])
        top, bottom = max(int(min(y0, y1, y2)), 0), min(int(max(y0, y1, y2)) + 2, image.shape[0])
        if left >= right or top >= bottom:
            continue
        gx, gy = np.meshgrid(np.arange(left, right) + 0.5, np.arange(top, bottom) + 0.5)
        a = ((x1 - gx) * (y2 - gy) - (x2 - gx) * (y1 - gy)) / area
        b = ((x2 - gx) * (y0 - gy) - (x0 - gx) * (y2 - gy)) / area
        c = 1.0 - a - b
        z = a * z0 + b * z1 + c * z2
        tile = zbuffer[top:bottom, left:right]
        inside = (a >= 0) & (b >= 0) & (c >= 0) & (z < tile - 1e-5)
        if not inside.any():
            continue
        weight = np.stack([a[inside], b[inside], c[inside]], 1)
        colour, alpha = shade(weight @ normals[triangle], weight @ uv[triangle], weight @ points[triangle])
        block = image[top:bottom, left:right]
        block[inside] = block[inside] * (1 - alpha[:, None]) + colour * alpha[:, None]
        if write:
            tile[inside] = z[inside]


def liquid(name, kind):
    base = texture(name + ('_puddle' if kind == 'puddle' else ''))

    def shade(normal, uv, point):
        n = normal / np.linalg.norm(normal, axis=1, keepdims=True)
        view = EYE - point
        view /= np.linalg.norm(view, axis=1, keepdims=True)
        texel = base[np.clip((uv[:, 1] % 1.0001 * base.shape[0]).astype(int), 0, base.shape[0] - 1),
                     np.clip((uv[:, 0] % 1.0001 * base.shape[1]).astype(int), 0, base.shape[1] - 1)]
        half = view + LIGHT
        half /= np.linalg.norm(half, axis=1, keepdims=True)
        rim = (1 - np.clip((n * view).sum(1), 0, 1)) ** 3
        light = 0.45 + 0.6 * np.clip(n @ LIGHT, 0, 1)
        shine = np.clip((n * half).sum(1), 0, 1) ** 60
        colour = texel[:, :3] * light[:, None] + shine[:, None] * 0.8 + rim[:, None] * 0.25
        return np.clip(colour, 0, 1), np.clip(OPACITY.get(name, 0.8) + 0.35 * rim + shine * 0.5, 0, 1) * texel[:, 3]
    return shade


def plain(colour, tiles=False):
    def shade(normal, _, point):
        n = normal / np.linalg.norm(normal, axis=1, keepdims=True)
        light = 0.5 + 0.5 * np.clip(n @ LIGHT, 0, 1)
        if tiles:
            light *= np.where((np.floor(point[:, 0] / 0.25) + np.floor(point[:, 1] / 0.25)) % 2 > 0, 1.0, 0.88)
        return np.array(colour) * light[:, None], np.ones(len(n))
    return shade


def slab(low, high):
    # top and the two sides the camera sees
    (x0, y0, z0), (x1, y1, z1) = low, high
    faces = [([(x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)], (0, 0, 1)),
             ([(x1, y0, z0), (x1, y1, z0), (x1, y1, z1), (x1, y0, z1)], (1, 0, 0)),
             ([(x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1)], (0, -1, 0))]
    points = np.array([p for face, _ in faces for p in face], float)
    normals = np.array([n for _, n in faces for _ in range(4)], float)
    return points, normals, np.array([(4 * f + a, 4 * f + b, 4 * f + c) for f in range(3) for a, b, c in ((0, 1, 2), (0, 2, 3))])


def jug(mouth):
    # a pitcher tipped over, its lip at the mouth
    profile = [(0.0, -0.30), (0.055, -0.30), (0.075, -0.22), (0.07, -0.12), (0.045, -0.05), (0.052, 0.0), (0.0, -0.01)]
    tilt = math.radians(100)
    points, triangles, sides = [], [], 20
    for r, h in profile:
        for j in range(sides):
            a = 2 * math.pi * j / sides
            x, y, z = r * math.cos(a), r * math.sin(a), h
            y, z = y * math.cos(tilt) + z * math.sin(tilt), -y * math.sin(tilt) + z * math.cos(tilt)
            points.append((x, y, z + 0.045))
    for i in range(len(profile) - 1):
        for j in range(sides):
            a, b = i * sides + j, i * sides + (j + 1) % sides
            triangles += [(a, b, a + sides), (b, b + sides, a + sides)]
    points = np.array(points) + mouth - [0, 0.005, 0]
    triangles = np.array(triangles)
    normals = np.zeros_like(points)
    for t in triangles:
        normals[t] += np.cross(points[t[1]] - points[t[0]], points[t[2]] - points[t[0]])
    normals[np.linalg.norm(normals, axis=1) < 1e-9] = (0, 0, 1)
    return points, normals, triangles


def render(path):
    lines = open(path).read().split('\n')
    name = lines[0].split()[1]
    mouth = np.array([float(v) for v in lines[1].split()[1:4]])
    parts, at = [], 2
    while at < len(lines) and lines[at].startswith('mesh'):
        _, kind, count = lines[at].split()
        parts.append((kind, np.array([[float(v) for v in line.split()] for line in lines[at + 1:at + 1 + int(count)]])))
        at += 1 + int(count)
    image = np.empty((HEIGHT * SCALE, WIDTH * SCALE, 3))
    image[:] = np.linspace(0.30, 0.18, HEIGHT * SCALE)[:, None, None] * np.array([0.9, 0.95, 1.1])
    zbuffer = np.full(image.shape[:2], 1e9)
    solids = [(slab((-1.2, -0.9, -0.05), (1.0, 1.6, 0.0)), plain((0.42, 0.38, 0.34), True)), (jug(mouth), plain((0.60, 0.36, 0.24)))]
    if 'table' in path:
        solids.append((slab((-0.6, -0.7, 0.46), (0.6, 0.2, 0.5)), plain((0.46, 0.32, 0.2))))
    for (points, normals, triangles), shade in solids:
        draw(image, zbuffer, points, normals, np.zeros((len(points), 2)), triangles, shade, True)
    for kind, bones in sorted(parts, key=lambda p: ('puddle', 'stream', 'drops').index(p[0])):
        nif = Nif(os.path.join(MESHES, '%s_%s.nif' % (name, kind)))
        points, normals = nif.posed(bones)
        draw(image, zbuffer, points, normals, nif.uv, nif.triangles, liquid(name, kind), OPACITY.get(name, 0.8) >= 0.85)
    picture = Image.fromarray((np.clip(image, 0, 1) * 255).astype(np.uint8)).resize((WIDTH, HEIGHT), Image.LANCZOS)
    ImageDraw.Draw(picture).text((8, 8), os.path.basename(path)[2:-5] + ' - ' + name, fill=(255, 255, 255))
    return picture


def main():
    paths = sorted(glob.glob(os.path.join(sys.argv[1], '*.pose')))
    with ProcessPoolExecutor(min(4, len(paths))) as pool:  # a frame a process
        frames = list(pool.map(render, paths))
    rows = (len(frames) + 3) // 4
    sheet = Image.new('RGB', (WIDTH * 4, HEIGHT * rows))
    for i, frame in enumerate(frames):
        sheet.paste(frame, (WIDTH * (i % 4), HEIGHT * (i // 4)))
    sheet.save(os.path.join(sys.argv[1], 'preview.png'))


if __name__ == '__main__':
    main()
