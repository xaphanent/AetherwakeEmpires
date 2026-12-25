// Bakes the MiniBoss base color texture for the rig UV atlas from the MiniBoss 60k remesh
// texture, so the bake survives a rig re-import.
//
// The MiniBoss rig GLB has no texture of its own: the 300k remesh has none and the 60k
// remesh atlas does not fit the rig UVs. This script:
// - maps the rig mesh back into the 60k remesh space (the rig is the 300k remesh scaled and
//   shifted up so its feet sit at 0),
// - rasterizes the rig mesh in its own UV atlas to get the rig surface point of each texel,
// - finds the nearest point on the 60k remesh surface, samples the 60k base color texture
//   there, and writes the result into a 2048x2048 base color PNG,
// - embeds that PNG as Image_BaseColor in the rig GLB, so import_enemy_assets.py assigns
//   MI_<RigName> with T_<RigName>_BaseColor like every other enemy rig.
//
// Run from the project root after a MiniBoss rig re-import, before the enemy import:
//   node Scripts/Python/transfer_miniboss_texture.js [rig.glb] [remesh60k.glb] [basecolor.png]
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');

const PROJECT_ROOT = path.resolve(__dirname, '..', '..');
const RIG_DIR = path.join(PROJECT_ROOT, 'Saved', 'AssetGen', 'enemy_rigs');
const DEFAULT_RIG = path.join(RIG_DIR, 'alien_robot_miniboss_rigged.glb');
const DEFAULT_REMESH = path.join(RIG_DIR, 'alien_robot_miniboss_remesh60000.glb');
const DEFAULT_PNG = path.join(RIG_DIR, 'alien_robot_miniboss_basecolor.png');
const BAKE_SIZE = 2048;
const DILATE_PASSES = 4; // edge fill so mip levels do not pull in black outside the UV islands

const COMPONENTS = {5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4};
const COUNTS = {SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4, MAT4: 16};

function readGlb(file) {
  const data = fs.readFileSync(file);
  if (data.toString('ascii', 0, 4) !== 'glTF') {
    throw new Error('not a GLB file: ' + file);
  }
  let offset = 12;
  let doc = null;
  let bin = Buffer.alloc(0);
  while (offset + 8 <= data.length) {
    const length = data.readUInt32LE(offset);
    const kind = data.toString('ascii', offset + 4, offset + 8);
    const chunk = data.subarray(offset + 8, offset + 8 + length);
    if (kind === 'JSON') {
      doc = JSON.parse(chunk.toString('utf8'));
    } else if (kind === 'BIN\0') {
      bin = chunk;
    }
    offset += 8 + length;
  }
  if (!doc) {
    throw new Error('GLB has no JSON chunk: ' + file);
  }
  return {doc, bin};
}

function writeGlb(file, doc, bin) {
  const json = Buffer.from(JSON.stringify(doc), 'utf8');
  const jsonPad = (4 - (json.length % 4)) % 4;
  const jsonChunk = Buffer.concat([json, Buffer.alloc(jsonPad, 0x20)]);
  const binPad = (4 - (bin.length % 4)) % 4;
  const binChunk = Buffer.concat([bin, Buffer.alloc(binPad, 0)]);
  const header = Buffer.alloc(12);
  header.write('glTF', 0, 'ascii');
  header.writeUInt32LE(2, 4);
  header.writeUInt32LE(12 + 8 + jsonChunk.length + 8 + binChunk.length, 8);
  const jh = Buffer.alloc(8);
  jh.writeUInt32LE(jsonChunk.length, 0);
  jh.write('JSON', 4, 'ascii');
  const bh = Buffer.alloc(8);
  bh.writeUInt32LE(binChunk.length, 0);
  bh.writeUInt32LE(0x004E4942, 4);
  fs.writeFileSync(file, Buffer.concat([header, jh, jsonChunk, bh, binChunk]));
}

