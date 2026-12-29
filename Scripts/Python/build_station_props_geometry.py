#!/usr/bin/env python3
"""Build the station furniture props as source GLBs with a shared painted atlas.

The station needs everyday dressing (lockers, crates, terminals, tables, chairs and so
on) for its rooms and corridors. This script writes small, game-ready meshes at true
metre scale with one 1024 px atlas (4 x 4 tileable material roles) embedded in each
GLB. The importer then turns them into /Game/Environment/Props/SM_Env_Prop_<Name>
assets with MI_SM_Env_Prop_<Name> material instances, the same way the station kit
modules are built.

Run with Unreal's bundled Python (standard library only):
  Engine/Binaries/ThirdParty/Python3/Win64/python.exe Scripts/Python/build_station_props_geometry.py
Then import the new props:
  UnrealEditor-Cmd.exe <project>.uproject -run=pythonscript -script="Scripts/Python/import_assets.py --replace --only prop_locker,prop_crate,..."
"""

import json
import math
import struct
import sys
import zlib
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parents[2]
OUTPUT_DIR = PROJECT_ROOT / "Saved" / "AssetGen" / "props"

# Atlas layout: 4 x 4 cells, each cell is one tileable material role.
ATLAS_SIZE = 1024
ATLAS_CELLS = 4
CELL = ATLAS_SIZE // ATLAS_CELLS
SCALE = CELL / 128.0

ROLE_CELLS = {
    "steel": 0,
    "steel_dark": 1,
    "rust": 2,
    "rust_dark": 3,
    "grime": 4,
    "hazard": 5,
    "orange": 6,
    "red": 7,
    "green": 8,
    "screen_blue": 9,
    "screen_green": 10,
    "fabric": 11,
    "desk": 12,
    "white": 13,
    "black": 14,
    "glass": 15,
}

# One atlas cell tiles every 0.6 m so the small props keep a crisp surface.
TILE_METERS = 0.6
UV_PAD = 2.0 / ATLAS_SIZE


def clamp(value):
    return 0 if value < 0 else (255 if value > 255 else int(value))


def noise(lx, ly, seed):
    value = (lx * 374761393 + ly * 668265263 + seed * 982451653) & 0xFFFFFFFF
    value ^= value >> 13
    value = (value * 1274126177) & 0xFFFFFFFF
    value ^= value >> 16
    return (value % 21) - 10


