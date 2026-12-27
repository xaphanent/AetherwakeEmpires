// Ground the character's feet on the animation floor.
//
// Reads a rigged mesh + skeleton + clips GLB, measures the lowest sole vertex of the
// skinned foot mesh at every animation key, and shifts the pelvis translation so:
//   - Walk, idle, crouch, stance and cover-walk clips have the lowest sole on the floor
//     in every frame.
//   - Run, sprint, charge and vault clips keep their airborne frames, while the foot
//     still touches the floor on contact frames and never sinks below it.
//
// Usage:
//   node ground_animations.js <in.glb> <out.glb>
//   node ground_animations.js --check <in.glb>
'use strict';
const fs = require('fs');

const COMP_COUNT = { SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4, MAT2: 4, MAT3: 9, MAT4: 16 };
const COMP_SIZE = { 5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4 };

function loadGlb(path) {
  const data = fs.readFileSync(path);
  let off = 12, json = null, bin = null;
  while (off < data.length) {
    const len = data.readUInt32LE(off), type = data.readUInt32LE(off + 4);
    off += 8;
    const chunk = data.subarray(off, off + len);
    if (type === 0x4e4f534a) json = JSON.parse(chunk.toString('utf8'));
    else if (type === 0x004e4942) bin = Buffer.from(chunk);
    off += len;
  }
  if (!json || !bin) throw new Error('missing JSON or BIN chunk in ' + path);
  return { json, bin };
}

function writeGlb(path, json, bin) {
  const pad = (4 - (bin.length % 4)) % 4;
  const binBuf = pad ? Buffer.concat([bin, Buffer.alloc(pad)]) : bin;
  json.buffers[0].byteLength = binBuf.length;
  let jsonStr = JSON.stringify(json);
  while (jsonStr.length % 4) jsonStr += ' ';
  const jsonBuf = Buffer.from(jsonStr, 'utf8');
  const total = 12 + 8 + jsonBuf.length + 8 + binBuf.length;
  const head = Buffer.alloc(12);
  head.writeUInt32LE(0x46546c67, 0);
  head.writeUInt32LE(2, 4);
  head.writeUInt32LE(total, 8);
  const jh = Buffer.alloc(8);
  jh.writeUInt32LE(jsonBuf.length, 0);
  jh.writeUInt32LE(0x4e4f534a, 4);
  const bh = Buffer.alloc(8);
  bh.writeUInt32LE(binBuf.length, 0);
  bh.writeUInt32LE(0x004e4942, 4);
  fs.writeFileSync(path, Buffer.concat([head, jh, jsonBuf, bh, binBuf]));
}

function accessorInfo(json, index) {
  const acc = json.accessors[index];
  const view = json.bufferViews[acc.bufferView];
  return {
    acc, view,
    comps: COMP_COUNT[acc.type],
    size: COMP_SIZE[acc.componentType],
    base: (view.byteOffset || 0) + (acc.byteOffset || 0),
    stride: view.byteStride || COMP_COUNT[acc.type] * COMP_SIZE[acc.componentType],
  };
}

function readFloats(json, bin, index) {
  const info = accessorInfo(json, index);
  if (info.acc.componentType !== 5126) throw new Error('expected float accessor ' + index);
  const out = new Float32Array(info.acc.count * info.comps);
  for (let i = 0; i < info.acc.count; i++) {
    for (let c = 0; c < info.comps; c++) {
      out[i * info.comps + c] = bin.readFloatLE(info.base + i * info.stride + c * 4);
    }
  }
  return { values: out, count: info.acc.count, comps: info.comps };
}

function readIndices(json, bin, index) {
  const info = accessorInfo(json, index);
  const out = new Array(info.acc.count * info.comps);
  for (let i = 0; i < info.acc.count; i++) {
    for (let c = 0; c < info.comps; c++) {
      const p = info.base + i * info.stride + c * info.size;
      let v;
      if (info.acc.componentType === 5121) v = bin.readUInt8(p);
      else if (info.acc.componentType === 5123) v = bin.readUInt16LE(p);
      else if (info.acc.componentType === 5125) v = bin.readUInt32LE(p);
      else throw new Error('unexpected joint component type in accessor ' + index);
      out[i * info.comps + c] = v;
    }
  }
  return { values: out, count: info.acc.count, comps: info.comps };
}