function readAccessor(g, index) {
  const acc = g.doc.accessors[index];
  const view = g.doc.bufferViews[acc.bufferView];
  const count = COUNTS[acc.type];
  const size = COMPONENTS[acc.componentType];
  if (!count || !size) {
    throw new Error('unsupported accessor ' + index);
  }
  const stride = view.byteStride || count * size;
  const start = (view.byteOffset || 0) + (acc.byteOffset || 0);
  const out = new Float64Array(acc.count * count);
  for (let i = 0; i < acc.count; i++) {
    const at = start + i * stride;
    for (let c = 0; c < count; c++) {
      const p = at + c * size;
      let v;
      if (acc.componentType === 5126) v = g.bin.readFloatLE(p);
      else if (acc.componentType === 5125) v = g.bin.readUInt32LE(p);
      else if (acc.componentType === 5123) v = g.bin.readUInt16LE(p);
      else if (acc.componentType === 5122) v = g.bin.readInt16LE(p);
      else if (acc.componentType === 5121) v = g.bin.readUInt8(p);
      else v = g.bin.readInt8(p);
      out[i * count + c] = v;
    }
  }
  return {data: out, count, components: count, accessor: acc};
}

function readPrimitive(g, primitiveIndex) {
  const primitive = g.doc.meshes[0].primitives[primitiveIndex || 0];
  const position = readAccessor(g, primitive.attributes.POSITION);
  const uv = readAccessor(g, primitive.attributes.TEXCOORD_0);
  const indices = readAccessor(g, primitive.indices);
  return {position, uv, indices};
}

function imageBytes(g, imageIndex) {
  const image = g.doc.images[imageIndex];
  const view = g.doc.bufferViews[image.bufferView];
  const start = view.byteOffset || 0;
  return g.bin.subarray(start, start + view.byteLength);
}

// ---- PNG decode / encode (8-bit, non-interlaced, RGB or RGBA) ----
function decodePng(buf) {
  let offset = 8;
  let header = null;
  const idat = [];
  while (offset + 8 <= buf.length) {
    const length = buf.readUInt32BE(offset);
    const type = buf.toString('ascii', offset + 4, offset + 8);
    const data = buf.subarray(offset + 8, offset + 8 + length);
    if (type === 'IHDR') {
      header = {width: data.readUInt32BE(0), height: data.readUInt32BE(4), depth: data[8], colorType: data[9], interlace: data[12]};
    } else if (type === 'IDAT') {
      idat.push(data);
    } else if (type === 'IEND') {
      break;
    }
    offset += 12 + length;
  }
  if (!header || header.depth !== 8 || header.interlace !== 0 || (header.colorType !== 2 && header.colorType !== 6)) {
    throw new Error('unsupported PNG format');
  }
  const channels = header.colorType === 6 ? 4 : 3;
  const raw = zlib.inflateSync(Buffer.concat(idat));
  const stride = header.width * channels;
  const scan = Buffer.alloc(stride * header.height);
  let pos = 0;
  for (let y = 0; y < header.height; y++) {
    const filter = raw[pos++];
    for (let x = 0; x < stride; x++) {
      const value = raw[pos++];
      const a = x >= channels ? scan[y * stride + x - channels] : 0;
      const b = y > 0 ? scan[(y - 1) * stride + x] : 0;
      const c = x >= channels && y > 0 ? scan[(y - 1) * stride + x - channels] : 0;
      let out;
      if (filter === 0) out = value;
      else if (filter === 1) out = value + a;
      else if (filter === 2) out = value + b;
      else if (filter === 3) out = value + ((a + b) >> 1);
      else {
        const p = a + b - c;
        const pa = Math.abs(p - a);
        const pb = Math.abs(p - b);
        const pc = Math.abs(p - c);
        out = value + (pa <= pb && pa <= pc ? a : (pb <= pc ? b : c));
      }
      scan[y * stride + x] = out & 255;
    }
  }
  const rgb = new Uint8Array(header.width * header.height * 3);
  for (let i = 0, n = header.width * header.height; i < n; i++) {
    rgb[i * 3] = scan[i * channels];
    rgb[i * 3 + 1] = scan[i * channels + 1];
    rgb[i * 3 + 2] = scan[i * channels + 2];
  }
  return {width: header.width, height: header.height, rgb};
}

function crc32(buf) {
  let c = 0xFFFFFFFF;
  for (let i = 0; i < buf.length; i++) {
    c ^= buf[i];
    for (let k = 0; k < 8; k++) {
      c = (c >>> 1) ^ (0xEDB88320 & -(c & 1));
    }
  }
  return (c ^ 0xFFFFFFFF) >>> 0;
}

