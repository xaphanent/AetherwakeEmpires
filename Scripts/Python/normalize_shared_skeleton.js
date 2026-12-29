// Normalizes a rigged or animated GLB onto the shared game skeleton:
// 22 UE5-mannequin body bones + 30 finger bones (15 per hand, 5 digits x 3 joints).
//
// Meshy adds model-specific extra bones (Bone_*) and a few enemies have fewer finger
// bones because their hands are stylized. Unreal refuses to merge meshes whose bone
// trees differ from the shared skeleton, so this script:
// - removes every joint outside the shared skeleton (skin weights fall back to the
//   nearest kept ancestor),
// - inserts unweighted missing finger bones where the shared skeleton needs them,
// - reparents the shared bones into the exact shared hierarchy, keeping each existing
//   bone's rest transform,
// - drops animation channels for removed bones.
//
// Run with Node or Bun:
//   node normalize_shared_skeleton.js <input.glb> <output.glb>
const fs = require('fs');

const compSize = {5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4};
const compCount = {SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4, MAT4: 16};
const FINGERS = ['thumb', 'index', 'middle', 'ring', 'pinky'];
const SIDES = ['l', 'r'];

const PARENT = {
  pelvis: null,
  spine_01: 'pelvis', spine_02: 'spine_01', spine_03: 'spine_02',
  neck_01: 'spine_03', head: 'neck_01',
  clavicle_l: 'spine_03', upperarm_l: 'clavicle_l', lowerarm_l: 'upperarm_l', hand_l: 'lowerarm_l',
  clavicle_r: 'spine_03', upperarm_r: 'clavicle_r', lowerarm_r: 'upperarm_r', hand_r: 'lowerarm_r',
  thigh_l: 'pelvis', calf_l: 'thigh_l', foot_l: 'calf_l', ball_l: 'foot_l',
  thigh_r: 'pelvis', calf_r: 'thigh_r', foot_r: 'calf_r', ball_r: 'foot_r',
};
for (const side of SIDES) {
  for (const finger of FINGERS) {
    PARENT[finger + '_01_' + side] = 'hand_' + side;
    PARENT[finger + '_02_' + side] = finger + '_01_' + side;
    PARENT[finger + '_03_' + side] = finger + '_02_' + side;
  }
}
const BONE_ORDER = [];
for (const name of Object.keys(PARENT)) {
  if (name === 'pelvis' || !name.startsWith('spine') && !name.startsWith('clavicle') && !name.startsWith('upperarm') &&
      !name.startsWith('lowerarm') && !name.startsWith('hand') && !name.startsWith('thigh') && !name.startsWith('calf') &&
      !name.startsWith('foot') && !name.startsWith('ball') && !/^(thumb|index|middle|ring|pinky)_/.test(name) &&
      name !== 'neck_01' && name !== 'head') {
    // handled below
  }
}
// Explicit stable order: body first, then left hand fingers, then right hand fingers.
BONE_ORDER.push('pelvis', 'spine_01', 'spine_02', 'spine_03', 'neck_01', 'head',
  'clavicle_l', 'upperarm_l', 'lowerarm_l', 'hand_l',
  'clavicle_r', 'upperarm_r', 'lowerarm_r', 'hand_r',
  'thigh_l', 'calf_l', 'foot_l', 'ball_l', 'thigh_r', 'calf_r', 'foot_r', 'ball_r');
for (const side of SIDES) {
  for (const finger of FINGERS) {
    BONE_ORDER.push(finger + '_01_' + side, finger + '_02_' + side, finger + '_03_' + side);
  }
}
const CANON = new Set(BONE_ORDER);
const CANON_INDEX = new Map(BONE_ORDER.map((n, i) => [n, i]));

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
  return { j, bin };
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
      else if (a.componentType === 5121) v = g.bin.readUInt8(o);
      else v = g.bin.readInt16LE(o);
      row.push(v);
    }
    out.push(n === 1 ? row[0] : row);
  }
  return out;
}

function writeAcc(g, idx, index, val) {
  const a = g.j.accessors[idx], bv = g.j.bufferViews[a.bufferView];
  const n = compCount[a.type], cs = compSize[a.componentType];
  const base = (bv.byteOffset || 0) + (a.byteOffset || 0), stride = bv.byteStride || n * cs;
  const row = Array.isArray(val) ? val : [val];
  for (let k = 0; k < n; k++) {
    const o = base + index * stride + k * cs;
    if (a.componentType === 5126) g.bin.writeFloatLE(row[k], o);
    else if (a.componentType === 5123) g.bin.writeUInt16LE(row[k], o);
    else if (a.componentType === 5125) g.bin.writeUInt32LE(row[k], o);
    else if (a.componentType === 5121) g.bin.writeUInt8(row[k], o);
    else g.bin.writeInt16LE(row[k], o);
  }
}