function readJoints(json, bin, index) {
  const info = accessorInfo(json, index);
  const out = new Array(info.acc.count * info.comps);
  for (let i = 0; i < info.acc.count; i++) {
    for (let c = 0; c < info.comps; c++) {
      const p = info.base + i * info.stride + c * info.size;
      let v;
      if (info.acc.componentType === 5121) v = bin.readUInt8(p);
      else if (info.acc.componentType === 5123) v = bin.readUInt16LE(p);
      else throw new Error('unexpected joints component type in accessor ' + index);
      out[i * info.comps + c] = v;
    }
  }
  return { values: out, count: info.acc.count, comps: info.comps };
}

function readWeights(json, bin, index) {
  const info = accessorInfo(json, index);
  const out = new Array(info.acc.count * info.comps);
  const scale = info.acc.componentType === 5121 ? 1 / 255 : (info.acc.componentType === 5123 ? 1 / 65535 : 1);
  for (let i = 0; i < info.acc.count; i++) {
    for (let c = 0; c < info.comps; c++) {
      const p = info.base + i * info.stride + c * info.size;
      let v;
      if (info.acc.componentType === 5126) v = bin.readFloatLE(p);
      else if (info.acc.componentType === 5121) v = bin.readUInt8(p) * scale;
      else if (info.acc.componentType === 5123) v = bin.readUInt16LE(p) * scale;
      else throw new Error('unexpected weights component type in accessor ' + index);
      out[i * info.comps + c] = v;
    }
  }
  return { values: out, count: info.acc.count, comps: info.comps };
}

function writeFloat3(json, bin, index, row, x, y, z) {
  const info = accessorInfo(json, index);
  if (info.acc.componentType !== 5126 || info.comps !== 3) {
    throw new Error('pelvis translation accessor is not float VEC3: ' + index);
  }
  const p = info.base + row * info.stride;
  bin.writeFloatLE(x, p);
  bin.writeFloatLE(y, p + 4);
  bin.writeFloatLE(z, p + 8);
}

function matFromTRS(t, q, s) {
  const tx = t ? t[0] : 0, ty = t ? t[1] : 0, tz = t ? t[2] : 0;
  const x = q ? q[0] : 0, y = q ? q[1] : 0, z = q ? q[2] : 0, w = q ? q[3] : 1;
  const sx = s ? s[0] : 1, sy = s ? s[1] : 1, sz = s ? s[2] : 1;
  const m = new Float64Array(16);
  m[0] = (1 - 2 * (y * y + z * z)) * sx;
  m[1] = (2 * (x * y + z * w)) * sx;
  m[2] = (2 * (x * z - y * w)) * sx;
  m[4] = (2 * (x * y - z * w)) * sy;
  m[5] = (1 - 2 * (x * x + z * z)) * sy;
  m[6] = (2 * (y * z + x * w)) * sy;
  m[8] = (2 * (x * z + y * w)) * sz;
  m[9] = (2 * (y * z - x * w)) * sz;
  m[10] = (1 - 2 * (x * x + y * y)) * sz;
  m[12] = tx; m[13] = ty; m[14] = tz; m[15] = 1;
  return m;
}

function matMul(a, b) {
  const r = new Float64Array(16);
  for (let c = 0; c < 4; c++) {
    for (let row = 0; row < 4; row++) {
      let v = 0;
      for (let k = 0; k < 4; k++) v += a[k * 4 + row] * b[c * 4 + k];
      r[c * 4 + row] = v;
    }
  }
  return r;
}

function slerp(a, b, t) {
  let d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
  let bb = b;
  if (d < 0) { d = -d; bb = [b[0] * -1, b[1] * -1, b[2] * -1, b[3] * -1]; }
  if (d > 0.9995) {
    const r = [a[0] + (bb[0] - a[0]) * t, a[1] + (bb[1] - a[1]) * t, a[2] + (bb[2] - a[2]) * t, a[3] + (bb[3] - a[3]) * t];
    const l = Math.hypot(r[0], r[1], r[2], r[3]) || 1;
    return [r[0] / l, r[1] / l, r[2] / l, r[3] / l];
  }
  const th = Math.acos(Math.min(1, Math.max(-1, d))), s = Math.sin(th);
  const wa = Math.sin((1 - t) * th) / s, wb = Math.sin(t * th) / s;
  return [a[0] * wa + bb[0] * wb, a[1] * wa + bb[1] * wb, a[2] * wa + bb[2] * wb, a[3] * wa + bb[3] * wb];
}