function chunk(type, data) {
  const length = Buffer.alloc(4);
  length.writeUInt32BE(data.length, 0);
  const body = Buffer.concat([Buffer.from(type, 'ascii'), data]);
  const crc = Buffer.alloc(4);
  crc.writeUInt32BE(crc32(body), 0);
  return Buffer.concat([length, body, crc]);
}

function encodePngRgb(width, height, rgb) {
  const stride = width * 3;
  const raw = Buffer.alloc((stride + 1) * height);
  for (let y = 0; y < height; y++) {
    raw[y * (stride + 1)] = 0;
    Buffer.from(rgb.buffer, rgb.byteOffset + y * stride, stride).copy(raw, y * (stride + 1) + 1);
  }
  const ihdr = Buffer.alloc(13);
  ihdr.writeUInt32BE(width, 0);
  ihdr.writeUInt32BE(height, 4);
  ihdr[8] = 8;
  ihdr[9] = 2;
  ihdr[10] = 0;
  ihdr[11] = 0;
  ihdr[12] = 0;
  return Buffer.concat([
    Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]),
    chunk('IHDR', ihdr),
    chunk('IDAT', zlib.deflateSync(raw, {level: 9})),
    chunk('IEND', Buffer.alloc(0)),
  ]);
}

// ---- Nearest point on a triangle (Ericson, Real-Time Collision Detection) ----
function closestOnTriangle(px, py, pz, ax, ay, az, bx, by, bz, cx, cy, cz, out) {
  const abx = bx - ax, aby = by - ay, abz = bz - az;
  const acx = cx - ax, acy = cy - ay, acz = cz - az;
  const apx = px - ax, apy = py - ay, apz = pz - az;
  const d1 = abx * apx + aby * apy + abz * apz;
  const d2 = acx * apx + acy * apy + acz * apz;
  if (d1 <= 0 && d2 <= 0) {
    out.d2 = apx * apx + apy * apy + apz * apz;
    out.u = 1; out.v = 0; out.w = 0;
    return out;
  }
  const bpx = px - bx, bpy = py - by, bpz = pz - bz;
  const d3 = abx * bpx + aby * bpy + abz * bpz;
  const d4 = acx * bpx + acy * bpy + acz * bpz;
  if (d3 >= 0 && d4 <= d3) {
    out.d2 = bpx * bpx + bpy * bpy + bpz * bpz;
    out.u = 0; out.v = 1; out.w = 0;
    return out;
  }
  const vc = d1 * d4 - d3 * d2;
  if (vc <= 0 && d1 >= 0 && d3 <= 0) {
    const v = d1 / (d1 - d3);
    const qx = ax + abx * v, qy = ay + aby * v, qz = az + abz * v;
    out.d2 = (px - qx) * (px - qx) + (py - qy) * (py - qy) + (pz - qz) * (pz - qz);
    out.u = 1 - v; out.v = v; out.w = 0;
    return out;
  }
  const cpx = px - cx, cpy = py - cy, cpz = pz - cz;
  const d5 = abx * cpx + aby * cpy + abz * cpz;
  const d6 = acx * cpx + acy * cpy + acz * cpz;
  if (d6 >= 0 && d5 <= d6) {
    out.d2 = cpx * cpx + cpy * cpy + cpz * cpz;
    out.u = 0; out.v = 0; out.w = 1;
    return out;
  }
  const vb = d5 * d2 - d1 * d6;
  if (vb <= 0 && d2 >= 0 && d6 <= 0) {
    const w = d2 / (d2 - d6);
    const qx = ax + acx * w, qy = ay + acy * w, qz = az + acz * w;
    out.d2 = (px - qx) * (px - qx) + (py - qy) * (py - qy) + (pz - qz) * (pz - qz);
    out.u = 1 - w; out.v = 0; out.w = w;
    return out;
  }
  const va = d3 * d6 - d5 * d4;
  if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
    const w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
    const qx = bx + (cx - bx) * w, qy = by + (cy - by) * w, qz = bz + (cz - bz) * w;
    out.d2 = (px - qx) * (px - qx) + (py - qy) * (py - qy) + (pz - qz) * (pz - qz);
    out.u = 0; out.v = 1 - w; out.w = w;
    return out;
  }
  const denom = 1 / (va + vb + vc);
  const v = vb * denom;
  const w = vc * denom;
  const qx = ax + abx * v + acx * w, qy = ay + aby * v + acy * w, qz = az + abz * v + acz * w;
  out.d2 = (px - qx) * (px - qx) + (py - qy) * (py - qy) + (pz - qz) * (pz - qz);
  out.u = 1 - v - w; out.v = v; out.w = w;
  return out;
}