// ---- 4x4 row-major matrix helpers (glTF stores column-major) ----
function matIdentity() {
  return [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1];
}
function matMul(a, b) {
  const r = new Array(16).fill(0);
  for (let i = 0; i < 4; i++) {
    for (let k = 0; k < 4; k++) {
      for (let c = 0; c < 4; c++) {
        r[c * 4 + i] += a[k * 4 + i] * b[c * 4 + k];
      }
    }
  }
  return r;
}
function matInverse(m) {
  const inv = new Array(16).fill(0);
  inv[0] = m[5]*m[10]*m[15] - m[5]*m[11]*m[14] - m[9]*m[6]*m[15] + m[9]*m[7]*m[14] + m[13]*m[6]*m[11] - m[13]*m[7]*m[10];
  inv[4] = -m[4]*m[10]*m[15] + m[4]*m[11]*m[14] + m[8]*m[6]*m[15] - m[8]*m[7]*m[14] - m[12]*m[6]*m[11] + m[12]*m[7]*m[10];
  inv[8] = m[4]*m[9]*m[15] - m[4]*m[11]*m[13] - m[8]*m[5]*m[15] + m[8]*m[7]*m[13] + m[12]*m[5]*m[11] - m[12]*m[7]*m[9];
  inv[12] = -m[4]*m[9]*m[14] + m[4]*m[10]*m[13] + m[8]*m[5]*m[14] - m[8]*m[6]*m[13] - m[12]*m[5]*m[10] + m[12]*m[6]*m[9];
  inv[1] = -m[1]*m[10]*m[15] + m[1]*m[11]*m[14] + m[9]*m[2]*m[15] - m[9]*m[3]*m[14] - m[13]*m[2]*m[11] + m[13]*m[3]*m[10];
  inv[5] = m[0]*m[10]*m[15] - m[0]*m[11]*m[14] - m[8]*m[2]*m[15] + m[8]*m[3]*m[14] + m[12]*m[2]*m[11] - m[12]*m[3]*m[10];
  inv[9] = -m[0]*m[9]*m[15] + m[0]*m[11]*m[13] + m[8]*m[1]*m[15] - m[8]*m[3]*m[13] - m[12]*m[1]*m[11] + m[12]*m[3]*m[9];
  inv[13] = m[0]*m[9]*m[14] - m[0]*m[10]*m[13] - m[8]*m[1]*m[14] + m[8]*m[2]*m[13] + m[12]*m[1]*m[10] - m[12]*m[2]*m[9];
  inv[2] = m[1]*m[6]*m[15] - m[1]*m[7]*m[14] - m[5]*m[2]*m[15] + m[5]*m[3]*m[14] + m[13]*m[2]*m[7] - m[13]*m[3]*m[6];
  inv[6] = -m[0]*m[6]*m[15] + m[0]*m[7]*m[14] + m[4]*m[2]*m[15] - m[4]*m[3]*m[14] - m[12]*m[2]*m[7] + m[12]*m[3]*m[6];
  inv[10] = m[0]*m[5]*m[15] - m[0]*m[7]*m[13] - m[4]*m[1]*m[15] + m[4]*m[3]*m[13] + m[12]*m[1]*m[7] - m[12]*m[3]*m[5];
  inv[14] = -m[0]*m[5]*m[14] + m[0]*m[6]*m[13] + m[4]*m[1]*m[14] - m[4]*m[2]*m[13] - m[12]*m[1]*m[6] + m[12]*m[2]*m[5];
  inv[3] = -m[1]*m[6]*m[11] + m[1]*m[7]*m[10] + m[5]*m[2]*m[11] - m[5]*m[3]*m[10] - m[9]*m[2]*m[7] + m[9]*m[3]*m[6];
  inv[7] = m[0]*m[6]*m[11] - m[0]*m[7]*m[10] - m[4]*m[2]*m[11] + m[4]*m[3]*m[10] + m[8]*m[2]*m[7] - m[8]*m[3]*m[6];
  inv[11] = -m[0]*m[5]*m[11] + m[0]*m[7]*m[9] + m[4]*m[1]*m[11] - m[4]*m[3]*m[9] - m[8]*m[1]*m[7] + m[8]*m[3]*m[5];
  inv[15] = m[0]*m[5]*m[10] - m[0]*m[6]*m[9] - m[4]*m[1]*m[10] + m[4]*m[2]*m[9] + m[8]*m[1]*m[6] - m[8]*m[2]*m[5];
  let det = m[0]*inv[0] + m[1]*inv[4] + m[2]*inv[8] + m[3]*inv[12];
  if (Math.abs(det) < 1e-12) det = 1;
  det = 1 / det;
  return inv.map(v => v * det);
}
function matFromTRS(t, q, s) {
  t = t || [0, 0, 0]; q = q || [0, 0, 0, 1]; s = s || [1, 1, 1];
  const x = q[0], y = q[1], z = q[2], w = q[3];
  const x2 = x + x, y2 = y + y, z2 = z + z;
  const xx = x * x2, xy = x * y2, xz = x * z2;
  const yy = y * y2, yz = y * z2, zz = z * z2;
  const wx = w * x2, wy = w * y2, wz = w * z2;
  return [
    (1 - (yy + zz)) * s[0], (xy + wz) * s[0], (xz - wy) * s[0], 0,
    (xy - wz) * s[1], (1 - (xx + zz)) * s[1], (yz + wx) * s[1], 0,
    (xz + wy) * s[2], (yz - wx) * s[2], (1 - (xx + yy)) * s[2], 0,
    t[0], t[1], t[2], 1,
  ];
}
function nodeLocalMatrix(n) {
  if (n.matrix) return n.matrix.slice();
  return matFromTRS(n.translation, n.rotation, n.scale);
}
function matTranslation(m) { return [m[12], m[13], m[14]]; }
function matWithTranslation(m, t) { const r = m.slice(); r[12] = t[0]; r[13] = t[1]; r[14] = t[2]; return r; }
function translateMatrix(t) { return [1,0,0,0, 0,1,0,0, 0,0,1,0, t[0],t[1],t[2],1]; }

