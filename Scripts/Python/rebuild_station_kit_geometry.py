#!/usr/bin/env python3
"""Rebuild the station kit modules as real 500/800 cm grid geometry.

Meshy normalises every kit source to about 1.9 m, so the importer had to scale
the modules by 4x to 9x on one or two axes to reach the grid. That baked
stretch into the meshes. This script writes new source GLBs at the exact grid
size: the five corridor pieces (straight, corner, T, cross and airlock) are
native 5 m cubes, the room floor, ceiling, wall and door-frame panels are
native 500 cm room tiles, and the cargo bay is an 8 x 8 x 4 m room. All use
uniform proportions and a shared 2048 px tile atlas (2K, matching the plan's
station kit texture resolution), so the importer needs no non-uniform scale.

Run with Unreal's bundled Python (standard library only):
  Engine/Binaries/ThirdParty/Python3/Win64/python.exe Scripts/Python/rebuild_station_kit_geometry.py
Then reimport with Scripts/rebuild_station_kit.ps1.
"""

import json
import math
import struct
import sys
import zlib
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parents[2]
OUTPUT_DIR = PROJECT_ROOT / "Saved" / "AssetGen" / "station_kit"

# Atlas layout: 4 x 4 cells, each cell is one tileable material role.
ATLAS_SIZE = 2048
ATLAS_CELLS = 4
CELL = ATLAS_SIZE // ATLAS_CELLS
# Tile patterns were drawn on a 128 px cell; scale all pixel measures with the cell.
SCALE = CELL / 128.0

ROLE_CELLS = {
    "steel": 0,
    "frame": 1,
    "blue": 2,
    "floor": 3,
    "ceiling": 4,
    "hazard": 5,
    "orange": 6,
    "light": 7,
    "dark": 8,
    "door": 9,
    "vent": 10,
    "console": 11,
    "glass": 12,
    "strap": 13,
    "ceiling_light": 14,
    "orange_frame": 15,
}

TILE_METERS = 1.0
UV_PAD = 2.0 / ATLAS_SIZE