function bake(rigPath, remeshPath, size) {
  const rig = readGlb(rigPath);
  const remesh = readGlb(remeshPath);
  const rigMesh = readPrimitive(rig, 0);
  const remeshMesh = readPrimitive(remesh, 0);
  const texture = decodePng(imageBytes(remesh, 0));

  // The rig mesh is the 300k remesh scaled and shifted up so the feet sit at 0. The 60k
  // remesh is in the same space as the 300k remesh, so map rig points by the bounds ratio.
  const rigAcc = rigMesh.position.accessor;
  const remeshAcc = remeshMesh.position.accessor;
  const m = [];
  for (let c = 0; c < 3; c++) {
    const rigCenter = (rigAcc.min[c] + rigAcc.max[c]) / 2;
    const remeshCenter = (remeshAcc.min[c] + remeshAcc.max[c]) / 2;
    m.push({rigCenter, remeshCenter, factor: (remeshAcc.max[c] - remeshAcc.min[c]) / (rigAcc.max[c] - rigAcc.min[c])});
  }
  const mapToRemesh = (x, y, z) => [
    m[0].remeshCenter + (x - m[0].rigCenter) * m[0].factor,
    m[1].remeshCenter + (y - m[1].rigCenter) * m[1].factor,
    m[2].remeshCenter + (z - m[2].rigCenter) * m[2].factor,
  ];

  // 60k remesh triangles in remesh space.
  const rp = remeshMesh.position.data;
  const ru = remeshMesh.uv.data;
  const ri = remeshMesh.indices.data;
  const triCount = ri.length / 3;
  const tri = new Float64Array(triCount * 9); // ax,ay,az,bx,by,bz,cx,cy,cz
  const triUv = new Float64Array(triCount * 6);
  let minX = Infinity, minY = Infinity, minZ = Infinity;
  let maxX = -Infinity, maxY = -Infinity, maxZ = -Infinity;
  for (let t = 0; t < triCount; t++) {
    for (let k = 0; k < 3; k++) {
      const v = ri[t * 3 + k];
      const x = rp[v * 3], y = rp[v * 3 + 1], z = rp[v * 3 + 2];
      tri[t * 9 + k * 3] = x;
      tri[t * 9 + k * 3 + 1] = y;
      tri[t * 9 + k * 3 + 2] = z;
      triUv[t * 6 + k * 2] = ru[v * 2];
      triUv[t * 6 + k * 2 + 1] = ru[v * 2 + 1];
      if (x < minX) minX = x; if (x > maxX) maxX = x;
      if (y < minY) minY = y; if (y > maxY) maxY = y;
      if (z < minZ) minZ = z; if (z > maxZ) maxZ = z;
    }
  }

  // Uniform grid over the remesh triangles.
  const pad = 0.01;
  minX -= pad; minY -= pad; minZ -= pad;
  maxX += pad; maxY += pad; maxZ += pad;
  const cell = Math.max(0.01, Math.max(maxX - minX, maxY - minY, maxZ - minZ) / 60.0);
  const gx = Math.max(1, Math.ceil((maxX - minX) / cell));
  const gy = Math.max(1, Math.ceil((maxY - minY) / cell));
  const gz = Math.max(1, Math.ceil((maxZ - minZ) / cell));
  const cells = new Array(gx * gy * gz);
  const cellIndex = (ix, iy, iz) => (iz * gy + iy) * gx + ix;
  for (let t = 0; t < triCount; t++) {
    const o = t * 9;
    const x0 = Math.max(0, Math.floor((Math.min(tri[o], tri[o + 3], tri[o + 6]) - minX) / cell));
    const x1 = Math.min(gx - 1, Math.floor((Math.max(tri[o], tri[o + 3], tri[o + 6]) - minX) / cell));
    const y0 = Math.max(0, Math.floor((Math.min(tri[o + 1], tri[o + 4], tri[o + 7]) - minY) / cell));
    const y1 = Math.min(gy - 1, Math.floor((Math.max(tri[o + 1], tri[o + 4], tri[o + 7]) - minY) / cell));
    const z0 = Math.max(0, Math.floor((Math.min(tri[o + 2], tri[o + 5], tri[o + 8]) - minZ) / cell));
    const z1 = Math.min(gz - 1, Math.floor((Math.max(tri[o + 2], tri[o + 5], tri[o + 8]) - minZ) / cell));
    for (let iz = z0; iz <= z1; iz++) {
      for (let iy = y0; iy <= y1; iy++) {
        for (let ix = x0; ix <= x1; ix++) {
          const ci = cellIndex(ix, iy, iz);
          if (cells[ci]) cells[ci].push(t);
          else cells[ci] = [t];
        }
      }
    }
  }

  const hit = {d2: 0, u: 0, v: 0, w: 0};
  const nearest = (x, y, z) => {
    const cx = Math.floor((x - minX) / cell);
    const cy = Math.floor((y - minY) / cell);
    const cz = Math.floor((z - minZ) / cell);
    let best = Infinity;
    let bestU = 0, bestV = 0, bestW = 0;
    let bestT = -1;
    const maxRing = Math.max(gx, gy, gz);
    for (let r = 0; r <= maxRing; r++) {
      const x0 = Math.max(0, cx - r), x1 = Math.min(gx - 1, cx + r);
      const y0 = Math.max(0, cy - r), y1 = Math.min(gy - 1, cy + r);
      const z0 = Math.max(0, cz - r), z1 = Math.min(gz - 1, cz + r);
      for (let iz = z0; iz <= z1; iz++) {
        for (let iy = y0; iy <= y1; iy++) {
          for (let ix = x0; ix <= x1; ix++) {
            if (r > 0 && Math.max(Math.abs(ix - cx), Math.abs(iy - cy), Math.abs(iz - cz)) !== r) continue;
            const list = cells[cellIndex(ix, iy, iz)];
            if (!list) continue;
            for (let n = 0; n < list.length; n++) {
              const t = list[n];
              const o = t * 9;
              closestOnTriangle(x, y, z, tri[o], tri[o + 1], tri[o + 2], tri[o + 3], tri[o + 4], tri[o + 5],
                tri[o + 6], tri[o + 7], tri[o + 8], hit);
              if (hit.d2 < best) {
                best = hit.d2;
                bestU = hit.u; bestV = hit.v; bestW = hit.w;
                bestT = t;
              }
            }
          }
        }
      }
      if (bestT >= 0 && Math.sqrt(best) <= r * cell) {
        break;
      }
    }
    return bestT < 0 ? null : {t: bestT, u: bestU, v: bestV, w: bestW};
  };

  // Rasterize the rig mesh in its UV atlas; each covered texel stores the rig surface point
  // (in remesh space) at that texel.
  const positions = rigMesh.position.data;
  const uvs = rigMesh.uv.data;
  const indices = rigMesh.indices.data;
  const rigTris = indices.length / 3;
  const texels = size * size;
  const covered = new Uint8Array(texels);
  const pointMap = new Float32Array(texels * 3);
  for (let t = 0; t < rigTris; t++) {
    const i0 = indices[t * 3], i1 = indices[t * 3 + 1], i2 = indices[t * 3 + 2];
    const u0 = uvs[i0 * 2], v0 = uvs[i0 * 2 + 1];
    const u1 = uvs[i1 * 2], v1 = uvs[i1 * 2 + 1];
    const u2 = uvs[i2 * 2], v2 = uvs[i2 * 2 + 1];
    const x0 = u0 * size, y0 = v0 * size;
    const x1 = u1 * size, y1 = v1 * size;
    const x2 = u2 * size, y2 = v2 * size;
    const den = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
    if (Math.abs(den) < 1e-12) continue;
    const minPX = Math.max(0, Math.floor(Math.min(x0, x1, x2)));
    const maxPX = Math.min(size - 1, Math.ceil(Math.max(x0, x1, x2)));
    const minPY = Math.max(0, Math.floor(Math.min(y0, y1, y2)));
    const maxPY = Math.min(size - 1, Math.ceil(Math.max(y0, y1, y2)));
    const p0 = mapToRemesh(positions[i0 * 3], positions[i0 * 3 + 1], positions[i0 * 3 + 2]);
    const p1 = mapToRemesh(positions[i1 * 3], positions[i1 * 3 + 1], positions[i1 * 3 + 2]);
    const p2 = mapToRemesh(positions[i2 * 3], positions[i2 * 3 + 1], positions[i2 * 3 + 2]);
    for (let py = minPY; py <= maxPY; py++) {
      const cy = py + 0.5;
      for (let px = minPX; px <= maxPX; px++) {
        const cx = px + 0.5;
        const a = ((y1 - y2) * (cx - x2) + (x2 - x1) * (cy - y2)) / den;
        const b = ((y2 - y0) * (cx - x2) + (x0 - x2) * (cy - y2)) / den;
        const c = 1 - a - b;
        if (a < -1e-6 || b < -1e-6 || c < -1e-6) continue;
        const idx = py * size + px;
        covered[idx] = 1;
        pointMap[idx * 3] = a * p0[0] + b * p1[0] + c * p2[0];
        pointMap[idx * 3 + 1] = a * p0[1] + b * p1[1] + c * p2[1];
        pointMap[idx * 3 + 2] = a * p0[2] + b * p1[2] + c * p2[2];
      }
    }
  }

  // Sample the 60k base color texture.
  const tw = texture.width, th = texture.height, trgb = texture.rgb;
  const sample = (u, v, out) => {
    let fx = u * tw - 0.5, fy = v * th - 0.5;
    let x0 = Math.floor(fx), y0 = Math.floor(fy);
    const tx = fx - x0, ty = fy - y0;
    let x1 = x0 + 1, y1 = y0 + 1;
    const wrap = (a, n) => ((a % n) + n) % n;
    x0 = wrap(x0, tw); x1 = wrap(x1, tw); y0 = wrap(y0, th); y1 = wrap(y1, th);
    const i00 = (y0 * tw + x0) * 3, i10 = (y0 * tw + x1) * 3, i01 = (y1 * tw + x0) * 3, i11 = (y1 * tw + x1) * 3;
    for (let c = 0; c < 3; c++) {
      const top = trgb[i00 + c] * (1 - tx) + trgb[i10 + c] * tx;
      const bot = trgb[i01 + c] * (1 - tx) + trgb[i11 + c] * tx;
      out[c] = Math.round(top * (1 - ty) + bot * ty);
    }
  };

  const rgb = new Uint8Array(texels * 3);
  const filled = new Uint8Array(covered); // covered texels are baked; uncovered texels stay black
  let painted = 0;
  let misses = 0;
  const color = [0, 0, 0];
  for (let i = 0; i < texels; i++) {
    if (!covered[i]) continue; // uncovered texels stay black
    const hitInfo = nearest(pointMap[i * 3], pointMap[i * 3 + 1], pointMap[i * 3 + 2]);
    if (!hitInfo) {
      misses++;
      continue;
    }
    const o = hitInfo.t * 6;
    const u = hitInfo.u * triUv[o] + hitInfo.v * triUv[o + 2] + hitInfo.w * triUv[o + 4];
    const v = hitInfo.u * triUv[o + 1] + hitInfo.v * triUv[o + 3] + hitInfo.w * triUv[o + 5];
    sample(u, v, color);
    rgb[i * 3] = color[0];
    rgb[i * 3 + 1] = color[1];
    rgb[i * 3 + 2] = color[2];
    painted++;
  }
  const dilated = dilate(rgb, size, filled, DILATE_PASSES);
  return {rgb, size, painted, misses, covered: painted + misses, dilated, textureWidth: tw};
}