def cell_pixel(cell, lx, ly, seed):
    s = SCALE
    edge = min(lx, ly, CELL - 1 - lx, CELL - 1 - ly)
    u = lx / float(CELL - 1)
    v = ly / float(CELL - 1)
    n = noise(lx, ly, seed)
    r = g = b = 0

    if cell == 0:  # brushed steel panel
        r, g, b = 104, 108, 112
        if edge < 4 * s:
            r, g, b = 34, 38, 42
        elif edge < 7 * s:
            r, g, b = 82, 86, 92
        streak = noise(lx // 3, ly, seed + 5)
        r += streak // 3
        g += streak // 3
        b += streak // 3
        for px, py in ((16 * s, 16 * s), (CELL - 1 - 16 * s, 16 * s),
                       (16 * s, CELL - 1 - 16 * s), (CELL - 1 - 16 * s, CELL - 1 - 16 * s)):
            if abs(lx - px) <= 2 * s and abs(ly - py) <= 2 * s:
                r, g, b = 46, 50, 56
        r += n // 4
        g += n // 4
        b += n // 4
    elif cell == 1:  # dark ribbed metal
        r, g, b = 52, 56, 62
        rib = int(9 * math.sin(u * math.pi * 10.0))
        r += rib
        g += rib
        b += rib
        if edge < 4 * s:
            r, g, b = 22, 24, 28
        elif edge < 7 * s:
            r, g, b = 40, 44, 50
        r += n // 2
        g += n // 2
        b += n // 2
    elif cell == 2:  # mottled rust
        patch = noise(lx // 4, ly // 4, seed + 11)
        r, g, b = 152 + patch * 2, 82 + patch, 38 + patch // 2
        if edge < 5 * s:
            r, g, b = 76, 40, 20
        if noise(lx, ly, seed + 31) > 6:
            r, g, b = 196, 104, 44
        elif noise(lx, ly, seed + 47) < -6:
            r, g, b = 70, 42, 26
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 3:  # dark rust and oil
        patch = noise(lx // 5, ly // 5, seed + 19)
        r, g, b = 92 + patch * 2, 50 + patch, 30 + patch // 2
        if edge < 5 * s:
            r, g, b = 40, 24, 16
        if noise(lx, ly, seed + 53) > 7:
            r, g, b = 128, 66, 30
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 4:  # grime and dirt
        patch = noise(lx // 6, ly // 6, seed + 23)
        r, g, b = 52 + patch * 2, 50 + patch * 2, 38 + patch
        if noise(lx, ly, seed + 59) > 6:
            r, g, b = 82, 74, 52
        elif noise(lx, ly, seed + 61) < -6:
            r, g, b = 26, 26, 20
        if edge < 4 * s:
            r, g, b = 20, 20, 16
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 5:  # hazard stripes
        if ((lx + ly) // int(16 * s)) % 2 == 0:
            r, g, b = 226, 176, 34
        else:
            r, g, b = 26, 26, 28
        if edge < 3 * s:
            r, g, b = 18, 18, 20
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 6:  # worn orange paint
        r, g, b = 190, 100, 34
        if edge < 4 * s:
            r, g, b = 70, 34, 12
        elif edge < 7 * s:
            r, g, b = 150, 76, 24
        if noise(lx, ly, seed + 71) > 7 or noise(lx // 3, ly, seed + 73) < -7:
            r, g, b = 92, 60, 40
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 7:  # scuffed red paint
        r, g, b = 156, 34, 30
        if edge < 4 * s:
            r, g, b = 60, 16, 14
        elif edge < 7 * s:
            r, g, b = 124, 26, 24
        if noise(lx, ly, seed + 79) > 8:
            r, g, b = 96, 58, 48
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 8:  # olive crate paint
        r, g, b = 78, 88, 52
        if edge < 4 * s:
            r, g, b = 30, 34, 20
        elif edge < 7 * s:
            r, g, b = 58, 68, 40
        if noise(lx, ly, seed + 83) > 7:
            r, g, b = 104, 92, 54
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 9:  # blue computer screen
        r, g, b = 8, 18, 30
        if edge < 5 * s:
            r, g, b = 30, 36, 44
        elif 0.12 < u < 0.88 and 0.16 < v < 0.80:
            r, g, b = 18, 58, 88
            row = int((v - 0.16) * 14)
            if row % 3 == 0 and noise(lx // 2, ly // 2, seed + 89) > 0:
                r, g, b = 80, 196, 232
            elif 0.20 < u < 0.42 and 0.24 < v < 0.44:
                r, g, b = 52, 156, 200
            elif 0.52 < u < 0.84 and 0.52 < v < 0.74:
                r, g, b = 34, 118, 164
        r += n // 5
        g += n // 5
        b += n // 5
    elif cell == 10:  # green terminal text screen
        r, g, b = 6, 16, 10
        if edge < 5 * s:
            r, g, b = 28, 34, 30
        elif 0.12 < u < 0.88 and 0.14 < v < 0.84:
            r, g, b = 10, 42, 20
            row = int((v - 0.14) * 18)
            column = noise(row, int(u * 40), seed + 97)
            if column > -2 and (lx * 7 + ly * 3) % 5 < 2:
                r, g, b = 70, 214, 100
            if 0.70 < u < 0.86 and 0.16 < v < 0.96:
                r, g, b = 18, 86, 40
        r += n // 5
        g += n // 5
        b += n // 5
    elif cell == 11:  # seat fabric
        r, g, b = 54, 56, 50
        weave = (lx // int(3 * s) + ly // int(3 * s)) % 2
        r += weave * 8
        g += weave * 8
        b += weave * 6
        if edge < 5 * s:
            r, g, b = 24, 26, 22
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 12:  # laminate table top
        r, g, b = 132, 114, 90
        grain = noise(lx // 8, ly, seed + 101) + noise(lx // 3, ly // 2, seed + 103)
        r += grain
        g += grain
        b += grain // 2
        if edge < 4 * s:
            r, g, b = 62, 54, 42
        elif abs(v - 0.5) < 0.010:
            r, g, b = 92, 80, 62
        if noise(lx, ly, seed + 107) > 8:
            r, g, b = 96, 78, 58
    elif cell == 13:  # clean white panel with grime edges
        r, g, b = 190, 192, 188
        if edge < 4 * s:
            r, g, b = 110, 112, 110
        elif edge < 10 * s:
            r, g, b = 160, 160, 154
        if noise(lx // 5, ly // 5, seed + 109) < -5 and edge < 22 * s:
            r, g, b = 118, 112, 98
        r += n // 4
        g += n // 4
        b += n // 4
    elif cell == 14:  # black plastic and rubber
        r, g, b = 26, 26, 28
        if edge < 4 * s:
            r, g, b = 12, 12, 14
        r += n
        g += n
        b += n
    elif cell == 15:  # dark glass
        r, g, b = 22, 46, 54
        if 0.18 < (u + v) < 0.30 or 0.62 < (u + v) < 0.68:
            r, g, b = 66, 108, 118
        if edge < 4 * s:
            r, g, b = 12, 22, 26
        r += n // 3
        g += n // 3
        b += n // 3
    return clamp(r), clamp(g), clamp(b)


def build_atlas_png(seed=29):
    rows = []
    for y in range(ATLAS_SIZE):
        cell_y = y // CELL
        ly = y % CELL
        row = bytearray(1 + ATLAS_SIZE * 3)
        row[0] = 0
        offset = 1
        for x in range(ATLAS_SIZE):
            cell_x = x // CELL
            lx = x % CELL
            cell = cell_y * ATLAS_CELLS + cell_x
            r, g, b = cell_pixel(cell, lx, ly, seed)
            row[offset] = r
            row[offset + 1] = g
            row[offset + 2] = b
            offset += 3
        rows.append(bytes(row))

    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data
                + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))

    header = struct.pack(">IIBBBBB", ATLAS_SIZE, ATLAS_SIZE, 8, 2, 0, 0, 0)
    compressed = zlib.compress(b"".join(rows), 6)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
            + chunk(b"IDAT", compressed) + chunk(b"IEND", b""))


class MeshBuilder:
    """glTF mesh builder. Units are metres, Y is up, +Z is the prop front."""

    def __init__(self):
        self.positions = []
        self.normals = []
        self.uvs = []
        self.indices = []

    def _vertex(self, position, normal, uv):
        index = len(self.positions)
        self.positions.append(position)
        self.normals.append(normal)
        self.uvs.append(uv)
        return index

    def _quad(self, points, normal, uvs):
        p0, p1, p2, p3 = points
        e1 = (p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2])
        e2 = (p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2])
        cross = (e1[1] * e2[2] - e1[2] * e2[1],
                 e1[2] * e2[0] - e1[0] * e2[2],
                 e1[0] * e2[1] - e1[1] * e2[0])
        if cross[0] * normal[0] + cross[1] * normal[1] + cross[2] * normal[2] < 0:
            points = (p0, p3, p2, p1)
            uvs = (uvs[0], uvs[3], uvs[2], uvs[1])
        base = len(self.positions)
        for point, uv in zip(points, uvs):
            self._vertex(point, normal, uv)
        self.indices.extend((base, base + 1, base + 2, base, base + 2, base + 3))

    def _triangle(self, points, normal, uvs):
        p0, p1, p2 = points
        e1 = (p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2])
        e2 = (p2[0] - p0[0], p2[1] - p0[1], p2[2] - p0[2])
        cross = (e1[1] * e2[2] - e1[2] * e2[1],
                 e1[2] * e2[0] - e1[0] * e2[2],
                 e1[0] * e2[1] - e1[1] * e2[0])
        if cross[0] * normal[0] + cross[1] * normal[1] + cross[2] * normal[2] < 0:
            points = (p0, p2, p1)
            uvs = (uvs[0], uvs[2], uvs[1])
        base = len(self.positions)
        for point, uv in zip(points, uvs):
            self._vertex(point, normal, uv)
        self.indices.extend((base, base + 1, base + 2))

    def _uv_rect(self, role):
        cell = ROLE_CELLS[role]
        cu = cell % ATLAS_CELLS
        cv = cell // ATLAS_CELLS
        u0 = cu / float(ATLAS_CELLS) + UV_PAD
        u1 = (cu + 1) / float(ATLAS_CELLS) - UV_PAD
        v0 = cv / float(ATLAS_CELLS) + UV_PAD
        v1 = (cv + 1) / float(ATLAS_CELLS) - UV_PAD
        return u0, u1, v0, v1

    def _tiled_face(self, p0, du, dv, normal, role):
        lu = math.sqrt(du[0] ** 2 + du[1] ** 2 + du[2] ** 2)
        lv = math.sqrt(dv[0] ** 2 + dv[1] ** 2 + dv[2] ** 2)
        if lu < 1e-6 or lv < 1e-6:
            return
        nu = max(1, int(math.ceil(lu / TILE_METERS - 1e-6)))
        nv = max(1, int(math.ceil(lv / TILE_METERS - 1e-6)))
        u0, u1, v0, v1 = self._uv_rect(role)
        for iu in range(nu):
            for iv in range(nv):
                a = tuple(p0[k] + du[k] * (iu / nu) + dv[k] * (iv / nv) for k in range(3))
                b = tuple(p0[k] + du[k] * ((iu + 1) / nu) + dv[k] * (iv / nv) for k in range(3))
                c = tuple(p0[k] + du[k] * ((iu + 1) / nu) + dv[k] * ((iv + 1) / nv) for k in range(3))
                d = tuple(p0[k] + du[k] * (iu / nu) + dv[k] * ((iv + 1) / nv) for k in range(3))
                self._quad((a, b, c, d), normal,
                           ((u0, v0), (u1, v0), (u1, v1), (u0, v1)))

    def box(self, x0, x1, y0, y1, z0, z1, role, face_roles=None):
        if x1 <= x0 or y1 <= y0 or z1 <= z0:
            return
        dx, dy, dz = x1 - x0, y1 - y0, z1 - z0
        roles = face_roles or {}
        faces = (
            ("+x", (x1, y0, z0), (0, dy, 0), (0, 0, dz), (1, 0, 0)),
            ("-x", (x0, y0, z0), (0, 0, dz), (0, dy, 0), (-1, 0, 0)),
            ("+y", (x0, y1, z0), (0, 0, dz), (dx, 0, 0), (0, 1, 0)),
            ("-y", (x0, y0, z0), (dx, 0, 0), (0, 0, dz), (0, -1, 0)),
            ("+z", (x0, y0, z1), (dx, 0, 0), (0, dy, 0), (0, 0, 1)),
            ("-z", (x0, y0, z0), (0, dy, 0), (dx, 0, 0), (0, 0, -1)),
        )
        for key, p0, du, dv, normal in faces:
            self._tiled_face(p0, du, dv, normal, roles.get(key, role))

    def front_box(self, cx, cy, width, height, z_back, depth, role):
        """Thin panel on the +Z (front) face centred on cx, cy."""
        self.box(cx - width * 0.5, cx + width * 0.5, cy - height * 0.5, cy + height * 0.5,
                 z_back, z_back + depth, role)

    def cyl(self, cx, cy, cz, radius, height, axis, role, segments=12):
        u0, u1, v0, v1 = self._uv_rect(role)
        half = height * 0.5
        ring_a = []
        ring_b = []
        normals = []
        for i in range(segments):
            angle = 2.0 * math.pi * i / segments
            ca = math.cos(angle)
            sa = math.sin(angle)
            if axis == "y":
                ring_a.append((cx + radius * ca, cy - half, cz + radius * sa))
                ring_b.append((cx + radius * ca, cy + half, cz + radius * sa))
                n = (ca, 0.0, sa)
            elif axis == "x":
                ring_a.append((cx - half, cy + radius * sa, cz + radius * ca))
                ring_b.append((cx + half, cy + radius * sa, cz + radius * ca))
                n = (0.0, sa, ca)
            else:
                ring_a.append((cx + radius * ca, cy + radius * sa, cz - half))
                ring_b.append((cx + radius * ca, cy + radius * sa, cz + half))
                n = (ca, sa, 0.0)
            normals.append(n)
        for i in range(segments):
            j = (i + 1) % segments
            n0 = normals[i]
            n1 = normals[j]
            normal = (n0[0] + n1[0], n0[1] + n1[1], n0[2] + n1[2])
            length = math.sqrt(sum(value * value for value in normal)) or 1.0
            normal = tuple(value / length for value in normal)
            uu0 = u0 + (u1 - u0) * (i / segments)
            uu1 = u0 + (u1 - u0) * ((i + 1) / segments)
            self._quad((ring_a[i], ring_a[j], ring_b[j], ring_b[i]), normal,
                       ((uu0, v0), (uu1, v0), (uu1, v1), (uu0, v1)))
        if axis == "y":
            cap_a = ((0, -1, 0), cy - half, ring_a)
            cap_b = ((0, 1, 0), cy + half, ring_b)
        elif axis == "x":
            cap_a = ((-1, 0, 0), cx - half, ring_a)
            cap_b = ((1, 0, 0), cx + half, ring_b)
        else:
            cap_a = ((0, 0, -1), cz - half, ring_a)
            cap_b = ((0, 0, 1), cz + half, ring_b)
        for cap_normal, plane, ring in (cap_a, cap_b):
            if axis == "y":
                center = (cx, plane, cz)
            elif axis == "x":
                center = (plane, cy, cz)
            else:
                center = (cx, cy, plane)
            center_uv = ((u0 + u1) * 0.5, (v0 + v1) * 0.5)
            for i in range(segments):
                j = (i + 1) % segments
                uv_i = (u0 + (u1 - u0) * i / segments, v1)
                uv_j = (u0 + (u1 - u0) * (i + 1) / segments, v0)
                self._triangle((center, ring[i], ring[j]), cap_normal,
                               (center_uv, uv_i, uv_j))


def add_legs(mb, xs, zs, y0, y1, size, role, foot_role=None):
    for x in xs:
        for z in zs:
            mb.box(x - size * 0.5, x + size * 0.5, y0, y1, z - size * 0.5, z + size * 0.5, role)
            if foot_role:
                mb.box(x - size * 0.6, x + size * 0.6, y0, y0 + 0.03, z - size * 0.6, z + size * 0.6,
                       foot_role)


def build_locker():
    mb = MeshBuilder()
    mb.box(-0.29, 0.29, 0.0, 0.08, -0.24, 0.22, "grime")
    mb.box(-0.28, 0.28, 0.08, 1.92, -0.22, 0.20, "steel_dark")
    mb.box(-0.30, 0.30, 1.92, 1.96, -0.25, 0.23, "steel")
    mb.front_box(-0.145, 1.0, 0.255, 1.76, 0.20, 0.02, "steel")
    mb.front_box(0.145, 1.0, 0.255, 1.76, 0.20, 0.02, "steel")
    mb.box(-0.02, 0.02, 0.10, 1.90, 0.185, 0.205, "black")
    for row in range(4):
        y = 1.70 + row * 0.045
        mb.front_box(0.14, y + 0.01, 0.18, 0.014, 0.22, 0.008, "black")
        mb.front_box(-0.14, y + 0.01, 0.18, 0.014, 0.22, 0.008, "black")
    mb.front_box(0.06, 1.12, 0.025, 0.26, 0.22, 0.03, "black")
    mb.front_box(0.18, 1.52, 0.12, 0.08, 0.22, 0.008, "hazard")
    mb.box(-0.30, -0.29, 0.05, 0.34, -0.24, 0.22, "rust_dark")
    mb.box(0.29, 0.30, 0.05, 0.34, -0.24, 0.22, "rust_dark")
    mb.front_box(-0.145, 0.22, 0.25, 0.14, 0.22, 0.006, "rust")
    return mb


def build_crate():
    mb = MeshBuilder()
    mb.box(-0.44, 0.44, 0.0, 0.06, -0.26, 0.26, "black")
    mb.box(-0.42, 0.42, 0.06, 0.60, -0.28, 0.28, "green")
    mb.box(-0.45, 0.45, 0.60, 0.66, -0.31, 0.31, "steel_dark", {"+y": "steel"})
    for sx in (-1, 1):
        for sz in (-1, 1):
            x0, x1 = (0.36, 0.45) if sx > 0 else (-0.45, -0.36)
            z0, z1 = (0.24, 0.31) if sz > 0 else (-0.31, -0.24)
            mb.box(x0, x1, 0.06, 0.60, z0, z1, "steel_dark")
    for sx in (-1, 1):
        cx = 0.26 * sx
        mb.front_box(cx, 0.52, 0.08, 0.10, 0.28, 0.03, "steel")
        mb.front_box(cx, 0.16, 0.08, 0.06, 0.28, 0.025, "steel_dark")
    mb.front_box(0.0, 0.38, 0.40, 0.08, 0.28, 0.008, "hazard")
    mb.front_box(0.26, 0.18, 0.16, 0.12, 0.28, 0.008, "orange")
    mb.front_box(-0.26, 0.18, 0.16, 0.12, 0.28, 0.008, "rust_dark")
    return mb


def build_cargo_container():
    mb = MeshBuilder()
    mb.box(-0.78, 0.78, 0.0, 0.10, -0.50, 0.50, "black")
    mb.box(-0.78, 0.78, 0.10, 0.98, -0.50, 0.50, "steel_dark")
    mb.box(-0.80, 0.80, 0.98, 1.05, -0.52, 0.52, "steel", {"-y": "steel_dark"})
    for sx in (-1, 1):
        x0, x1 = (0.74, 0.79) if sx > 0 else (-0.79, -0.74)
        mb.box(x0, x1, 0.10, 0.98, -0.52, 0.52, "steel")
        xf = 0.795 * sx
        side_box = (xf - 0.008, xf + 0.008)
        mb.box(side_box[0], side_box[1], 0.20, 0.88, -0.44, 0.44, "rust")
    for sz in (-1, 1):
        zf = 0.505 * sz
        z0, z1 = (zf, zf + 0.012) if sz > 0 else (zf - 0.012, zf)
        for rib in (-0.62, -0.30, 0.02, 0.34, 0.62):
            mb.box(rib - 0.05, rib + 0.05, 0.16, 0.90, z0, z1, "rust" if rib < 0 else "rust_dark")
        mb.box(-0.78, 0.78, 0.88, 0.97, z0, z1, "hazard")
        if sz > 0:
            mb.box(-0.015, 0.015, 0.12, 0.98, z0, z1 + 0.004, "black")
    mb.box(-0.76, 0.76, 0.16, 0.24, 0.505, 0.515, "grime")
    mb.box(-0.50, 0.50, 0.6, 0.72, -0.52, -0.512, "orange")
    return mb


def build_terminal():
    mb = MeshBuilder()
    mb.box(-0.32, 0.32, 0.0, 0.06, -0.26, 0.26, "black")
    mb.box(-0.16, 0.16, 0.06, 0.80, -0.14, 0.14, "steel_dark")
    for y in (0.20, 0.32, 0.44):
        mb.front_box(0.0, y, 0.20, 0.035, 0.14, 0.008, "black")
    mb.box(-0.28, 0.28, 0.78, 0.86, -0.12, 0.30, "steel")
    mb.box(-0.30, 0.30, 0.86, 1.46, -0.16, 0.22, "steel_dark")
    mb.box(-0.30, 0.30, 1.46, 1.50, -0.16, 0.22, "steel")
    mb.front_box(0.0, 1.22, 0.60, 0.56, 0.22, 0.02, "steel_dark")
    mb.front_box(0.0, 1.22, 0.52, 0.48, 0.24, 0.015, "screen_blue")
    mb.box(-0.24, 0.24, 0.86, 0.90, 0.16, 0.32, "black")
    for i in range(5):
        mb.box(-0.20 + i * 0.09, -0.14 + i * 0.09, 0.90, 0.912, 0.19, 0.29, "steel")
    mb.front_box(0.0, 0.96, 0.44, 0.025, 0.30, 0.02, "steel")
    for sx in (-1, 1):
        x0, x1 = (0.30, 0.315) if sx > 0 else (-0.315, -0.30)
        for y in (0.96, 1.06, 1.16):
            mb.box(x0, x1, y, y + 0.04, -0.10, 0.12, "black")
    mb.front_box(-0.2, 0.90, 0.10, 0.035, 0.30, 0.008, "hazard")
    return mb


def build_console_desk():
    mb = MeshBuilder()
    mb.box(-0.86, 0.86, 0.0, 0.08, -0.34, 0.20, "grime")
    mb.box(-0.88, 0.88, 0.08, 0.90, -0.36, 0.22, "steel_dark")
    mb.box(-0.90, 0.90, 0.90, 0.96, -0.40, 0.32, "steel")
    mb.box(-0.90, 0.90, 0.82, 0.90, 0.22, 0.34, "black")
    mb.box(-0.86, 0.86, 0.96, 1.52, -0.38, -0.30, "steel_dark")
    for cx, width, height, top in ((-0.56, 0.48, 0.40, 1.38), (0.0, 0.52, 0.50, 1.46),
                                   (0.56, 0.48, 0.40, 1.38)):
        mb.front_box(cx, 0.96 + height * 0.5, width + 0.06, height + 0.06, -0.30, 0.012, "black")
        mb.front_box(cx, 0.96 + height * 0.5, width, height, -0.288, 0.012, "screen_blue")
    mb.box(-0.46, 0.46, 0.96, 0.98, 0.0, 0.20, "black")
    for i in range(6):
        mb.box(-0.42 + i * 0.14, -0.30 + i * 0.14, 0.98, 0.99, 0.02, 0.18, "steel")
    mb.front_box(-0.60, 0.50, 0.44, 0.66, 0.22, 0.015, "steel")
    mb.front_box(0.60, 0.50, 0.44, 0.66, 0.22, 0.015, "steel")
    for cx in (-0.60, 0.60):
        mb.front_box(cx, 0.70, 0.18, 0.03, 0.235, 0.02, "black")
        mb.front_box(cx, 0.34, 0.18, 0.03, 0.235, 0.02, "black")
    mb.front_box(-0.60, 0.30, 0.40, 0.20, 0.22, 0.008, "orange")
    mb.front_box(0.0, 0.32, 0.14, 0.16, 0.22, 0.008, "rust_dark")
    mb.front_box(0.0, 0.05, 0.50, 0.045, 0.22, 0.008, "hazard")
    return mb


def build_table():
    mb = MeshBuilder()
    mb.box(-0.80, 0.80, 0.72, 0.78, -0.40, 0.40, "desk", {"+y": "desk", "-y": "steel_dark"})
    mb.box(-0.80, 0.80, 0.70, 0.72, -0.40, 0.40, "steel_dark")
    add_legs(mb, (-0.72, 0.72), (-0.32, 0.32), 0.0, 0.70, 0.07, "steel", "black")
    mb.box(-0.70, 0.70, 0.18, 0.24, -0.035, 0.035, "steel_dark")
    mb.box(-0.72, 0.72, 0.60, 0.66, -0.36, -0.30, "steel_dark")
    mb.front_box(0.50, 0.745, 0.30, 0.03, 0.40, 0.008, "rust")
    mb.box(-0.74, -0.68, 0.05, 0.16, 0.28, 0.36, "rust_dark")
    return mb


def build_chair():
    mb = MeshBuilder()
    mb.box(-0.25, 0.25, 0.0, 0.05, -0.25, 0.25, "steel_dark")
    mb.cyl(0.0, 0.21, 0.0, 0.05, 0.32, "y", "black", segments=10)
    mb.box(-0.22, 0.22, 0.37, 0.43, -0.22, 0.20, "steel_dark")
    mb.box(-0.24, 0.24, 0.43, 0.51, -0.24, 0.22, "fabric", {"-y": "steel_dark"})
    mb.box(-0.24, 0.24, 0.51, 0.95, -0.26, -0.21, "steel_dark")
    mb.box(-0.21, 0.21, 0.56, 0.92, -0.21, -0.16, "fabric")
    for sx in (-1, 1):
        x0, x1 = (0.24, 0.28) if sx > 0 else (-0.28, -0.24)
        mb.box(x0, x1, 0.62, 0.66, -0.18, 0.16, "steel_dark")
        mb.box(x0 + 0.01, x1 - 0.01, 0.43, 0.62, -0.02, 0.04, "black")
    mb.box(-0.18, 0.18, 0.93, 0.95, -0.24, -0.20, "rust")
    return mb


def build_workbench():
    mb = MeshBuilder()
    mb.box(-0.90, 0.90, 0.88, 0.94, -0.40, 0.40, "steel", {"+y": "steel"})
    add_legs(mb, (-0.84, 0.84), (-0.34, 0.34), 0.0, 0.88, 0.08, "steel_dark", "black")
    mb.box(-0.84, 0.84, 0.24, 0.30, -0.36, 0.36, "steel_dark")
    mb.box(0.34, 0.86, 0.30, 0.88, -0.34, 0.38, "steel")
    for i, y in enumerate((0.40, 0.56, 0.72)):
        mb.front_box(0.60, y, 0.46, 0.12, 0.38, 0.015, "steel_dark")
        mb.front_box(0.60, y + 0.03, 0.16, 0.025, 0.395, 0.02, "black")
    mb.box(-0.88, 0.88, 0.94, 1.44, -0.38, -0.34, "grime")
    mb.box(-0.86, 0.86, 1.40, 1.44, -0.40, -0.32, "steel_dark")
    for x, y, w, h in ((-0.66, 1.26, 0.05, 0.24), (-0.52, 1.30, 0.16, 0.05),
                       (-0.32, 1.16, 0.06, 0.34), (-0.20, 1.10, 0.18, 0.08),
                       (0.10, 1.22, 0.24, 0.10), (0.44, 1.20, 0.10, 0.30)):
        mb.front_box(x, y, w, h, -0.34, 0.02, "black")
    mb.front_box(0.10, 1.22, 0.10, 0.06, -0.32, 0.02, "orange")
    mb.box(-0.82, -0.56, 0.94, 1.10, 0.08, 0.32, "steel_dark")
    mb.front_box(-0.69, 1.02, 0.20, 0.08, 0.32, 0.03, "steel")
    mb.box(-0.74, -0.50, 0.30, 0.52, -0.28, 0.26, "green")
    mb.front_box(-0.62, 0.41, 0.18, 0.06, 0.26, 0.01, "hazard")
    mb.box(-0.88, 0.30, 0.94, 0.955, 0.30, 0.40, "rust_dark")
    return mb


def build_shelf():
    mb = MeshBuilder()
    for sx in (-1, 1):
        for sz in (-1, 1):
            x0, x1 = (0.54, 0.60) if sx > 0 else (-0.60, -0.54)
            z0, z1 = (0.18, 0.24) if sz > 0 else (-0.24, -0.18)
            mb.box(x0, x1, 0.0, 1.86, z0, z1, "steel_dark")
    for y in (0.10, 0.60, 1.10, 1.58):
        mb.box(-0.60, 0.60, y, y + 0.05, -0.24, 0.24, "steel", {"+y": "steel"})
        mb.front_box(0.0, y + 0.025, 1.14, 0.05, 0.24, 0.012, "orange")
    mb.box(-0.46, -0.06, 0.15, 0.50, -0.18, 0.18, "green")
    mb.front_box(-0.26, 0.36, 0.16, 0.08, 0.18, 0.01, "hazard")
    mb.box(0.04, 0.44, 0.15, 0.40, -0.18, 0.18, "steel_dark")
    mb.front_box(0.24, 0.30, 0.18, 0.06, 0.18, 0.01, "rust")
    mb.box(-0.44, -0.02, 0.65, 1.02, -0.18, 0.18, "white")
    mb.front_box(-0.23, 0.88, 0.12, 0.05, 0.18, 0.01, "red")
    mb.box(0.06, 0.42, 0.65, 0.88, -0.18, 0.18, "red")
    mb.box(-0.42, 0.0, 1.15, 1.50, -0.18, 0.18, "rust_dark")
    mb.box(0.10, 0.46, 1.15, 1.40, -0.18, 0.18, "orange")
    mb.box(-0.40, 0.36, 1.63, 1.84, -0.18, 0.18, "steel_dark")
    mb.front_box(-0.02, 1.74, 0.20, 0.06, 0.18, 0.01, "hazard")
    return mb


def build_bunk():
    mb = MeshBuilder()
    for sx in (-1, 1):
        for sz in (-1, 1):
            x0, x1 = (0.98, 1.05) if sx > 0 else (-1.05, -0.98)
            z0, z1 = (0.40, 0.47) if sz > 0 else (-0.47, -0.40)
            mb.box(x0, x1, 0.0, 1.86, z0, z1, "steel_dark")
    mb.box(-1.03, 1.03, 0.34, 0.42, -0.46, 0.46, "steel_dark")
    mb.box(-0.98, 0.98, 0.42, 0.58, -0.42, 0.42, "fabric")
    mb.box(-0.92, -0.52, 0.58, 0.69, -0.30, 0.30, "white")
    mb.box(-1.03, 1.03, 1.10, 1.17, -0.46, 0.46, "steel_dark")
    mb.box(-0.98, 0.98, 1.17, 1.31, -0.42, 0.42, "fabric")
    mb.box(-0.92, -0.52, 1.31, 1.42, -0.30, 0.30, "white")
    mb.box(-1.03, 1.03, 1.80, 1.86, -0.46, 0.46, "steel", {"-y": "steel_dark"})
    for x in (0.56, 0.86):
        mb.box(x - 0.025, x + 0.025, 0.08, 1.82, 0.44, 0.50, "steel")
    for y in (0.34, 0.62, 0.90, 1.18, 1.46):
        mb.box(0.585, 0.835, y - 0.02, y + 0.02, 0.455, 0.49, "steel_dark")
    mb.box(-0.92, -0.28, 0.06, 0.30, -0.38, 0.38, "green")
    mb.front_box(-0.60, 0.18, 0.30, 0.07, 0.38, 0.01, "hazard")
    mb.box(0.02, 0.46, 0.06, 0.30, -0.38, 0.38, "steel_dark")
    mb.front_box(-0.98, 1.00, 0.03, 0.24, 0.47, 0.012, "rust")
    return mb


def build_med_cabinet():
    mb = MeshBuilder()
    mb.box(-0.38, 0.38, 0.0, 0.10, -0.19, 0.18, "black")
    mb.box(-0.38, 0.38, 0.10, 1.58, -0.19, 0.17, "white", {"+z": "white"})
    mb.box(-0.40, 0.40, 1.58, 1.63, -0.21, 0.19, "steel")
    mb.front_box(0.0, 1.00, 0.62, 0.86, 0.17, 0.02, "steel_dark")
    mb.front_box(0.0, 1.00, 0.54, 0.78, 0.19, 0.012, "glass")
    mb.front_box(0.0, 0.84, 0.54, 0.025, 0.188, 0.02, "steel_dark")
    mb.front_box(0.0, 1.16, 0.54, 0.025, 0.188, 0.02, "steel_dark")
    for i, (x, role) in enumerate(((-0.16, "orange"), (-0.10, "red"), (0.14, "white"))):
        mb.front_box(x, 0.72, 0.07, 0.12, 0.17, 0.03, role)
    mb.front_box(0.0, 1.25, 0.06, 0.16, 0.202, 0.014, "white")
    mb.front_box(0.0, 1.25, 0.16, 0.06, 0.202, 0.014, "white")
    mb.front_box(0.0, 0.35, 0.16, 0.08, 0.17, 0.015, "red")
    mb.front_box(0.0, 0.35, 0.08, 0.16, 0.17, 0.015, "red")
    mb.front_box(0.30, 0.98, 0.025, 0.14, 0.19, 0.025, "black")
    for sx in (-1, 1):
        x0, x1 = (0.38, 0.395) if sx > 0 else (-0.395, -0.38)
        for y in (0.30, 0.42, 0.54):
            mb.box(x0, x1, y, y + 0.03, -0.12, 0.10, "black")
    mb.box(-0.395, -0.38, 0.10, 0.30, -0.18, 0.12, "rust_dark")
    return mb


def build_galley_counter():
    mb = MeshBuilder()
    mb.box(-0.86, 0.86, 0.0, 0.08, -0.30, 0.28, "grime")
    mb.box(-0.88, 0.88, 0.08, 0.90, -0.32, 0.30, "steel_dark")
    mb.box(-0.90, 0.90, 0.90, 0.96, -0.34, 0.34, "steel", {"+y": "steel"})
    mb.box(-0.74, -0.26, 0.955, 0.97, -0.24, 0.24, "steel_dark")
    mb.box(-0.68, -0.32, 0.955, 0.965, -0.17, 0.17, "black")
    mb.cyl(-0.50, 1.03, -0.26, 0.022, 0.16, "y", "steel", segments=8)
    mb.cyl(-0.50, 1.10, -0.19, 0.018, 0.15, "z", "steel", segments=8)
    mb.box(0.10, 0.72, 0.955, 0.975, -0.23, 0.23, "black")
    for bx in (0.24, 0.42, 0.58):
        mb.cyl(bx, 0.985, -0.08, 0.075, 0.02, "y", "steel_dark", segments=10)
        mb.cyl(bx, 0.995, -0.08, 0.045, 0.012, "y", "red", segments=8)
    mb.front_box(0.41, 0.86, 0.50, 0.025, 0.30, 0.02, "steel")
    for cx in (-0.60, 0.0, 0.58):
        mb.front_box(cx, 0.50, 0.48, 0.68, 0.30, 0.015, "steel")
        mb.front_box(cx, 0.78, 0.20, 0.03, 0.315, 0.02, "black")
    mb.front_box(-0.60, 0.22, 0.44, 0.14, 0.30, 0.008, "rust")
    mb.front_box(0.0, 0.50, 0.46, 0.10, 0.30, 0.008, "grime")
    mb.box(-0.88, 0.88, 0.96, 1.72, -0.34, -0.26, "steel_dark")
    mb.box(-0.86, 0.86, 1.30, 1.35, -0.26, 0.02, "steel")
    mb.box(-0.72, -0.58, 1.35, 1.52, -0.22, -0.04, "orange")
    mb.box(-0.50, -0.38, 1.35, 1.48, -0.22, -0.04, "rust_dark")
    mb.box(0.20, 0.36, 1.35, 1.46, -0.22, -0.04, "white")
    mb.front_box(0.0, 1.60, 0.70, 0.10, -0.26, 0.015, "hazard")
    return mb


def build_server_rack():
    mb = MeshBuilder()
    mb.box(-0.32, 0.32, 0.0, 0.08, -0.28, 0.26, "black")
    mb.box(-0.32, 0.32, 0.08, 1.86, -0.28, 0.24, "steel_dark")
    mb.box(-0.34, 0.34, 1.86, 1.90, -0.30, 0.26, "steel")
    for i in range(6):
        y = 0.18 + i * 0.27
        mb.front_box(0.0, y + 0.10, 0.56, 0.21, 0.24, 0.025, "steel")
        mb.front_box(-0.18, y + 0.12, 0.14, 0.10, 0.265, 0.012, "screen_green")
        mb.front_box(-0.18, y + 0.045, 0.14, 0.03, 0.265, 0.012, "black")
        for v in range(4):
            mb.front_box(0.02 + v * 0.055, y + 0.10, 0.035, 0.15, 0.265, 0.012, "black")
        mb.front_box(0.22, y + 0.16, 0.025, 0.025, 0.265, 0.015, "red" if i % 2 == 0 else "orange")
        mb.front_box(0.22, y + 0.10, 0.025, 0.025, 0.265, 0.015, "screen_green")
    mb.box(-0.325, -0.32, 0.12, 0.60, -0.22, 0.18, "rust_dark")
    for y in (0.50, 0.70):
        mb.cyl(-0.33, y, 0.0, 0.018, 0.28, "z", "black", segments=8)
    mb.front_box(0.0, 1.78, 0.34, 0.07, 0.24, 0.01, "hazard")
    return mb


PROP_BUILDERS = (
    ("prop_locker", build_locker),
    ("prop_crate", build_crate),
    ("prop_cargo_container", build_cargo_container),
    ("prop_terminal", build_terminal),
    ("prop_console_desk", build_console_desk),
    ("prop_table", build_table),
    ("prop_chair", build_chair),
    ("prop_workbench", build_workbench),
    ("prop_shelf", build_shelf),
    ("prop_bunk", build_bunk),
    ("prop_med_cabinet", build_med_cabinet),
    ("prop_galley_counter", build_galley_counter),
    ("prop_server_rack", build_server_rack),
)


def write_glb(path, name, mb, atlas_png):
    positions = [tuple(round(value, 5) for value in p) for p in mb.positions]
    normals = [tuple(round(value, 5) for value in n) for n in mb.normals]
    uvs = [tuple(round(value, 6) for value in uv) for uv in mb.uvs]
    indices = list(mb.indices)

    min_v = [min(p[axis] for p in positions) for axis in range(3)]
    max_v = [max(p[axis] for p in positions) for axis in range(3)]
    size = tuple(round(max_v[axis] - min_v[axis], 4) for axis in range(3))
    if abs(min_v[1]) > 1e-4:
        raise RuntimeError("%s base is not at Y=0: %s..%s" % (name, min_v, max_v))
    if max(size) > 2.4:
        raise RuntimeError("%s is too large for a station prop: %s" % (name, size))

    pos_data = b"".join(struct.pack("<3f", *p) for p in positions)
    normal_data = b"".join(struct.pack("<3f", *n) for n in normals)
    uv_data = b"".join(struct.pack("<2f", *uv) for uv in uvs)
    index_data = b"".join(struct.pack("<I", i) for i in indices)

    bin_parts = []
    views = []
    offset = 0

    def add_view(data, target=None):
        nonlocal offset
        view = {"buffer": 0, "byteOffset": offset, "byteLength": len(data)}
        if target is not None:
            view["target"] = target
        views.append(view)
        bin_parts.append(data)
        offset += len(data)
        pad = (4 - offset % 4) % 4
        if pad:
            bin_parts.append(b"\x00" * pad)
            offset += pad
        return len(views) - 1

    pos_view = add_view(pos_data, 34962)
    normal_view = add_view(normal_data, 34962)
    uv_view = add_view(uv_data, 34962)
    index_view = add_view(index_data, 34963)
    image_view = add_view(atlas_png)

    document = {
        "asset": {"version": "2.0", "generator": "AetherwakeEmpires station prop generator"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": name, "mesh": 0}],
        "meshes": [{
            "name": name,
            "primitives": [{
                "attributes": {"POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2},
                "indices": 3,
                "material": 0,
            }],
        }],
        "materials": [{
            "name": name + "_Mat",
            "pbrMetallicRoughness": {
                "baseColorTexture": {"index": 0},
                "metallicFactor": 0.5,
                "roughnessFactor": 0.7,
            },
            "doubleSided": False,
        }],
        "textures": [{"sampler": 0, "source": 0, "name": name + "_BaseColor"}],
        "images": [{"bufferView": image_view, "mimeType": "image/png",
                    "name": name + "_BaseColor"}],
        "samplers": [{"magFilter": 9729, "minFilter": 9987,
                      "wrapS": 10497, "wrapT": 10497}],
        "accessors": [
            {"bufferView": pos_view, "componentType": 5126, "count": len(positions),
             "type": "VEC3", "min": [round(value, 6) for value in min_v],
             "max": [round(value, 6) for value in max_v]},
            {"bufferView": normal_view, "componentType": 5126, "count": len(normals),
             "type": "VEC3"},
            {"bufferView": uv_view, "componentType": 5126, "count": len(uvs),
             "type": "VEC2"},
            {"bufferView": index_view, "componentType": 5125, "count": len(indices),
             "type": "SCALAR"},
        ],
        "bufferViews": views,
        "buffers": [{"byteLength": offset}],
    }

    json_data = json.dumps(document, separators=(",", ":")).encode("utf-8")
    json_pad = (4 - len(json_data) % 4) % 4
    json_chunk = json_data + b" " * json_pad
    bin_chunk = b"".join(bin_parts)
    total = 12 + 8 + len(json_chunk) + 8 + len(bin_chunk)
    with open(path, "wb") as handle:
        handle.write(struct.pack("<III", 0x46546C67, 2, total))
        handle.write(struct.pack("<II", len(json_chunk), 0x4E4F534A))
        handle.write(json_chunk)
        handle.write(struct.pack("<II", len(bin_chunk), 0x004E4942))
        handle.write(bin_chunk)

    print("%s: %d verts, %d tris, size %.0f x %.0f x %.0f cm (depth x width x height) -> %s" % (
        name, len(positions), len(indices) // 3, size[2] * 100.0, size[0] * 100.0, size[1] * 100.0, path))


def main():
    only = None
    args = sys.argv[1:]
    if "--only" in args:
        index = args.index("--only")
        if index + 1 < len(args):
            only = {name.strip() for name in args[index + 1].split(",") if name.strip()}
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    atlas_png = build_atlas_png()
    built = 0
    for asset_id, builder in PROP_BUILDERS:
        if only is not None and asset_id not in only:
            continue
        write_glb(OUTPUT_DIR / (asset_id + ".glb"), asset_id, builder(), atlas_png)
        stale_fbx = OUTPUT_DIR / (asset_id + ".fbx")
        if stale_fbx.exists():
            stale_fbx.unlink()
            print("%s: removed stale FBX fallback %s" % (asset_id, stale_fbx))
        built += 1
    print("station props geometry built: %d props" % built)


if __name__ == "__main__":
    main()