function normalizeGlb(inPath, outPath) {
  const g = loadGlb(inPath);
  const j = g.j;
  const nodes = j.nodes;
  const oldParent = {};
  nodes.forEach((n, i) => (n.children || []).forEach(c => oldParent[c] = i));

  // Original global rest matrices (column-vector convention: world = parent * local).
  const globalMemo = {};
  function globalOf(i) {
    if (globalMemo[i]) return globalMemo[i];
    const local = nodeLocalMatrix(nodes[i]);
    const p = oldParent[i];
    globalMemo[i] = p === undefined ? local : matMul(globalOf(p), local);
    return globalMemo[i];
  }
  const oldGlobal = nodes.map((_n, i) => globalOf(i));

  const skin = (j.skins || [])[0] || null;
  const origJointNodes = skin ? skin.joints.slice() : [];
  const origJointSet = new Set(origJointNodes);

  const canonicalNode = {}; // name -> old node index (existing only)
  const byName = new Map();
  nodes.forEach((n, i) => { if (n.name && !byName.has(n.name)) byName.set(n.name, i); });
  for (const name of BONE_ORDER) {
    const idx = byName.get(name);
    if (idx !== undefined && (!skin || origJointSet.has(idx) || !origJointNodes.some(o => nodes[o].name === name))) {
      canonicalNode[name] = idx;
    }
  }

  // Map old joint slot -> canonical index. Removed joints map to their nearest ancestor,
  // except extra bones below the arm chain: a Meshy claw arm hangs off the clavicle and
  // its pincer hangs off the forearm. Left on the shoulder or elbow they stay splayed
  // beside the chest while the hands hold the weapon. Send them to the next bone down
  // the arm chain so the claws close on the held weapon with the hand.
  const ARM_DESCENDANT = {
    clavicle_l: 'upperarm_l', clavicle_r: 'upperarm_r',
    lowerarm_l: 'hand_l', lowerarm_r: 'hand_r',
  };
  const origSlotOfNode = new Map();
  origJointNodes.forEach((nodeIdx, slot) => origSlotOfNode.set(nodeIdx, slot));
  function canonicalAncestor(name, oldNodeIdx) {
    let cur = oldNodeIdx;
    while (cur !== undefined) {
      const nm = nodes[cur].name;
      if (CANON.has(nm) && canonicalNode[nm] !== undefined) {
        if (ARM_DESCENDANT[nm]) return CANON_INDEX.get(ARM_DESCENDANT[nm]);
        // Meshy coat and skirt chains hang from spine_01 at the hips (below the spine_01
        // joint) and carry no channels in the shared clips. Folded onto spine_01 they swing
        // with the torso and bunch up in crouch; hang them from the pelvis instead.
        if (nm === 'spine_01' && oldGlobal[oldNodeIdx][13] < oldGlobal[canonicalNode[nm]][13]) {
          return CANON_INDEX.get('pelvis');
        }
        return CANON_INDEX.get(nm);
      }
      cur = oldParent[cur];
    }
    return CANON_INDEX.get('pelvis');
  }
  const slotRemap = origJointNodes.map(nodeIdx => {
    const nm = nodes[nodeIdx] && nodes[nodeIdx].name;
    if (CANON.has(nm) && canonicalNode[nm] !== undefined) return CANON_INDEX.get(nm);
    return canonicalAncestor(nm, nodeIdx);
  });
  const removedJointNodes = new Set(origJointNodes.filter(i => !CANON.has(nodes[i].name) || canonicalNode[nodes[i].name] === undefined));

  // Which canonical bones are missing and need unweighted placeholder bones?
  const missingCanon = BONE_ORDER.filter(n => canonicalNode[n] === undefined);
  for (const name of missingCanon) {
    const pName = PARENT[name];
    const childName = BONE_ORDER.find(c => PARENT[c] === name && typeof canonicalNode[c] === 'number');
    let local;
    if (childName !== undefined) {
      // Insert between an existing parent and existing child, preserving child rest pose.
      const pIdx = typeof canonicalNode[pName] === 'number' ? canonicalNode[pName] : canonicalNode.pelvis;
      const parentGlobal = oldGlobal[pIdx];
      const childGlobal = oldGlobal[canonicalNode[childName]];
      const pt = matTranslation(parentGlobal), ct = matTranslation(childGlobal);
      const mid = [(pt[0] + ct[0]) / 2, (pt[1] + ct[1]) / 2, (pt[2] + ct[2]) / 2];
      const dummyGlobal = matWithTranslation(parentGlobal, mid);
      local = matMul(matInverse(parentGlobal), dummyGlobal);
    } else {
      local = translateMatrix([0.02, 0, 0]);
    }
    canonicalNode[name] = { dummy: true, local };
  }

  // New parent names (canonical hierarchy for bones; old hierarchy for other nodes).
  const keptOldNodes = [];
  for (let i = 0; i < nodes.length; i++) {
    if (removedJointNodes.has(i)) continue;
    if (origJointSet.has(i) && !(CANON.has(nodes[i].name) && canonicalNode[nodes[i].name] === i)) continue;
    keptOldNodes.push(i);
  }
  const oldToNew = new Map();
  keptOldNodes.forEach((oldIdx, newIdx) => oldToNew.set(oldIdx, newIdx));
  const canonicalNewIndex = {};
  for (const name of BONE_ORDER) {
    const v = canonicalNode[name];
    if (typeof v === 'number') canonicalNewIndex[name] = oldToNew.get(v);
  }
  const baseNew = keptOldNodes.length;
  BONE_ORDER.forEach((name, k) => {
    if (canonicalNewIndex[name] === undefined) canonicalNewIndex[name] = baseNew + k;
  });

  const finalNodes = keptOldNodes.map(i => nodes[i]);
  const dummyEntries = [];
  for (const name of BONE_ORDER) {
    if (canonicalNewIndex[name] >= baseNew) {
      dummyEntries.push({ name, index: canonicalNewIndex[name] });
    }
  }
  // Ensure finalNodes indices line up with baseNew + k for every missing name.
  // (BONE_ORDER may contain existing bones after missing ones, so use an explicit map.)
  const reindexedDummies = [];
  let nextIndex = finalNodes.length;
  for (const name of BONE_ORDER) {
    if (canonicalNewIndex[name] >= baseNew) {
      canonicalNewIndex[name] = nextIndex++;
      reindexedDummies.push(name);
    }
  }
  // Guard: existing canonical bones mapped through oldToNew are all < baseNew.
  for (const name of BONE_ORDER) {
    if (canonicalNode[name] && typeof canonicalNode[name] === 'number') {
      canonicalNewIndex[name] = oldToNew.get(canonicalNode[name]);
    }
  }
  for (const name of reindexedDummies) {
    const entry = canonicalNode[name];
    finalNodes[canonicalNewIndex[name]] = {
      name,
      matrix: entry.local,
    };
  }

  // Parent in the new node list for every final node.
  const newParent = new Array(finalNodes.length).fill(undefined);
  // Non-joint kept nodes keep their originals unless their ancestor was removed.
  for (let newIdx = 0; newIdx < keptOldNodes.length; newIdx++) {
    const oldIdx = keptOldNodes[newIdx];
    if (origJointNodes.includes(oldIdx)) continue; // canonical bone, set below
    let p = oldParent[oldIdx];
    while (p !== undefined && !oldToNew.has(p)) p = oldParent[p];
    if (p !== undefined) newParent[newIdx] = oldToNew.get(p);
  }
  for (const name of BONE_ORDER) {
    const idx = canonicalNewIndex[name];
    const pName = PARENT[name];
    if (pName) {
      newParent[idx] = canonicalNewIndex[pName];
    } else {
      const oldIdx = canonicalNode[name];
      let p = typeof oldIdx === 'number' ? oldParent[oldIdx] : undefined;
      while (p !== undefined && !oldToNew.has(p)) p = oldParent[p];
      newParent[idx] = p !== undefined ? oldToNew.get(p) : undefined;
    }
  }

  // New global transform for every canonical bone. Existing bones keep their rest pose;
  // placeholder bones sit next to their parent or halfway to an existing child.
  const newGlobal = {};
  for (const name of BONE_ORDER) {
    const idx = canonicalNewIndex[name];
    if (canonicalNode[name] && typeof canonicalNode[name] === 'number') {
      newGlobal[name] = oldGlobal[canonicalNode[name]];
    } else {
      const pName = PARENT[name] || 'pelvis';
      const pGlobal = newGlobal[pName];
      const childName = BONE_ORDER.find(c => PARENT[c] === name && typeof canonicalNode[c] === 'number');
      if (childName !== undefined) {
        const childGlobal = oldGlobal[canonicalNode[childName]];
        const pt = matTranslation(pGlobal), ct = matTranslation(childGlobal);
        newGlobal[name] = matWithTranslation(pGlobal, [(pt[0]+ct[0])/2, (pt[1]+ct[1])/2, (pt[2]+ct[2])/2]);
      } else {
        newGlobal[name] = matMul(pGlobal, translateMatrix([0.02, 0, 0]));
      }
    }
  }

  // Local transforms for canonical bones whose parent changed or that are placeholders.
  for (const name of BONE_ORDER) {
    const idx = canonicalNewIndex[name];
    const oldIdx = canonicalNode[name];
    const pIdx = newParent[idx];
    const pName = pIdx !== undefined ? finalNodes[pIdx].name : null;
    if (typeof oldIdx === 'number') {
      const parentUnchanged = pIdx !== undefined && oldParent[oldIdx] === keptOldNodes[pIdx];
      if (!parentUnchanged && pIdx !== undefined) {
        const pGlobal = pIdx < keptOldNodes.length ? oldGlobal[keptOldNodes[pIdx]] : newGlobal[pName];
        const localM = matMul(matInverse(pGlobal), oldGlobal[oldIdx]);
        finalNodes[idx] = { name: finalNodes[idx].name, matrix: localM };
        delete finalNodes[idx].translation;
        delete finalNodes[idx].rotation;
        delete finalNodes[idx].scale;
      }
    } else {
      const pGlobal = pIdx !== undefined ? (newGlobal[pName] || (pIdx < keptOldNodes.length ? oldGlobal[keptOldNodes[pIdx]] : matIdentity())) : matIdentity();
      finalNodes[idx] = { name, matrix: matMul(matInverse(pGlobal), newGlobal[name]) };
    }
  }

  // Rebuild children arrays from newParent.
  for (const n of finalNodes) delete n.children;
  for (let i = 0; i < finalNodes.length; i++) {
    const p = newParent[i];
    if (p !== undefined) {
      (finalNodes[p].children ||= []).push(i);
    }
  }
  j.nodes = finalNodes;
  if (j.scenes) {
    for (const scene of j.scenes) {
      if (scene.nodes) scene.nodes = scene.nodes.map(n => oldToNew.get(n)).filter(n => n !== undefined);
    }
  }

  // Rewrite mesh skin weights to the canonical joint table.
  if (skin) {
    // Remap JOINTS_0 / WEIGHTS_0 on every primitive before rewriting the skin.
    const processed = new Set();
    for (const mesh of j.meshes || []) {
      for (const prim of mesh.primitives || []) {
        const jAcc = prim.attributes.JOINTS_0, wAcc = prim.attributes.WEIGHTS_0;
        if (jAcc === undefined || wAcc === undefined) continue;
        const key = jAcc + ':' + wAcc;
        if (processed.has(key)) continue;
        processed.add(key);
        const joints = readAcc(g, jAcc);
        const rawWeights = readAcc(g, wAcc);
        const wAccDef = j.accessors[wAcc];
        const wNorm = wAccDef.normalized
          ? (wAccDef.componentType === 5121 ? 1 / 255 : (wAccDef.componentType === 5123 ? 1 / 65535 : 1))
          : 1;
        for (let vi = 0; vi < joints.length; vi++) {
          const sums = new Map();
          for (let k = 0; k < 4; k++) {
            const slot = joints[vi][k];
            const w = rawWeights[vi][k] * wNorm;
            if (slot < 0 || slot >= slotRemap.length) continue;
            const target = slotRemap[slot];
            sums.set(target, (sums.get(target) || 0) + w);
          }
          let entries = [...sums.entries()].filter(([, w]) => w > 1e-8).sort((a, b) => b[1] - a[1]).slice(0, 4);
          if (entries.length === 0) entries = [[CANON_INDEX.get('pelvis'), 1]];
          const total = entries.reduce((s, [, w]) => s + w, 0) || 1;
          const newJ = [0, 0, 0, 0], newW = [0, 0, 0, 0];
          entries.forEach(([slot, w], k) => { newJ[k] = slot; newW[k] = w / total; });
          writeAcc(g, jAcc, vi, newJ);
          writeAcc(g, wAcc, vi, newW.map(w => w / wNorm));
        }
      }
    }

    // Inverse bind matrices: reuse original for existing bones, identity for placeholders.
    const oldIbm = skin.inverseBindMatrices !== undefined ? readAcc(g, skin.inverseBindMatrices) : null;
    const ibm = [];
    for (const name of BONE_ORDER) {
      const oldIdx = canonicalNode[name];
      if (typeof oldIdx === 'number' && oldIbm) {
        ibm.push(oldIbm[origSlotOfNode.get(oldIdx)] || matIdentity());
      } else {
        ibm.push(matIdentity());
      }
    }
    while (g.bin.length % 4) g.bin = Buffer.concat([g.bin, Buffer.alloc(1, 0)]);
    const offset = g.bin.length;
    const data = Buffer.alloc(ibm.length * 64);
    ibm.forEach((m, mi) => m.forEach((v, k) => data.writeFloatLE(v, mi * 64 + k * 4)));
    g.bin = Buffer.concat([g.bin, data]);
    j.bufferViews.push({ buffer: 0, byteOffset: offset, byteLength: data.length });
    j.accessors.push({ bufferView: j.bufferViews.length - 1, componentType: 5126, count: ibm.length, type: 'MAT4' });
    skin.inverseBindMatrices = j.accessors.length - 1;
    skin.joints = BONE_ORDER.map(n => canonicalNewIndex[n]);
    if (skin.skeleton !== undefined) {
      const mapped = oldToNew.get(skin.skeleton);
      if (mapped !== undefined) skin.skeleton = mapped;
      else skin.skeleton = canonicalNewIndex.pelvis;
    }
    if (j.buffers && j.buffers[0]) j.buffers[0].byteLength = g.bin.length;
  }

  // Drop channels for removed joints and map kept animation targets to new node indices.
  for (const anim of j.animations || []) {
    anim.channels = anim.channels.filter(ch => {
      if (ch.target.node === undefined) return false;
      const mapped = oldToNew.get(ch.target.node);
      if (mapped === undefined) return false;
      ch.target.node = mapped;
      return true;
    });
  }

  // Padding and write GLB.
  let jbuf = Buffer.from(JSON.stringify(j), 'utf8');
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
  console.log('normalized', inPath, '->', outPath,
    'removed', removedJointNodes.size, 'added', reindexedDummies.length,
    'animations', (j.animations || []).length);
}

const inPath = process.argv[2], outPath = process.argv[3];
if (!inPath || !outPath) {
  console.error('usage: node normalize_shared_skeleton.js <input.glb> <output.glb>');
  process.exit(1);
}
normalizeGlb(inPath, outPath);