function sampleTrack(track, t) {
  const { times, values, comps, path } = track;
  const n = times.length;
  if (n === 1 || t <= times[0]) return Array.from(values.slice(0, comps));
  if (t >= times[n - 1]) return Array.from(values.slice((n - 1) * comps, n * comps));
  let lo = 0, hi = n - 1;
  while (hi - lo > 1) {
    const mid = (lo + hi) >> 1;
    if (times[mid] <= t) lo = mid; else hi = mid;
  }
  const alpha = (t - times[lo]) / Math.max(1e-9, times[hi] - times[lo]);
  const a = Array.from(values.slice(lo * comps, (lo + 1) * comps));
  const b = Array.from(values.slice(hi * comps, (hi + 1) * comps));
  if (path === 'rotation') return slerp(a, b, alpha);
  return a.map((v, i) => v + (b[i] - v) * alpha);
}

function isFlightClip(name) {
  return /(^|[^a-z])(run|sprint|charge|vault)/i.test(name) || /Run|Sprint|Charge|Vault/i.test(name);
}

function median(values) {
  if (!values.length) return 0;
  const s = values.slice().sort((a, b) => a - b);
  const mid = s.length >> 1;
  return s.length % 2 ? s[mid] : (s[mid - 1] + s[mid]) / 2;
}

