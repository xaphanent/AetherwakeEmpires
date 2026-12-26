// Marine GLB helper: parse, rest pose globals, append animations and write a new GLB.
'use strict';
const fs = require('fs');

// column-vector 4x4 (glTF): M[col*4+row]; translation at indices 12,13,14
function colFromTRS(t, q, s) {
  const m = new Float64Array(16);
  const [x, y, z, w] = q || [0, 0, 0, 1];
  const sx = s ? s[0] : 1, sy = s ? s[1] : 1, sz = s ? s[2] : 1;
  m[0] = (1 - 2 * (y * y + z * z)) * sx; m[1] = (2 * (x * y + z * w)) * sx; m[2] = (2 * (x * z - y * w)) * sx;
  m[4] = (2 * (x * y - z * w)) * sy; m[5] = (1 - 2 * (x * x + z * z)) * sy; m[6] = (2 * (y * z + x * w)) * sy;
  m[8] = (2 * (x * z + y * w)) * sz; m[9] = (2 * (y * z - x * w)) * sz; m[10] = (1 - 2 * (x * x + y * y)) * sz;
  m[12] = t ? t[0] : 0; m[13] = t ? t[1] : 0; m[14] = t ? t[2] : 0; m[15] = 1;
  return m;
}
function cmul(a, b) {
  const r = new Float64Array(16);
  for (let i = 0; i < 4; i++) for (let j = 0; j < 4; j++) {
    let v = 0;
    for (let k = 0; k < 4; k++) v += a[k * 4 + j] * b[i * 4 + k];
    r[i * 4 + j] = v;
  }
  return r;
}
function loadGlb(path) {
  const data = fs.readFileSync(path);
  let off = 12, json = null, bin = null;
  while (off < data.length) {
    const clen = data.readUInt32LE(off), ctype = data.readUInt32LE(off + 4);
    off += 8;
    const chunk = data.slice(off, off + clen);
    if (ctype === 0x4E4F534A) json = JSON.parse(chunk.toString('utf8'));
    else bin = Buffer.from(chunk);
    off += clen;
  }
  return { json, bin };
}
function restData(glb) {
  const { json } = glb;
  const parent = new Map();
  json.nodes.forEach((n, i) => (n.children || []).forEach((c) => parent.set(c, i)));
  const globals = new Map();
  const get = (i) => {
    if (globals.has(i)) return globals.get(i);
    const n = json.nodes[i];
    const local = colFromTRS(n.translation || [0, 0, 0], n.rotation || [0, 0, 0, 1], n.scale || [1, 1, 1]);
    const p = parent.get(i);
    const g = p !== undefined ? cmul(get(p), local) : local;
    globals.set(i, g);
    return g;
  };
  json.nodes.forEach((n, i) => get(i));
  const byName = new Map();
  json.nodes.forEach((n, i) => byName.set(n.name, i));
  return { parent, globals, byName };
}
module.exports = { colFromTRS, cmul, loadGlb, restData };

if (require.main === module) {
  const glb = loadGlb(process.argv[2]);
  const { globals, byName, parent } = restData(glb);
  const names = ['SmartRigArmature', 'pelvis', 'spine_01', 'spine_02', 'spine_03', 'neck_01', 'head', 'clavicle_l', 'upperarm_l', 'lowerarm_l', 'hand_l', 'hand_r', 'thigh_l', 'calf_l', 'foot_l', 'ball_l', 'foot_r', 'ball_r', 'middle_01_l', 'thumb_03_l'];
  for (const nm of names) {
    const i = byName.get(nm);
    if (i === undefined) { console.log(nm, 'missing'); continue; }
    const g = globals.get(i);
    console.log(nm.padEnd(18), 'pos', [g[12].toFixed(3), g[13].toFixed(3), g[14].toFixed(3)].join(', '), 'parent', glb.json.nodes[parent.get(i)] ? glb.json.nodes[parent.get(i)].name : '-');
  }
  console.log('scene roots', glb.json.scenes[0].nodes.map((i) => glb.json.nodes[i].name));
  console.log('buffers', glb.json.buffers.map((b) => b.byteLength), 'bin', glb.bin.length, 'images', (glb.json.images || []).length);
}