// Fills the ring of texels around the baked area for a few passes; each new texel takes the
// rounded average of its filled 8-neighbors from the previous pass.
function dilate(rgb, size, filled, passes) {
  const added = [];
  const values = [];
  let total = 0;
  for (let pass = 0; pass < passes; pass++) {
    added.length = 0;
    values.length = 0;
    for (let y = 0; y < size; y++) {
      for (let x = 0; x < size; x++) {
        const i = y * size + x;
        if (filled[i]) continue;
        let r = 0, g = 0, b = 0, n = 0;
        for (let dy = -1; dy <= 1; dy++) {
          const ny = y + dy;
          if (ny < 0 || ny >= size) continue;
          for (let dx = -1; dx <= 1; dx++) {
            if (!dx && !dy) continue;
            const nx = x + dx;
            if (nx < 0 || nx >= size) continue;
            const j = ny * size + nx;
            if (!filled[j]) continue;
            r += rgb[j * 3];
            g += rgb[j * 3 + 1];
            b += rgb[j * 3 + 2];
            n++;
          }
        }
        if (n > 0) {
          added.push(i);
          values.push(Math.round(r / n), Math.round(g / n), Math.round(b / n));
        }
      }
    }
    if (added.length === 0) break;
    for (let k = 0; k < added.length; k++) {
      const i = added[k];
      rgb[i * 3] = values[k * 3];
      rgb[i * 3 + 1] = values[k * 3 + 1];
      rgb[i * 3 + 2] = values[k * 3 + 2];
      filled[i] = 1;
    }
    total += added.length;
  }
  return total;
}