# Native 500 cm module dimensions. The five corridor pieces are authored
# directly at these sizes, with a 15 cm floor and ceiling shell on the 5 m grid.
HALF = 2.5
SHELL = 0.15
INNER = HALF - SHELL          # 2.35
FLOOR_Y = SHELL               # 0.15
CEIL_Y = 5.0 - SHELL          # 4.85
FRAME_PROUD = 0.15
# Each open module arm gets half of a shared portal collar at the cell edge.
# Two touching modules meet flush and form one 15 cm portal frame at the join.
EDGE_PORTAL_THICK = 0.075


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

    if cell == 0:  # steel panel
        r, g, b = 82, 94, 108
        if edge < 4 * s:
            r, g, b = 28, 34, 42
        elif edge < 7 * s:
            r, g, b = 62, 72, 84
        if abs(u - 0.5) < 0.012:
            r, g, b = 46, 54, 64
        for px, py in ((16 * s, 16 * s), (CELL - 1 - 16 * s, 16 * s),
                       (16 * s, CELL - 1 - 16 * s), (CELL - 1 - 16 * s, CELL - 1 - 16 * s)):
            if abs(lx - px) <= 2 * s and abs(ly - py) <= 2 * s:
                r, g, b = 40, 46, 54
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 1:  # dark ribbed frame
        r, g, b = 44, 50, 60
        rib = int(8 * math.sin(u * math.pi * 8.0))
        r += rib
        g += rib
        b += rib
        if edge < 4 * s:
            r, g, b = 20, 24, 30
        elif edge < 7 * s:
            r, g, b = 34, 40, 48
        if abs(v - 0.5) < 0.012:
            r, g, b = 24, 28, 34
        r += n // 2
        g += n // 2
        b += n // 2
    elif cell == 2:  # painted blue panel
        r, g, b = 48, 92, 144
        if edge < 4 * s:
            r, g, b = 20, 38, 62
        elif edge < 7 * s:
            r, g, b = 38, 74, 118
        if v < 0.16:
            r, g, b = 72, 122, 176
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 3:  # anti-slip floor deck
        r, g, b = 56, 60, 68
        if edge < 5 * s:
            r, g, b = 22, 25, 30
        elif edge < 8 * s:
            r, g, b = 44, 48, 56
        period = int(8 * s)
        dx = (lx % period) - 4 * s
        dy = (ly % period) - 4 * s
        if dx * dx + dy * dy <= (2 * s) ** 2:
            r, g, b = 88, 94, 104
        if abs(u - 0.5) < 0.015 or abs(v - 0.5) < 0.015:
            r, g, b = 34, 38, 44
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 4:  # ceiling with central light strip
        r, g, b = 44, 48, 56
        if edge < 4 * s:
            r, g, b = 18, 21, 26
        elif edge < 7 * s:
            r, g, b = 34, 38, 46
        if 0.40 < u < 0.60 and 0.06 < v < 0.94:
            r, g, b = 160, 212, 244
            if 0.46 < u < 0.54:
                r, g, b = 226, 244, 255
        elif 0.12 < v < 0.30 or 0.70 < v < 0.88:
            if (ly // int(4 * s)) % 2 == 0 and (u < 0.30 or u > 0.70):
                r, g, b = 60, 68, 80
        r += n // 4
        g += n // 4
        b += n // 4
    elif cell == 5:  # hazard stripes
        if ((lx + ly) // int(16 * s)) % 2 == 0:
            r, g, b = 232, 180, 32
        else:
            r, g, b = 24, 24, 26
        if edge < 3 * s:
            r, g, b = 18, 18, 20
        r += n // 4
        g += n // 4
        b += n // 4
    elif cell == 6:  # industrial orange panel
        r, g, b = 194, 102, 32
        if edge < 4 * s:
            r, g, b = 68, 32, 10
        elif edge < 7 * s:
            r, g, b = 152, 78, 22
        if 0.14 < v < 0.24:
            r, g, b = 228, 128, 42
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 7:  # light strip / lamp
        r, g, b = 184, 226, 252
        if edge < 5 * s:
            r, g, b = 116, 142, 164
        elif edge < 9 * s:
            r, g, b = 150, 190, 218
        if abs(u - 0.5) < 0.22 and abs(v - 0.5) < 0.22:
            r, g, b = 238, 250, 255
    elif cell == 8:  # dark recess
        r, g, b = 20, 25, 33
        if edge < 4 * s:
            r, g, b = 8, 10, 14
        r += n // 4
        g += n // 4
        b += n // 4
    elif cell == 9:  # blast door steel
        r, g, b = 104, 112, 124
        if edge < 4 * s:
            r, g, b = 36, 42, 50
        elif edge < 7 * s:
            r, g, b = 78, 86, 98
        for line in (0.25, 0.5, 0.75):
            if abs(v - line) < 0.02:
                r, g, b = 48, 56, 66
        if abs(u - 0.5) < 0.02:
            r, g, b = 54, 62, 72
        if (int(22 * s) <= (ly % int(48 * s)) < int(24 * s)
                and int(12 * s) <= (lx % int(32 * s)) < int(14 * s)):
            r, g, b = 42, 48, 56
        r += n // 3
        g += n // 3
        b += n // 3
    elif cell == 10:  # vent grille
        r, g, b = 24, 28, 34
        if edge < 4 * s:
            r, g, b = 54, 60, 70
        if (ly // int(9 * s)) % 2 == 0:
            r, g, b = 62, 70, 82
        if abs(u - 0.5) < 0.03:
            r, g, b = 44, 50, 60
    elif cell == 11:  # control console
        r, g, b = 16, 24, 30
        if edge < 4 * s:
            r, g, b = 48, 58, 66
        if 0.14 < u < 0.86 and 0.20 < v < 0.86:
            r, g, b = 8, 16, 22
            period_x = int(22 * s)
            period_y = int(20 * s)
            px = (lx - int(16 * s)) % period_x
            py = (ly - int(20 * s)) % period_y
            gx = (lx - int(16 * s)) // period_x
            gy = (ly - int(20 * s)) // period_y
            if int(4 * s) <= px < int(15 * s) and int(4 * s) <= py < int(13 * s):
                selector = (gx + gy * 3) % 5
                if selector == 0:
                    r, g, b = 60, 230, 120
                elif selector == 1:
                    r, g, b = 60, 196, 236
                elif selector == 2:
                    r, g, b = 240, 172, 42
                elif selector == 3:
                    r, g, b = 20, 60, 72
                else:
                    r, g, b = 240, 58, 48
    elif cell == 12:  # dark glass
        r, g, b = 10, 24, 44
        if (lx + ly) % int(56 * s) < 5 * s:
            r, g, b = 38, 78, 118
        if edge < 4 * s:
            r, g, b = 6, 14, 26
        r += n // 5
        g += n // 5
        b += n // 5
    elif cell == 13:  # cargo strap with orange stripe
        r, g, b = 32, 32, 34
        if edge < 3 * s:
            r, g, b = 16, 16, 18
        if 0.40 < u < 0.60:
            r, g, b = 204, 108, 28
        if (u < 0.14 or u > 0.86) and ly % int(12 * s) < 2 * s:
            r, g, b = 128, 108, 70
        r += n // 5
        g += n // 5
        b += n // 5
    elif cell == 14:  # ceiling panel with narrow lamp
        r, g, b = 38, 42, 50
        if edge < 4 * s:
            r, g, b = 16, 18, 24
        if 0.42 < u < 0.58:
            r, g, b = 220, 240, 255
            if 0.47 < u < 0.53:
                r, g, b = 245, 252, 255
        r += n // 4
        g += n // 4
        b += n // 4
    else:  # orange structural frame
        r, g, b = 124, 68, 24
        rib = int(8 * math.sin(u * math.pi * 8.0))
        r += rib
        g += rib
        b += rib
        if edge < 4 * s:
            r, g, b = 42, 22, 8
        elif edge < 7 * s:
            r, g, b = 96, 52, 18
        r += n // 3
        g += n // 3
        b += n // 3

    return clamp(r), clamp(g), clamp(b)


def build_atlas_png(seed=17):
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
        # glTF front faces are CCW. Flip the quad when the supplied order
        # disagrees with the outward normal.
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

    @staticmethod
    def _cell_uv():
        return ()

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

    def cylinder(self, cx, cy, cz, radius, height, axis, role, segments=12):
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
        # End caps.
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


def portal_x(mb, x, role="frame", thick=0.15, proud=FRAME_PROUD):
    half_t = thick * 0.5
    z0 = INNER - proud
    mb.box(x - half_t, x + half_t, FLOOR_Y, CEIL_Y, -INNER, -z0, role)
    mb.box(x - half_t, x + half_t, FLOOR_Y, CEIL_Y, z0, INNER, role)
    mb.box(x - half_t, x + half_t, CEIL_Y - proud, CEIL_Y, -z0, z0, role)
    mb.box(x - half_t, x + half_t, FLOOR_Y, FLOOR_Y + proud * 0.75, -z0, z0, role)


def portal_z(mb, z, role="frame", thick=0.15, proud=FRAME_PROUD):
    half_t = thick * 0.5
    x0 = INNER - proud
    mb.box(-INNER, -x0, FLOOR_Y, CEIL_Y, z - half_t, z + half_t, role)
    mb.box(x0, INNER, FLOOR_Y, CEIL_Y, z - half_t, z + half_t, role)
    mb.box(-x0, x0, CEIL_Y - proud, CEIL_Y, z - half_t, z + half_t, role)
    mb.box(-x0, x0, FLOOR_Y, FLOOR_Y + proud * 0.75, z - half_t, z + half_t, role)


def edge_portal_x(mb, sign):
    portal_x(mb, sign * (HALF - EDGE_PORTAL_THICK * 0.5), thick=EDGE_PORTAL_THICK)


def edge_portal_z(mb, sign):
    portal_z(mb, sign * (HALF - EDGE_PORTAL_THICK * 0.5), thick=EDGE_PORTAL_THICK)


def base_shell(mb):
    mb.box(-HALF, HALF, 0.0, SHELL, -HALF, HALF, "floor")
    mb.box(-HALF, HALF, CEIL_Y, 5.0, -HALF, HALF, "ceiling")


def corridor_side_walls(mb, x_bays, door_gap=False):
    for side in (-1, 1):
        if side < 0:
            z0, z1 = -HALF, -INNER
        else:
            z0, z1 = INNER, HALF
        mb.box(-HALF, HALF, FLOOR_Y, CEIL_Y, z0, z1, "steel")
        # Blue wall panels in the bays.
        for bx0, bx1 in x_bays:
            if side < 0:
                iz0, iz1 = -INNER, -INNER + 0.05
            else:
                iz0, iz1 = INNER - 0.05, INNER
            mb.box(bx0, bx1, 1.60, 3.35, iz0, iz1, "blue")
        # Kick plate and low vent grilles.
        if side < 0:
            iz0, iz1 = -INNER, -INNER + 0.03125
            vz0, vz1 = -INNER, -INNER + 0.05
        else:
            iz0, iz1 = INNER - 0.03125, INNER
            vz0, vz1 = INNER - 0.05, INNER
        mb.box(-1.975, 1.975, 0.20, 0.3875, iz0, iz1, "dark")
        for vx0, vx1 in ((-1.625, -0.8125), (0.8125, 1.625)):
            mb.box(vx0, vx1, 0.5625, 1.025, vz0, vz1, "vent")
        # Upper recessed handrail strip.
        mb.box(-1.8125, 1.8125, 4.025, 4.15, iz0, iz1, "frame")


def build_corridor_straight_500():
    """Straight corridor authored directly at 500 cm, without the 1.25 scale."""
    mb = MeshBuilder()
    half = 2.5
    shell = 0.15
    inner = half - shell
    floor_y = shell
    ceil_y = 5.0 - shell
    proud = 0.15

    def portal_500(x, thick):
        half_t = thick * 0.5
        z0 = inner - proud
        mb.box(x - half_t, x + half_t, floor_y, ceil_y, -inner, -z0, "frame")
        mb.box(x - half_t, x + half_t, floor_y, ceil_y, z0, inner, "frame")
        mb.box(x - half_t, x + half_t, ceil_y - proud, ceil_y, -z0, z0, "frame")
        mb.box(x - half_t, x + half_t, floor_y, floor_y + proud * 0.75, -z0, z0, "frame")

    # 5 m floor and ceiling shells, 15 cm thick.
    mb.box(-half, half, 0.0, shell, -half, half, "floor")
    mb.box(-half, half, ceil_y, 5.0, -half, half, "ceiling")

    # Side walls on the 500 cm grid.
    for side in (-1, 1):
        z0, z1 = (-half, -inner) if side < 0 else (inner, half)
        mb.box(-half, half, floor_y, ceil_y, z0, z1, "steel")
        for bx0, bx1 in ((-1.90, -0.375), (0.375, 1.90)):
            if side < 0:
                iz0, iz1 = -inner, -inner + 0.05
            else:
                iz0, iz1 = inner - 0.05, inner
            mb.box(bx0, bx1, 1.60, 3.35, iz0, iz1, "blue")
        if side < 0:
            iz0, iz1 = -inner, -inner + 0.03125
            vz0, vz1 = -inner, -inner + 0.05
        else:
            iz0, iz1 = inner - 0.03125, inner
            vz0, vz1 = inner - 0.05, inner
        mb.box(-1.975, 1.975, 0.20, 0.3875, iz0, iz1, "dark")
        for vx0, vx1 in ((-1.625, -0.8125), (0.8125, 1.625)):
            mb.box(vx0, vx1, 0.5625, 1.025, vz0, vz1, "vent")
        mb.box(-1.8125, 1.8125, 4.025, 4.15, iz0, iz1, "frame")

    # Centre portal is 15 cm thick; each end collar is half of a shared 15 cm
    # frame at the cell boundary, so joins stay tight and overlay-free.
    portal_500(0.0, 0.15)
    portal_500(-(half - 0.0375), 0.075)
    portal_500(half - 0.0375, 0.075)

    # Native 500 cm floor guide strips and end thresholds.
    for x0, x1 in ((-1.975, -0.125), (0.125, 1.975)):
        mb.box(x0, x1, floor_y, floor_y + 0.0225, -1.425, -1.30, "blue")
        mb.box(x0, x1, floor_y, floor_y + 0.0225, 1.30, 1.425, "blue")
    for x0, x1 in ((-2.375, -2.275), (2.275, 2.375)):
        mb.box(x0, x1, floor_y, floor_y + 0.0225, -2.025, 2.025, "hazard")

    # Native 500 cm ceiling light strips.
    for z0, z1 in ((-0.925, -0.40), (0.40, 0.925)):
        mb.box(-1.775, 1.775, ceil_y - 0.05625, ceil_y, z0, z1, "light")
    return mb


def build_corridor_corner_500():
    """Corridor corner authored directly at 500 cm, without the 1.25 scale."""
    mb = MeshBuilder()
    base_shell(mb)
    # Closed walls on +X and +Z. The open arms face -X and -Z.
    mb.box(INNER, HALF, FLOOR_Y, CEIL_Y, -HALF, HALF, "steel")
    mb.box(-HALF, HALF, FLOOR_Y, CEIL_Y, INNER, HALF, "steel")

    # +Z wall panels, vents, handrail and kick plate.
    mb.box(-1.75, 1.75, 1.60, 3.35, INNER - 0.05, INNER, "blue")
    mb.box(-1.15, -0.35, 0.5625, 1.025, INNER - 0.05, INNER, "vent")
    mb.box(0.35, 1.15, 0.5625, 1.025, INNER - 0.05, INNER, "vent")
    mb.box(-1.8125, 1.8125, 4.025, 4.15, INNER - 0.03125, INNER, "frame")
    mb.box(-1.975, 1.975, 0.20, 0.3875, INNER - 0.03125, INNER, "dark")

    # +X wall panels, vents, handrail and kick plate.
    mb.box(INNER - 0.05, INNER, 1.60, 3.35, -1.75, 1.75, "blue")
    mb.box(INNER - 0.05, INNER, 0.5625, 1.025, -1.15, -0.35, "vent")
    mb.box(INNER - 0.05, INNER, 0.5625, 1.025, 0.35, 1.15, "vent")
    mb.box(INNER - 0.03125, INNER, 4.025, 4.15, -1.8125, 1.8125, "frame")
    mb.box(INNER - 0.03125, INNER, 0.20, 0.3875, -1.975, 1.975, "dark")

    # Corner column where the two closed walls meet, and outer post on the open corner.
    mb.box(INNER - 0.05, INNER, FLOOR_Y, CEIL_Y, INNER - 0.05, INNER, "frame")
    mb.box(-HALF, -(INNER - 0.05), FLOOR_Y, CEIL_Y, -HALF, -INNER, "frame")

    # Edge portal collars at the two open ends.
    edge_portal_x(mb, -1)
    edge_portal_z(mb, -1)

    # L-shaped floor guide strip.
    mb.box(-1.975, -0.125, FLOOR_Y, FLOOR_Y + 0.0225, -0.125, 0.125, "blue")
    mb.box(-0.125, 0.125, FLOOR_Y, FLOOR_Y + 0.0225, -1.975, 0.125, "blue")

    # Thresholds on both open arms.
    mb.box(-2.375, -2.275, FLOOR_Y, FLOOR_Y + 0.0225, -1.725, 1.725, "hazard")
    mb.box(-1.725, 1.725, FLOOR_Y, FLOOR_Y + 0.0225, -2.375, -2.275, "hazard")

    # Closed ceiling shell with light strips in both arms and a central hub.
    mb.box(-1.85, -1.15, CEIL_Y - 0.05625, CEIL_Y, -0.275, 0.275, "light")
    mb.box(-0.275, 0.275, CEIL_Y - 0.05625, CEIL_Y, -1.85, -1.15, "light")
    mb.box(-0.6875, 0.6875, CEIL_Y - 0.075, CEIL_Y, -0.6875, 0.6875, "steel")
    mb.box(-0.375, 0.375, CEIL_Y - 0.10, CEIL_Y - 0.075, -0.375, 0.375, "dark")
    return mb


def build_junction_cross_500():
    """Cross junction authored directly at 500 cm, without the 1.25 scale."""
    mb = MeshBuilder()
    base_shell(mb)
    # Corner posts.
    for sx in (-1, 1):
        for sz in (-1, 1):
            cx0 = INNER - 0.05 if sx > 0 else -HALF
            cx1 = HALF if sx > 0 else -(INNER - 0.05)
            cz0 = INNER - 0.05 if sz > 0 else -HALF
            cz1 = HALF if sz > 0 else -(INNER - 0.05)
            mb.box(cx0, cx1, FLOOR_Y, CEIL_Y, cz0, cz1, "frame")
    for sign in (-1, 1):
        edge_portal_x(mb, sign)
        edge_portal_z(mb, sign)
    # Central floor hatch.
    mb.box(-1.575, 1.575, FLOOR_Y, FLOOR_Y + 0.0375, -1.575, 1.575, "hazard")
    mb.box(-1.40, 1.40, FLOOR_Y, FLOOR_Y + 0.05, -1.40, 1.40, "dark")
    mb.box(-1.20, 1.20, FLOOR_Y, FLOOR_Y + 0.06875, -1.20, 1.20, "door")
    mb.box(-0.725, 0.725, FLOOR_Y + 0.06875, FLOOR_Y + 0.09375, -0.0625, 0.0625, "frame")
    mb.box(-0.0625, 0.0625, FLOOR_Y + 0.06875, FLOOR_Y + 0.09375, -0.725, 0.725, "frame")
    mb.cylinder(0.0, FLOOR_Y + 0.10, 0.0, 0.275, 0.04375, "y", "steel", segments=16)
    # Central ceiling hub.
    mb.box(-1.35, 1.35, CEIL_Y - 0.075, CEIL_Y, -1.35, 1.35, "steel")
    mb.box(-0.90, 0.90, CEIL_Y - 0.10, CEIL_Y - 0.075, -0.90, 0.90, "dark")
    # Four arm light strips.
    for sign in (-1, 1):
        mb.box(sign * 1.15, sign * 1.85, CEIL_Y - 0.05625, CEIL_Y, -0.275, 0.275, "light")
        mb.box(-0.275, 0.275, CEIL_Y - 0.05625, CEIL_Y, sign * 1.15, sign * 1.85, "light")
    # Arm thresholds and guide strips.
    for sign in (-1, 1):
        x0, x1 = sorted((sign * 2.275, sign * 2.375))
        mb.box(x0, x1, FLOOR_Y, FLOOR_Y + 0.0225, -1.725, 1.725, "hazard")
        z0, z1 = sorted((sign * 2.275, sign * 2.375))
        mb.box(-1.725, 1.725, FLOOR_Y, FLOOR_Y + 0.0225, z0, z1, "hazard")
    return mb


def build_junction_t_500():
    """T junction authored directly at 500 cm, without the 1.25 scale."""
    mb = MeshBuilder()
    base_shell(mb)
    # Closed wall on +Z.
    mb.box(-HALF, HALF, FLOOR_Y, CEIL_Y, INNER, HALF, "steel")
    mb.box(-1.75, 1.75, 1.60, 3.35, INNER - 0.05, INNER, "blue")
    mb.box(-1.15, -0.35, 0.5625, 1.025, INNER - 0.05, INNER, "vent")
    mb.box(0.35, 1.15, 0.5625, 1.025, INNER - 0.05, INNER, "vent")
    mb.box(-1.8125, 1.8125, 4.025, 4.15, INNER - 0.03125, INNER, "frame")
    mb.box(-1.975, 1.975, 0.20, 0.3875, INNER - 0.03125, INNER, "dark")
    # Corner posts on the open -Z side.
    for sx in (-1, 1):
        cx0 = INNER - 0.05 if sx > 0 else -HALF
        cx1 = HALF if sx > 0 else -(INNER - 0.05)
        mb.box(cx0, cx1, FLOOR_Y, CEIL_Y, -HALF, -INNER, "frame")
    for sign in (-1, 1):
        edge_portal_x(mb, sign)
    edge_portal_z(mb, -1)
    # T-shaped floor guide line.
    mb.box(-1.975, -0.125, FLOOR_Y, FLOOR_Y + 0.0225, -0.125, 0.125, "blue")
    mb.box(0.125, 1.975, FLOOR_Y, FLOOR_Y + 0.0225, -0.125, 0.125, "blue")
    mb.box(-0.125, 0.125, FLOOR_Y, FLOOR_Y + 0.0225, -1.975, 0.125, "blue")
    # Thresholds on the three open arms.
    for x0, x1 in ((-2.375, -2.275), (2.275, 2.375)):
        mb.box(x0, x1, FLOOR_Y, FLOOR_Y + 0.0225, -1.725, 1.725, "hazard")
    mb.box(-1.725, 1.725, FLOOR_Y, FLOOR_Y + 0.0225, -2.375, -2.275, "hazard")
    # Ceiling lights in the three arms.
    mb.box(1.15, 1.85, CEIL_Y - 0.05625, CEIL_Y, -0.275, 0.275, "light")
    mb.box(-1.85, -1.15, CEIL_Y - 0.05625, CEIL_Y, -0.275, 0.275, "light")
    mb.box(-0.275, 0.275, CEIL_Y - 0.05625, CEIL_Y, -1.85, -1.15, "light")
    # Ceiling T hub.
    mb.box(-0.6875, 0.6875, CEIL_Y - 0.075, CEIL_Y, -0.6875, 0.6875, "steel")
    return mb


def build_airlock_500():
    """Airlock frame authored directly at 500 cm, without the 1.25 scale.

    The blast door leaves are a separate station_airlock_door mesh, so the
    generator can slide them open when a Marine comes near.
    """
    mb = MeshBuilder()
    base_shell(mb)
    corridor_side_walls(mb, ((-1.9375, -0.6875), (0.6875, 1.9375)))
    edge_portal_x(mb, -1)
    edge_portal_x(mb, 1)

    # Heavy blast door frame at X = 0. The doorway stays clear for the door mesh.
    for sz in (-1, 1):
        z0, z1 = (2.10, INNER) if sz > 0 else (-INNER, -2.10)
        mb.box(-0.175, 0.175, FLOOR_Y, CEIL_Y, z0, z1, "frame")
    mb.box(-0.175, 0.175, 4.475, CEIL_Y, -2.10, 2.10, "frame")
    mb.box(-0.20, 0.20, FLOOR_Y, FLOOR_Y + 0.05, -2.10, 2.10, "hazard")

    # Pressure lights and status panels on both faces of the top beam.
    for sx in (-1, 1):
        x0, x1 = sorted((sx * 0.175, sx * 0.225))
        mb.box(x0, x1, 4.575, 4.75, -0.425, 0.425, "light")
        for pz0, pz1 in ((-0.975, -0.70), (0.70, 0.975)):
            mb.box(x0, x1, 4.60, 4.725, pz0, pz1, "hazard")

    # Control console on the -Z wall beside the door.
    mb.box(-0.975, -0.45, 1.55, 2.15, -INNER, -INNER + 0.0875, "console")
    mb.box(-0.80, -0.55, 2.275, 2.45, -INNER, -INNER + 0.075, "hazard")
    return mb


def build_airlock_door_500():
    """Two sliding blast door leaves with a dark centre seal.

    Authored at the same scale as the airlock doorway, with its base at Y=0 so
    the imported pivot sits on the door bottom. The generator places it at the
    airlock cell centre and slides it up when the door opens.
    """
    mb = MeshBuilder()
    base_y = FLOOR_Y + 0.05
    top_y = 4.475

    def dy(value):
        return value - base_y

    mb.box(-0.05625, 0.05625, dy(base_y), dy(top_y), -0.10, 0.10, "dark")
    for sz in (-1, 1):
        z0, z1 = (-2.10, -0.0375) if sz < 0 else (0.0375, 2.10)
        mb.box(-0.0875, 0.0875, dy(base_y), dy(top_y), z0, z1, "door")
        # Blue inset panel on both faces of each leaf.
        for sx in (-1, 1):
            x0, x1 = sorted((sx * 0.0875, sx * 0.1125))
            if sz < 0:
                pz0, pz1 = -1.80, -0.475
            else:
                pz0, pz1 = 0.475, 1.80
            mb.box(x0, x1, dy(1.4375), dy(3.1875), pz0, pz1, "blue")
            # Hazard band beside the centre seam.
            hz0, hz1 = sorted((sz * 0.0375, sz * 0.225))
            mb.box(x0, x1, dy(0.325), dy(4.375), hz0, hz1, "hazard")
            # Reinforcement bands.
            for y0, y1 in ((0.775, 0.95), (3.675, 3.85)):
                mb.box(x0, x1, dy(y0), dy(y1), pz0, pz1, "steel")
    return mb


def build_floor_panel():
    mb = MeshBuilder()
    half = 2.5
    top = 0.15
    # Base deck slab: 5 m square, 15 cm thick, top face at local Y=0.15 m.
    mb.box(-half, half, 0.0, 0.12, -half, half, "floor")
    # Dark perimeter trim on the top edge.
    for x0, x1, z0, z1 in (
        (-half, half, -half, -half + 0.12),
        (-half, half, half - 0.12, half),
        (-half, -half + 0.12, -half + 0.12, half - 0.12),
        (half - 0.12, half, -half + 0.12, half - 0.12),
    ):
        mb.box(x0, x1, 0.12, top, z0, z1, "dark")
    # Four raised deck plates around a shallow centre channel.
    for x0, x1 in ((-half + 0.18, -0.12), (0.12, half - 0.18)):
        for z0, z1 in ((-half + 0.18, -0.12), (0.12, half - 0.18)):
            mb.box(x0, x1, 0.12, top, z0, z1, "steel")
    # Blue guide strip and hazard corners, laid in the channel.
    mb.box(-0.07, 0.07, 0.12, top, -half + 0.20, half - 0.20, "blue")
    for x0, x1 in ((-half + 0.18, -half + 0.42), (half - 0.42, half - 0.18)):
        for z0, z1 in ((-half + 0.18, -half + 0.34), (half - 0.34, half - 0.18)):
            mb.box(x0, x1, 0.12, top, z0, z1, "hazard")
    return mb


def build_ceiling_panel():
    mb = MeshBuilder()
    half = 2.5
    thick = 0.30
    # Ceiling shell: bottom face at local Y=0, top at 30 cm. The base slab starts
    # 5 cm up so frame ribs and light strips sit proud on the room-facing side.
    mb.box(-half, half, 0.05, thick, -half, half, "ceiling")
    # Perimeter frame and centre spine.
    for x0, x1, z0, z1 in (
        (-half, half, -half, -half + 0.20),
        (-half, half, half - 0.20, half),
        (-half, -half + 0.20, -half + 0.20, half - 0.20),
        (half - 0.20, half, -half + 0.20, half - 0.20),
    ):
        mb.box(x0, x1, 0.0, 0.05, z0, z1, "frame")
    mb.box(-0.10, 0.10, 0.0, 0.05, -half + 0.20, half - 0.20, "steel")
    # Two long light strips and corner vent grilles.
    for z0, z1 in ((-1.30, -0.72), (0.72, 1.30)):
        mb.box(-1.88, 1.88, 0.0, 0.045, z0, z1, "ceiling_light")
    for x0, x1 in ((-1.88, -1.10), (1.10, 1.88)):
        for z0, z1 in ((-2.24, -1.72), (1.72, 2.24)):
            mb.box(x0, x1, 0.0, 0.04, z0, z1, "vent")
    return mb


def build_wall_panel():
    mb = MeshBuilder()
    w = 2.5
    h = 5.0
    half_t = 0.09
    core = 0.07
    # Twin-sided 5 m wall tile: width on local X, height on Y, 18 cm on Z.
    mb.box(-w, w, 0.0, h, -core, core, "steel")
    for sx in (-1, 1):
        x0, x1 = sorted((sx * 2.34, sx * w))
        mb.box(x0, x1, 0.0, h, -half_t, half_t, "frame")
    mb.box(-2.34, 2.34, 0.0, 0.20, -half_t, half_t, "frame")
    mb.box(-2.34, 2.34, 4.80, h, -half_t, half_t, "frame")

    def face_strip(x0, x1, y0, y1, role):
        mb.box(x0, x1, y0, y1, core, half_t, role)
        mb.box(x0, x1, y0, y1, -half_t, -core, role)

    for x0, x1 in ((-1.95, -0.08), (0.08, 1.95)):
        face_strip(x0, x1, 1.15, 3.35, "blue")
    face_strip(-2.15, 2.15, 3.52, 3.65, "frame")
    face_strip(-2.15, 2.15, 0.30, 0.46, "dark")
    for x0, x1 in ((-1.65, -0.75), (0.75, 1.65)):
        face_strip(x0, x1, 0.62, 1.00, "vent")
    face_strip(-0.05, 0.05, 0.50, 4.70, "frame")
    face_strip(2.02, 2.20, 3.82, 4.12, "light")
    return mb


def build_wall_door_frame():
    mb = MeshBuilder()
    w = 2.5
    h = 5.0
    half_t = 0.09
    core = 0.07
    clear_half = 1.68
    frame_outer = 1.88
    clear_top = 4.50
    frame_top = 4.66
    # Wall tile with a centred 336 x 450 cm clear opening. The opening stays
    # clear; the jambs and header carry the frame, hazard stripes and status light.
    mb.box(-w, -frame_outer, 0.0, h, -core, core, "steel")
    mb.box(frame_outer, w, 0.0, h, -core, core, "steel")
    mb.box(-frame_outer, frame_outer, frame_top, h, -core, core, "steel")
    for sx in (-1, 1):
        x0, x1 = sorted((sx * clear_half, sx * frame_outer))
        mb.box(x0, x1, 0.0, frame_top, -0.085, 0.085, "frame")
    mb.box(-clear_half, clear_half, clear_top, frame_top, -0.085, 0.085, "frame")

    for sx in (-1, 1):
        x0, x1 = sorted((sx * 1.98, sx * 2.34))
        mb.box(x0, x1, 1.15, 3.35, core, half_t, "blue")
        mb.box(x0, x1, 1.15, 3.35, -half_t, -core, "blue")
        mb.box(x0, x1, 0.30, 0.46, core, half_t, "dark")
        mb.box(x0, x1, 0.30, 0.46, -half_t, -core, "dark")
        mb.box(x0, x1, 3.82, 4.12, core, half_t, "light")
        mb.box(x0, x1, 3.82, 4.12, -half_t, -core, "light")
        jx0, jx1 = sorted((sx * 1.70, sx * 1.78))
        mb.box(jx0, jx1, 0.28, 4.38, 0.085, half_t, "hazard")
        mb.box(jx0, jx1, 0.28, 4.38, -half_t, -0.085, "hazard")
    mb.box(-1.42, 1.42, 4.535, 4.615, 0.085, half_t, "hazard")
    mb.box(-1.42, 1.42, 4.535, 4.615, -half_t, -0.085, "hazard")
    mb.box(-1.86, 1.86, 4.72, 4.94, core, half_t, "hazard")
    mb.box(-1.86, 1.86, 4.72, 4.94, -half_t, -core, "hazard")
    return mb


def build_cargo_bay():
    mb = MeshBuilder()
    half = 4.0
    shell = 0.18
    inner = half - shell          # 3.82
    floor_y = SHELL               # 0.12
    ceil_y = 4.0 - SHELL          # 3.88
    port = 1.88
    mb.box(-half, half, 0.0, SHELL, -half, half, "floor")
    mb.box(-half, half, ceil_y, 4.0, -half, half, "ceiling")

    def wall_box(wall, n0, n1, a0, a1, y0, y1, role):
        if a1 <= a0 or n1 <= n0 or y1 <= y0:
            return
        if wall == "+x":
            mb.box(n0, n1, y0, y1, a0, a1, role)
        elif wall == "-x":
            mb.box(-n1, -n0, y0, y1, a0, a1, role)
        elif wall == "+z":
            mb.box(a0, a1, y0, y1, n0, n1, role)
        else:
            mb.box(a0, a1, y0, y1, -n1, -n0, role)

    for wall in ("+x", "-x", "+z", "-z"):
        # Wall piers either side of the 400 cm corridor port.
        for a0, a1 in ((-half, -port), (port, half)):
            wall_box(wall, inner, half, a0, a1, floor_y, ceil_y, "steel")
        # Port pilasters with hazard edge, threshold, floor guide.
        for sign in (-1, 1):
            pa0, pa1 = sorted((sign * port, sign * (port + 0.24)))
            wall_box(wall, inner - 0.12, inner, pa0, pa1, floor_y, ceil_y, "orange_frame")
            ha0, ha1 = sorted((sign * (port + 0.02), sign * (port + 0.20)))
            wall_box(wall, inner - 0.15, inner - 0.12, ha0, ha1, 0.26, 3.74, "hazard")
        wall_box(wall, inner - 0.26, half - 0.02, -port + 0.02, port - 0.02,
                 floor_y, floor_y + 0.018, "hazard")
        wall_box(wall, inner - 0.95, inner - 0.35, -0.09, 0.09,
                 floor_y, floor_y + 0.018, "blue")
        # Pier panelling, vents, cargo straps and orange band. Leave the
        # interior corner columns clear so faces do not overlap.
        for a0, a1 in ((-half, -port), (port, half)):
            if a0 < 0:
                a0, a1 = a0 + 0.40, a1 - 0.26
            else:
                a0, a1 = a0 + 0.26, a1 - 0.40
            mid = (a0 + a1) * 0.5
            wall_box(wall, inner - 0.05, inner, a0, a1, 2.12, 2.56, "orange")
            wall_box(wall, inner - 0.06, inner, a0 + 0.20, mid - 0.22, 0.56, 1.04, "vent")
            wall_box(wall, inner - 0.09, inner, mid - 0.08, mid + 0.08, 0.28, 3.70, "strap")
            wall_box(wall, inner - 0.05, inner, mid + 0.30, a1 - 0.20, 0.56, 1.04, "vent")

    # Corner columns trimmed to the four interior corners.
    for sx in (-1, 1):
        for sz in (-1, 1):
            x0, x1 = sorted((sx * (inner - 0.18), sx * inner))
            z0, z1 = sorted((sz * (inner - 0.18), sz * inner))
            mb.box(x0, x1, floor_y, ceil_y, z0, z1, "frame")

    # Central loading pad with hazard border.
    mb.box(-2.20, 2.20, floor_y, floor_y + 0.04, -2.20, 2.20, "steel")
    for z0, z1 in ((-2.34, -2.22), (2.22, 2.34)):
        mb.box(-2.34, 2.34, floor_y + 0.04, floor_y + 0.06, z0, z1, "hazard")
    for x0, x1 in ((-2.34, -2.22), (2.22, 2.34)):
        mb.box(x0, x1, floor_y + 0.04, floor_y + 0.06, -2.20, 2.20, "hazard")
    # Crossed cargo straps on the pad.
    for x in (-1.10, 1.10):
        mb.box(x - 0.08, x + 0.08, floor_y + 0.04, floor_y + 0.062, -2.12, 2.12, "strap")
    for z in (-1.10, 1.10):
        for x0, x1 in ((-2.12, -1.20), (-1.00, 1.00), (1.20, 2.12)):
            mb.box(x0, x1, floor_y + 0.04, floor_y + 0.066, z - 0.08, z + 0.08, "strap")

    # Ceiling structure: deep X beams, shallower Z beams, four light panels.
    for z in (-2.0, 0.0, 2.0):
        mb.box(-inner, inner, ceil_y - 0.20, ceil_y, z - 0.09, z + 0.09, "frame")
    for x in (-2.0, 2.0):
        mb.box(x - 0.08, x + 0.08, ceil_y - 0.12, ceil_y, -inner, inner, "frame")
    for cx in (-2.0, 2.0):
        for cz in (-1.0, 1.0):
            mb.box(cx - 0.72, cx + 0.72, ceil_y - 0.045, ceil_y, cz - 0.24, cz + 0.24, "light")
    return mb


def build_reactor_room_shell():
    """Empty 8 x 4 x 8 m reactor room shell: floor and four port walls only.

    There is no built-in central core and no roof cap, so a full-size reactor
    can stand in the middle of the room. The floor deck is 4 mm thick and flat
    so a reactor at scale 1 (392 cm tall) sits on it and stays under the 400 cm
    wall top.
    """
    mb = MeshBuilder()
    half = 4.0
    shell = 0.18
    inner = half - shell          # 3.82
    floor_y = 0.004              # 4 mm deck, leaves height for the scale 1 reactor
    wall_top = 4.0
    port = 1.88                  # 376 cm clear corridor port
    port_top = 3.76

    # Flat floor deck with no raised strips under the reactor footprint.
    mb.box(-half, half, 0.0, floor_y, -half, half, "floor")

    def wall_box(wall, n0, n1, a0, a1, y0, y1, role):
        if a1 <= a0 or n1 <= n0 or y1 <= y0:
            return
        if wall == "+x":
            mb.box(n0, n1, y0, y1, a0, a1, role)
        elif wall == "-x":
            mb.box(-n1, -n0, y0, y1, a0, a1, role)
        elif wall == "+z":
            mb.box(a0, a1, y0, y1, n0, n1, role)
        else:
            mb.box(a0, a1, y0, y1, -n1, -n0, role)

    for wall in ("+x", "-x", "+z", "-z"):
        # Wall piers either side of the 376 cm corridor port, plus the header above it.
        for a0, a1 in ((-half, -port), (port, half)):
            wall_box(wall, inner, half, a0, a1, floor_y, wall_top, "steel")
        wall_box(wall, inner, half, -port, port, port_top, wall_top, "steel")
        # Port pilasters with hazard edge, threshold and floor guide.
        for sign in (-1, 1):
            pa0, pa1 = sorted((sign * port, sign * (port + 0.24)))
            wall_box(wall, inner - 0.12, inner, pa0, pa1, floor_y, port_top, "orange_frame")
            ha0, ha1 = sorted((sign * (port + 0.02), sign * (port + 0.20)))
            wall_box(wall, inner - 0.15, inner - 0.12, ha0, ha1, 0.26, port_top - 0.26, "hazard")
        wall_box(wall, inner - 0.26, half - 0.02, -port + 0.02, port - 0.02,
                 floor_y, floor_y + 0.008, "hazard")
        wall_box(wall, inner - 0.12, inner, -port, port, port_top, port_top + 0.16, "orange_frame")

        # Pier access panels, vents, coolant pipes and blue accents stay on the walls.
        for a0, a1 in ((-half, -port), (port, half)):
            if a0 < 0:
                a0, a1 = a0 + 0.40, a1 - 0.26
            else:
                a0, a1 = a0 + 0.26, a1 - 0.40
            mid = (a0 + a1) * 0.5
            wall_box(wall, inner - 0.04, inner, a0 + 0.16, mid - 0.22, 0.96, 3.12, "frame")
            wall_box(wall, inner - 0.055, inner, a0 + 0.24, mid - 0.30, 1.04, 3.04, "blue")
            wall_box(wall, inner - 0.06, inner, a0 + 0.36, mid - 0.42, 1.20, 1.70, "console")
            wall_box(wall, inner - 0.06, inner, a0 + 0.36, mid - 0.42, 2.70, 2.90, "light")
            wall_box(wall, inner - 0.05, inner, a0 + 0.16, a1 - 0.16, 2.06, 2.22, "orange")
            wall_box(wall, inner - 0.055, inner, mid + 0.10, mid + 0.34, 0.62, 1.02, "vent")
            wall_box(wall, inner - 0.11, inner, mid + 0.46, mid + 0.58, 0.24, 3.52, "steel")
            wall_box(wall, inner - 0.13, inner, mid + 0.50, mid + 0.54, 0.34, 3.42, "blue")
            wall_box(wall, inner - 0.05, inner, a0, a1, floor_y, floor_y + 0.16, "dark")

    # Corner columns trimmed to the four interior corners. No roof or center core is built.
    for sx in (-1, 1):
        for sz in (-1, 1):
            x0, x1 = sorted((sx * (inner - 0.18), sx * inner))
            z0, z1 = sorted((sz * (inner - 0.18), sz * inner))
            mb.box(x0, x1, floor_y, wall_top, z0, z1, "frame")
    return mb


MODULE_BUILDERS = (
    ("station_corridor_straight", (5.0, 5.0, 5.0), build_corridor_straight_500),
    ("station_corridor_corner", (5.0, 5.0, 5.0), build_corridor_corner_500),
    ("station_junction_t", (5.0, 5.0, 5.0), build_junction_t_500),
    ("station_junction_cross", (5.0, 5.0, 5.0), build_junction_cross_500),
    ("station_airlock", (5.0, 5.0, 5.0), build_airlock_500),
    ("station_airlock_door", (0.225, 4.275, 4.2), build_airlock_door_500),
    ("station_floor_panel", (5.0, 0.15, 5.0), build_floor_panel),
    ("station_ceiling_panel", (5.0, 0.30, 5.0), build_ceiling_panel),
    ("station_wall_bulkhead", (5.0, 5.0, 0.18), build_wall_panel),
    ("station_wall_door_frame", (5.0, 5.0, 0.18), build_wall_door_frame),
    ("station_cargo_bay", (8.0, 4.0, 8.0), build_cargo_bay),
    ("station_reactor_room_shell", (8.0, 4.0, 8.0), build_reactor_room_shell),
)


def write_glb(path, name, mb, atlas_png, expected_size):
    positions = [tuple(round(value, 5) for value in p) for p in mb.positions]
    normals = [tuple(round(value, 5) for value in n) for n in mb.normals]
    uvs = [tuple(round(value, 6) for value in uv) for uv in mb.uvs]
    indices = list(mb.indices)

    min_v = [min(p[axis] for p in positions) for axis in range(3)]
    max_v = [max(p[axis] for p in positions) for axis in range(3)]
    size = tuple(round(max_v[axis] - min_v[axis], 4) for axis in range(3))
    if size != expected_size:
        raise RuntimeError("%s bounds %s, expected %s" % (name, size, expected_size))
    if abs(min_v[1]) > 1e-4 or abs(min_v[0] + max_v[0]) > 1e-4 or abs(min_v[2] + max_v[2]) > 1e-4:
        raise RuntimeError("%s is not centred on X/Z with its base at Y=0: %s..%s" % (
            name, min_v, max_v))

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
        "asset": {"version": "2.0", "generator": "AetherwakeEmpires station kit rebuild"},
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
                "metallicFactor": 0.55,
                "roughnessFactor": 0.6,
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

    print("%s: %d verts, %d tris, bounds %.2f x %.2f x %.2f m -> %s" % (
        name, len(positions), len(indices) // 3, size[0], size[2], size[1], path))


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
    for asset_id, expected_size, builder in MODULE_BUILDERS:
        if only is not None and asset_id not in only:
            continue
        mesh = builder()
        write_glb(OUTPUT_DIR / (asset_id + ".glb"), asset_id, mesh, atlas_png, expected_size)
        stale_fbx = OUTPUT_DIR / (asset_id + ".fbx")
        if stale_fbx.exists():
            stale_fbx.unlink()
            print("%s: removed stale FBX fallback %s" % (asset_id, stale_fbx))
        built += 1
    print("station kit geometry rebuilt: %d modules" % built)


if __name__ == "__main__":
    main()
