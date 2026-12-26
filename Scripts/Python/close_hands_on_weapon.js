// Closes both hands around a held weapon in every clip of a rigged animation GLB.
// The fingers are solved from the rest skeleton: each finger throws a fist toward the
// palm normal, and the thumb wraps toward the fingers. Body, arm and weapon poses stay
// unchanged. Run with Node or Bun:
//   node close_hands_on_weapon.js <input.glb> <output.glb>
const fs = require('fs');

const compSize = {5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4};
const compCount = {SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4, MAT4: 16};

// Curl per finger joint (proximal, middle, distal) in degrees.
const CURL = {
  index: [75, 90, 60],
  middle: [75, 90, 60],
  ring: [75, 90, 60],
  pinky: [75, 90, 60],
  thumb: [45, 55, 55],
};
const FINGERS = ['thumb', 'index', 'middle', 'ring', 'pinky'];
const SIDES = ['l', 'r'];

function loadGlb(path) {
  const data = fs.readFileSync(path);
  let off = 12, j = null, bin = null;
  while (off < data.length) {
    const clen = data.readUInt32LE(off), ctype = data.readUInt32LE(off + 4);
    off += 8;
    const c = data.slice(off, off + clen);
    if (ctype === 0x4E4F534A) j = JSON.parse(c.toString('utf8'));
    else bin = Buffer.from(c);
    off += clen;
  }
  const parent = {};
  j.nodes.forEach((n, i) => (n.children || []).forEach(c => parent[c] = i));
  return { j, bin, parent };
}

function writeAcc(g, idx, index, val) {
  const a = g.j.accessors[idx], bv = g.j.bufferViews[a.bufferView];
  const n = compCount[a.type], cs = compSize[a.componentType];
  const base = (bv.byteOffset || 0) + (a.byteOffset || 0), stride = bv.byteStride || n * cs;
  for (let k = 0; k < n; k++) {
    const o = base + index * stride + k * cs;
    if (a.componentType === 5126) g.bin.writeFloatLE(val[k], o);
    else if (a.componentType === 5123) g.bin.writeUInt16LE(val[k], o);
    else if (a.componentType === 5125) g.bin.writeUInt32LE(val[k], o);
    else g.bin.writeInt16LE(val[k], o);
  }
}
function readAcc(g, idx) {
  const a = g.j.accessors[idx], bv = g.j.bufferViews[a.bufferView];
  const n = compCount[a.type], cs = compSize[a.componentType];
  const base = (bv.byteOffset || 0) + (a.byteOffset || 0), stride = bv.byteStride || n * cs;
  const out = [];
  for (let i = 0; i < a.count; i++) {
    const row = [];
    for (let k = 0; k < n; k++) {
      const o = base + i * stride + k * cs;
      let v;
      if (a.componentType === 5126) v = g.bin.readFloatLE(o);
      else if (a.componentType === 5123) v = g.bin.readUInt16LE(o);
      else if (a.componentType === 5125) v = g.bin.readUInt32LE(o);
      else v = g.bin.readInt16LE(o);
      row.push(v);
    }
    out.push(n === 1 ? row[0] : row);
  }
  return out;
}

function qAxisAngle(axis, angle) {
  const s = Math.sin(angle / 2), c = Math.cos(angle / 2);
  return [axis[0] * s, axis[1] * s, axis[2] * s, c];
}
const qmul = (a, b) => [
  a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
  a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
  a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
  a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]];