function makeClipEvaluator(glb, anim) {
  const { json } = glb;
  const nodes = json.nodes;
  const parent = new Array(nodes.length).fill(-1);
  nodes.forEach((n, i) => (n.children || []).forEach((c) => { parent[c] = i; }));
  const tracks = new Map();
  for (const ch of anim.channels) {
    const sampler = anim.samplers[ch.sampler];
    const times = readFloats(json, glb.bin, sampler.input).values;
    const vals = readFloats(json, glb.bin, sampler.output);
    tracks.set(ch.target.node + ':' + ch.target.path, {
      times, values: vals.values, comps: vals.comps, path: ch.target.path,
      outputAccessor: sampler.output,
    });
  }
  const pelvisIndex = nodes.findIndex((n) => n.name === 'pelvis');
  if (pelvisIndex < 0) throw new Error('clip ' + anim.name + ' has no pelvis node');
  const pelvisTrack = tracks.get(pelvisIndex + ':translation');
  if (!pelvisTrack) throw new Error('clip ' + anim.name + ' has no pelvis translation channel');

  const meshNodeIndex = nodes.findIndex((n) => n.mesh !== undefined);
  if (meshNodeIndex < 0) throw new Error('GLB has no mesh node for foot measurement');
  const mesh = json.meshes[nodes[meshNodeIndex].mesh];
  const prim = mesh.primitives[0];
  const pos = readFloats(json, glb.bin, prim.attributes.POSITION);
  const joints = readJoints(json, glb.bin, prim.attributes.JOINTS_0);
  const weights = readWeights(json, glb.bin, prim.attributes.WEIGHTS_0);
  const skinIndex = prim.skin !== undefined ? prim.skin : nodes[meshNodeIndex].skin;
  const skin = json.skins[skinIndex];
  const jointNodes = skin.joints;
  const ibm = readFloats(json, glb.bin, skin.inverseBindMatrices);
  const footJointNames = jointNodes.map((nodeIndex) => (nodes[nodeIndex].name || ''));
  const footSet = new Set();
  footJointNames.forEach((name, slot) => { if (/^(foot|ball|toe)_/i.test(name)) footSet.add(slot); });
  if (!footSet.size) throw new Error('no foot/ball bones in ' + anim.name);
  const footVerts = [];
  for (let v = 0; v < pos.count; v++) {
    let footWeight = 0;
    for (let k = 0; k < 4; k++) {
      if (footSet.has(joints.values[v * 4 + k])) footWeight += weights.values[v * 4 + k];
    }
    if (footWeight < 0.5) continue;
    const entries = [];
    for (let k = 0; k < 4; k++) {
      const w = weights.values[v * 4 + k];
      if (w > 1e-6) entries.push([joints.values[v * 4 + k], w]);
    }
    footVerts.push({
      x: pos.values[v * 3], y: pos.values[v * 3 + 1], z: pos.values[v * 3 + 2],
      entries,
    });
  }
  if (!footVerts.length) throw new Error('no foot-weighted vertices in ' + anim.name);
  // Preload inverse bind matrix rows for joints used by foot vertices.
  const usedSlots = new Set();
  for (const v of footVerts) for (const [slot] of v.entries) usedSlots.add(slot);
  const ibmRows = new Map();
  for (const slot of usedSlots) {
    const m = new Float64Array(16);
    for (let k = 0; k < 16; k++) m[k] = ibm.values[slot * 16 + k];
    ibmRows.set(slot, m);
  }

  function poseAt(t) {
    const local = new Array(nodes.length);
    for (let i = 0; i < nodes.length; i++) {
      const node = nodes[i];
      const tr = tracks.get(i + ':translation');
      const ro = tracks.get(i + ':rotation');
      const sc = tracks.get(i + ':scale');
      const T = tr ? sampleTrack(tr, t) : node.translation || [0, 0, 0];
      const Q = ro ? sampleTrack(ro, t) : node.rotation || [0, 0, 0, 1];
      const S = sc ? sampleTrack(sc, t) : node.scale || [1, 1, 1];
      local[i] = matFromTRS(T, Q, S);
    }
    const global = new Array(nodes.length);
    const getGlobal = (i) => {
      if (global[i]) return global[i];
      const p = parent[i];
      global[i] = p >= 0 ? matMul(getGlobal(p), local[i]) : local[i];
      return global[i];
    };
    for (let i = 0; i < nodes.length; i++) getGlobal(i);
    return { local, global };
  }

  function minSoleAt(t) {
    const pose = poseAt(t);
    const row1 = new Map();
    for (const slot of usedSlots) {
      const g = pose.global[jointNodes[slot]];
      const m = ibmRows.get(slot);
      // Row 1 (world Y) of g * IBM only (matrices are column-major).
      const r0 = g[1] * m[0] + g[5] * m[1] + g[9] * m[2] + g[13] * m[3];
      const r1 = g[1] * m[4] + g[5] * m[5] + g[9] * m[6] + g[13] * m[7];
      const r2 = g[1] * m[8] + g[5] * m[9] + g[9] * m[10] + g[13] * m[11];
      const r3 = g[1] * m[12] + g[5] * m[13] + g[9] * m[14] + g[13] * m[15];
      row1.set(slot, [r0, r1, r2, r3]);
    }
    let minY = Infinity;
    for (const v of footVerts) {
      let y = 0;
      for (const [slot, w] of v.entries) {
        const r = row1.get(slot);
        y += w * (r[0] * v.x + r[1] * v.y + r[2] * v.z + r[3]);
      }
      if (y < minY) minY = y;
    }
    return minY;
  }

  function parentLocalDelta(t, worldY) {
    // Convert a world +Y shift to the pelvis parent's local translation axes.
    const pose = poseAt(t);
    const p = parent[pelvisIndex];
    if (p < 0) return [0, worldY, 0];
    const g = pose.global[p];
    const a = g[0], b = g[4], c = g[8];
    const d = g[1], e = g[5], f = g[9];
    const h = g[2], k = g[6], l = g[10];
    // Solve M * x = [0, worldY, 0] with M = 3x3 linear part (column-major).
    const det = a * (e * l - f * k) - b * (d * l - f * h) + c * (d * k - e * h);
    if (Math.abs(det) < 1e-12) return [0, worldY, 0];
    const m00 = (e * l - f * k) / det, m01 = (c * k - b * l) / det, m02 = (b * f - c * e) / det;
    const m10 = (f * h - d * l) / det, m11 = (a * l - c * h) / det, m12 = (c * d - a * f) / det;
    const m20 = (d * k - e * h) / det, m21 = (b * h - a * k) / det, m22 = (a * e - b * d) / det;
    return [m01 * worldY, m11 * worldY, m21 * worldY];
  }

  function frameTimes() {
    return Array.from(pelvisTrack.times);
  }

  function measure() {
    return frameTimes().map((t) => minSoleAt(t));
  }

  function applyOffsets(minima, shiftAt) {
    const times = frameTimes();
    const vals = pelvisTrack.values;
    const accessor = pelvisTrack.outputAccessor;
    for (let i = 0; i < times.length; i++) {
      const dy = shiftAt(i, minima[i]);
      if (!dy) continue;
      const d = parentLocalDelta(times[i], dy);
      writeFloat3(json, glb.bin, accessor, i,
        vals[i * 3] + d[0], vals[i * 3 + 1] + d[1], vals[i * 3 + 2] + d[2]);
    }
  }

  return { name: anim.name, flight: isFlightClip(anim.name), measure, applyOffsets, frameTimes,
    pelvisTrack, minSoleAt };
}