function embedBaseColor(rigPath, png) {
  const g = readGlb(rigPath);
  const doc = g.doc;
  const bin = g.bin;
  const oldImageViews = new Set();
  for (const image of doc.images || []) {
    if (image.bufferView !== undefined) oldImageViews.add(image.bufferView);
  }
  const parts = [];
  let offset = 0;
  const newViews = [];
  const indexMap = new Map();
  for (let i = 0; i < doc.bufferViews.length; i++) {
    if (oldImageViews.has(i)) continue;
    const view = doc.bufferViews[i];
    const pad = (4 - (offset % 4)) % 4;
    if (pad) {
      parts.push(Buffer.alloc(pad));
      offset += pad;
    }
    const start = view.byteOffset || 0;
    const bytes = Buffer.from(bin.subarray(start, start + view.byteLength));
    newViews.push(Object.assign({}, view, {buffer: 0, byteOffset: offset}));
    indexMap.set(i, newViews.length - 1);
    parts.push(bytes);
    offset += bytes.length;
  }
  const pad = (4 - (offset % 4)) % 4;
  if (pad) {
    parts.push(Buffer.alloc(pad));
    offset += pad;
  }
  newViews.push({buffer: 0, byteOffset: offset, byteLength: png.length});
  parts.push(png);
  offset += png.length;
  const imageView = newViews.length - 1;
  const newBin = Buffer.concat(parts, offset);

  for (const accessor of doc.accessors || []) {
    if (accessor.bufferView !== undefined) accessor.bufferView = indexMap.get(accessor.bufferView);
    if (accessor.sparse) {
      accessor.sparse.indices.bufferView = indexMap.get(accessor.sparse.indices.bufferView);
      accessor.sparse.values.bufferView = indexMap.get(accessor.sparse.values.bufferView);
    }
  }
  doc.bufferViews = newViews;
  doc.buffers = [{byteLength: newBin.length}];
  doc.images = [{name: 'Image_BaseColor', mimeType: 'image/png', bufferView: imageView}];
  doc.textures = [{source: 0}];
  delete doc.samplers;
  for (const material of doc.materials || []) {
    const pbr = material.pbrMetallicRoughness || (material.pbrMetallicRoughness = {});
    pbr.baseColorTexture = {index: 0};
    delete pbr.metallicRoughnessTexture;
    delete material.normalTexture;
    delete material.occlusionTexture;
    delete material.emissiveTexture;
  }
  writeGlb(rigPath, doc, newBin);
}

function main() {
  const rigPath = process.argv[2] ? path.resolve(process.argv[2]) : DEFAULT_RIG;
  const remeshPath = process.argv[3] ? path.resolve(process.argv[3]) : DEFAULT_REMESH;
  const pngPath = process.argv[4] ? path.resolve(process.argv[4]) : DEFAULT_PNG;
  const start = Date.now();
  console.log('baking MiniBoss base color', BAKE_SIZE + 'x' + BAKE_SIZE, 'from', path.basename(remeshPath));
  const result = bake(rigPath, remeshPath, BAKE_SIZE);
  const png = encodePngRgb(result.size, result.size, result.rgb);
  fs.writeFileSync(pngPath, png);
  embedBaseColor(rigPath, png);
  console.log('baked', result.painted, 'texels (' + result.misses + ' misses of', result.covered + ' covered), dilated', result.dilated, 'edge texels',
    'from 60k texture', result.textureWidth + 'x' + result.textureWidth);
  console.log('wrote', pngPath, '(' + png.length + ' bytes)');
  console.log('embedded Image_BaseColor in', rigPath);
  console.log('done in', ((Date.now() - start) / 1000).toFixed(1) + ' s');
}

main();