const qconj = q => [-q[0], -q[1], -q[2], q[3]];
function qnorm(q) { const l = Math.hypot(...q) || 1; return q.map(v => v / l); }
function qrot(q, v) {
  const r = qmul(qmul(q, [v[0], v[1], v[2], 0]), qconj(q));
  return [r[0], r[1], r[2]];
}
const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const add = (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
const mul = (a, s) => [a[0] * s, a[1] * s, a[2] * s];
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
const len = a => Math.hypot(...a);
const norm = a => mul(a, 1 / (len(a) || 1));

function worldAtRest(g, name) {
  const byName = new Map(g.j.nodes.map((n, i) => [n.name, i]));
  let idx = byName.get(name), chain = [];
  while (idx !== undefined) { chain.unshift(idx); idx = g.parent[idx]; }
  let pos = [0, 0, 0], rot = [0, 0, 0, 1];
  for (const id of chain) {
    const n = g.j.nodes[id];
    pos = add(pos, qrot(rot, n.translation || [0, 0, 0]));
    rot = qnorm(qmul(rot, n.rotation || [0, 0, 0, 1]));
  }
  return { pos, rot };
}

function buildGripPose(g) {
  const byName = new Map(g.j.nodes.map((n, i) => [n.name, i]));
  const nm = name => byName.get(name);
  const grip = {};
  for (const side of SIDES) {
    const thumbBase = worldAtRest(g, 'thumb_01_' + side).pos;
    const indexBase = worldAtRest(g, 'index_01_' + side).pos;
    const middleBase = worldAtRest(g, 'middle_01_' + side).pos;
    const middleMid = worldAtRest(g, 'middle_02_' + side).pos;
    const middleDir = norm(sub(middleMid, middleBase));
    // Anatomical palm normal: perpendicular to the middle finger, on the side the
    // thumb folds toward. For a right hand N = F x T; for a left hand N = T x F.
    const thumbSide = sub(thumbBase, indexBase);
    const thumbPerp = norm(sub(thumbSide, mul(middleDir, dot(thumbSide, middleDir))));
    const palmNormal = side === 'r' ? norm(cross(middleDir, thumbPerp)) : norm(cross(thumbPerp, middleDir));
    for (const finger of FINGERS) {
      const baseName = finger + '_01_' + side;
      const midName = finger + '_02_' + side;
      const tipName = finger + '_03_' + side;
      if (nm(baseName) === undefined || nm(midName) === undefined) {
        console.log('  missing finger bones for', finger, side, '; skipped');
        continue;
      }
      const base = worldAtRest(g, baseName).pos;
      const mid = worldAtRest(g, midName).pos;
      const tip = nm(tipName) !== undefined ? worldAtRest(g, tipName).pos : add(mid, sub(mid, base));
      const segDirs = [norm(sub(mid, base)), norm(sub(tip, mid))];
      for (let joint = 1; joint <= 3; joint++) {
        const boneName = finger + '_0' + joint + '_' + side;
        const boneIndex = nm(boneName);
        if (boneIndex === undefined) continue;
        const parentIndex = g.parent[boneIndex];
        if (parentIndex === undefined) continue;
        const parentRot = worldAtRest(g, g.j.nodes[parentIndex].name).rot;
        // axis x segment points at the palm, so a positive angle curls the finger in.
        const segDir = segDirs[joint === 1 ? 0 : 1];
        const axisWorld = norm(cross(segDir, palmNormal));
        const axisParent = norm(qrot(qconj(parentRot), axisWorld));
        const delta = qAxisAngle(axisParent, CURL[finger][joint - 1] * Math.PI / 180);
        const restLocal = g.j.nodes[boneIndex].rotation || [0, 0, 0, 1];
        grip[boneIndex] = qnorm(qmul(delta, restLocal));
      }
    }
  }
  return grip;
}

function closeAnimation(g, grip, anim) {
  let fingerChannels = 0;
  for (const ch of anim.channels) {
    if (ch.target.path !== 'rotation') continue;
    const local = grip[ch.target.node];
    if (!local) continue;
    const sampler = anim.samplers[ch.sampler];
    const count = g.j.accessors[sampler.output].count;
    for (let i = 0; i < count; i++) {
      writeAcc(g, sampler.output, i, local);
    }
    fingerChannels++;
  }
  return fingerChannels;
}

function saveGlb(g, outPath) {
  let jbuf = Buffer.from(JSON.stringify(g.j), 'utf8');
  const jpad = (4 - (jbuf.length % 4)) % 4;
  if (jpad) jbuf = Buffer.concat([jbuf, Buffer.alloc(jpad, 0x20)]);
  const bpad = (4 - (g.bin.length % 4)) % 4;
  const bbuf = bpad ? Buffer.concat([g.bin, Buffer.alloc(bpad, 0)]) : g.bin;
  const header = Buffer.alloc(12);
  header.writeUInt32LE(0x46546C67, 0);
  header.writeUInt32LE(2, 4);
  header.writeUInt32LE(12 + 8 + jbuf.length + 8 + bbuf.length, 8);
  const jh = Buffer.alloc(8);
  jh.writeUInt32LE(jbuf.length, 0);
  jh.writeUInt32LE(0x4E4F534A, 4);
  const bh = Buffer.alloc(8);
  bh.writeUInt32LE(bbuf.length, 0);
  bh.writeUInt32LE(0x004E4942, 4);
  fs.writeFileSync(outPath, Buffer.concat([header, jh, jbuf, bh, bbuf]));
  console.log('wrote', outPath, fs.statSync(outPath).size);
}

const inPath = process.argv[2], outPath = process.argv[3];
if (!inPath || !outPath) {
  console.error('usage: node close_hands_on_weapon.js <input.glb> <output.glb>');
  process.exit(1);
}
const g = loadGlb(inPath);
const grip = buildGripPose(g);
console.log('grip bones solved:', Object.keys(grip).length);
if (Object.keys(grip).length === 0) {
  console.error('no finger bones found in', inPath);
  process.exit(1);
}
for (const anim of g.j.animations || []) {
  const channels = closeAnimation(g, grip, anim);
  console.log('  closed', anim.name, 'finger rotation channels:', channels);
  if (channels === 0) {
    console.error('clip has no finger rotation channels:', anim.name);
    process.exit(1);
  }
}
saveGlb(g, outPath);