function groundFile(inPath, outPath) {
  const glb = loadGlb(inPath);
  const { json, bin } = glb;
  if (!json.animations || !json.animations.length) throw new Error('no animations in ' + inPath);
  const results = [];
  for (const anim of json.animations) {
    const ev = makeClipEvaluator(glb, anim);
    const minima = ev.measure();
    const beforeMin = Math.min(...minima);
    let shiftAt;
    if (ev.flight && /vault/i.test(ev.name)) {
      // One-shot vault: lower the whole arc just enough to put the lowest contact pose on
      // the floor, then clamp any lower frame to the floor. Keep the arc shape and height.
      const sorted = minima.slice().sort((a, b) => a - b);
      const band = sorted.slice(0, Math.max(1, Math.ceil(sorted.length * 0.3)));
      const base = -median(band);
      shiftAt = (_i, minY) => Math.max(base, -minY);
    } else if (ev.flight) {
      // Run, sprint and charge loops: keep the authored airtime. Only lift frames that
      // sink below the floor; contact frames stay on the floor.
      shiftAt = (_i, minY) => Math.max(0, -minY);
    } else {
      shiftAt = (_i, minY) => -minY;
    }
    ev.applyOffsets(minima, shiftAt);
    results.push({ name: ev.name, flight: ev.flight, beforeMin });
  }
  writeGlb(outPath, json, bin);
  for (const r of results) {
    console.log('grounded ' + r.name.padEnd(42) + ' mode=' + (r.flight ? 'air' : 'contact') +
      ' beforeMin=' + (r.beforeMin * 100).toFixed(1) + ' cm');
  }
  // Verify the written file.
  return checkFile(outPath);
}

function checkFile(path) {
  const glb = loadGlb(path);
  const { json } = glb;
  let failed = 0;
  for (const anim of json.animations || []) {
    const ev = makeClipEvaluator(glb, anim);
    const minima = ev.measure();
    const min = Math.min(...minima), max = Math.max(...minima);
    const sunk = min < -0.005;
    const floating = min > 0.01;
    const contactFloat = !ev.flight && max > 0.02;
    const ok = !sunk && !floating && !contactFloat;
    if (!ok) failed++;
    console.log((ok ? 'PASS' : 'FAIL') + ' ' + anim.name.padEnd(42) +
      ' sole=' + (min * 100).toFixed(1) + '..' + (max * 100).toFixed(1) + ' cm' +
      (ev.flight ? ' [air allowed]' : ' [contact]') +
      (sunk ? ' SUNK' : '') + (floating ? ' FLOATING' : '') + (contactFloat ? ' CONTACT_FLOAT' : ''));
  }
  return failed === 0;
}

if (require.main === module) {
  const args = process.argv.slice(2);
  let ok = false;
  try {
    if (args[0] === '--check') {
      if (!args[1]) throw new Error('usage: node ground_animations.js --check <in.glb>');
      ok = checkFile(args[1]);
    } else {
      if (args.length < 2) throw new Error('usage: node ground_animations.js <in.glb> <out.glb>');
      ok = groundFile(args[0], args[1]);
    }
  } catch (error) {
    console.error('ground_animations failed: ' + (error && error.message ? error.message : error));
    ok = false;
  }
  process.exit(ok ? 0 : 1);
}

module.exports = { groundFile, checkFile };
