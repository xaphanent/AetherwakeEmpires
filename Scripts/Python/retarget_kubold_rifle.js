// Retarget the Kubold rifle and cover FBX clips onto the shared Marine skeleton.
//
// Reads Saved/AssetGen/marine_animations/marine_animations_shared.glb (built by
// Scripts/build_marine_animations.ps1) and the Kubold FBX files under Kubold/, then writes:
//   Saved/AssetGen/marine_animations/kubold_rifle.glb         Marine skeleton + Kubold clips
//   Saved/AssetGen/marine_animations/kubold_rifle_report.json clip list, lengths, natural speeds
// The GLB keeps the shared skeleton nodes, mesh and skin and replaces only the animation list.
// Clips: Kubold_Rifle_Idle, Kubold_Rifle_WalkFwdLoop, Kubold_Rifle_RunFwdLoop,
//        Kubold_Rifle_RunBwdLoop, Kubold_Rifle_SprintLoop, Kubold_CoverLo_AimR.
// Kubold CoverHi_AimR is not baked: it is a ducked side-cover aim (hands at about 1.0 m)
// that stays under the game's 160 cm high-cover rim.
//
// Usage: node retarget_kubold_rifle.js [shared_glb] [out_glb]
'use strict';
const fs = require('fs');
const path = require('path');
const K = require('./kubold_fbx.js');
const P = require('./kubold_pose.js');
const M = require('./marine_glb.js');
const { qmul, qconj, qnorm, qslerp, qrot } = K;

const D2R = Math.PI / 180;
const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const norm = (a) => { const l = Math.hypot(a[0], a[1], a[2]) || 1; return [a[0] / l, a[1] / l, a[2] / l]; };
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
function shortestArc(a, b) {
  const u = norm(a), v = norm(b);
  const d = Math.max(-1, Math.min(1, dot(u, v)));
  if (d > 0.999999) return [0, 0, 0, 1];
  if (d < -0.999999) {
    let ax = cross([1, 0, 0], u); if (Math.hypot(ax[0], ax[1], ax[2]) < 1e-4) ax = cross([0, 1, 0], u);
    ax = norm(ax);
    return [ax[0], ax[1], ax[2], 0];
  }
  const c = cross(u, v);
  return qnorm([c[0], c[1], c[2], 1 + d]);
}

// marine bone -> kubold bone
const MAP = {
  pelvis: 'Hips',
  spine_01: 'Spine', spine_03: 'Spine1', neck_01: 'Neck', head: 'Head',
  clavicle_l: 'LeftShoulder', upperarm_l: 'LeftArm', lowerarm_l: 'LeftForeArm', hand_l: 'LeftHand',
  clavicle_r: 'RightShoulder', upperarm_r: 'RightArm', lowerarm_r: 'RightForeArm', hand_r: 'RightHand',
  thigh_l: 'LeftUpLeg', calf_l: 'LeftLeg', foot_l: 'LeftFoot', ball_l: 'LeftToeBase',
  thigh_r: 'RightUpLeg', calf_r: 'RightLeg', foot_r: 'RightFoot', ball_r: 'RightToeBase',
};
const FINGERS = ['Thumb', 'Index', 'Middle', 'Ring', 'Pinky'].map((f) => f.toLowerCase());
const KB_FINGER = { thumb: 'Thumb', index: 'Index', middle: 'Middle', ring: 'Ring', pinky: 'Pinky' };
for (const finger of FINGERS) {
  for (const side of ['l', 'r']) {
    const kSide = side === 'l' ? 'Left' : 'Right';
    for (let j = 1; j <= 3; j++) MAP[`${finger}_0${j}_${side}`] = `${kSide}Hand${KB_FINGER[finger]}${j}`;
  }
}
// marine direction child (next joint along the limb, used for the reference aim)
const DIR_CHILD = {
  pelvis: 'spine_01', spine_01: 'spine_02', spine_02: 'spine_03', spine_03: 'neck_01', neck_01: 'head',
  clavicle_l: 'upperarm_l', upperarm_l: 'lowerarm_l', lowerarm_l: 'hand_l', hand_l: 'middle_01_l',
  clavicle_r: 'upperarm_r', upperarm_r: 'lowerarm_r', lowerarm_r: 'hand_r', hand_r: 'middle_01_r',
  thigh_l: 'calf_l', calf_l: 'foot_l', foot_l: 'ball_l', thigh_r: 'calf_r', calf_r: 'foot_r', foot_r: 'ball_r',
};
for (const finger of FINGERS) for (const side of ['l', 'r']) {
  DIR_CHILD[`${finger}_01_${side}`] = `${finger}_02_${side}`;
  DIR_CHILD[`${finger}_02_${side}`] = `${finger}_03_${side}`;
}
// kubold direction child for the reference aim (the bind pose bone chain)
const KB_DIR_CHILD = {
  Hips: 'Spine', Spine: 'Spine1', Spine1: 'Neck', Neck: 'Head',
  LeftShoulder: 'LeftArm', LeftArm: 'LeftForeArm', LeftForeArm: 'LeftHand', LeftHand: 'LeftHandMiddle1',
  RightShoulder: 'RightArm', RightArm: 'RightForeArm', RightForeArm: 'RightHand', RightHand: 'RightHandMiddle1',
  LeftUpLeg: 'LeftLeg', LeftLeg: 'LeftFoot', LeftFoot: 'LeftToeBase', LeftToeBase: 'LeftToeBase_END',
  RightUpLeg: 'RightLeg', RightLeg: 'RightFoot', RightFoot: 'RightToeBase', RightToeBase: 'RightToeBase_END',
};
for (const finger of ['Thumb', 'Index', 'Middle', 'Ring', 'Pinky']) for (const side of ['Left', 'Right']) {
  for (let j = 1; j <= 3; j++) KB_DIR_CHILD[`${side}Hand${finger}${j}`] = `${side}Hand${finger}${j + 1}`;
}

// Clips to bake: key -> { fbx, take, mode }
// mode 'loop' removes the forward drift (in-place locomotion), 'hold' centers the hips over the capsule.
const CLIPS = [
  { key: 'Kubold_Rifle_Idle', fbx: 'Kubold/RifleAnimsetPro/Animations/RifleAnimsetPro.fbx', take: 'Rifle_Idle', mode: 'hold' },
  { key: 'Kubold_Rifle_WalkFwdLoop', fbx: 'Kubold/RifleAnimsetPro/Animations/RifleAnimsetPro.fbx', take: 'Rifle_WalkFwdLoop', mode: 'loop' },
  { key: 'Kubold_Rifle_RunFwdLoop', fbx: 'Kubold/RifleAnimsetPro/Animations/RifleAnimsetPro_Additionals.fbx', take: 'Rifle_RunFwdLoop', mode: 'loop' },
  { key: 'Kubold_Rifle_RunBwdLoop', fbx: 'Kubold/RifleAnimsetPro/Animations/RifleAnimsetPro_Additionals.fbx', take: 'Rifle_RunBwdLoop', mode: 'loop' },
  { key: 'Kubold_Rifle_SprintLoop', fbx: 'Kubold/RifleAnimsetPro/Animations/RifleAnimsetPro_Sprint.fbx', take: 'Rifle_SprintLoop', mode: 'loop' },
  { key: 'Kubold_CoverLo_AimR', fbx: 'Kubold/CoverRifleAnimsetPro/Animations/CoverRifleAnimsetPro.fbx', take: 'CoverLo_AimR', mode: 'hold' },
];

function buildMarine(sharedPath) {
  const glb = M.loadGlb(sharedPath);
  const rest = M.restData(glb);
  const { json } = glb;
  const parentName = new Map();
  json.nodes.forEach((n, i) => {
    if (n.name && n.name.startsWith('SmartRigArmature')) return;
    const p = rest.parent.get(i);
    if (p !== undefined) parentName.set(n.name, json.nodes[p].name);
  });
  const order = [];
  const visit = (name) => {
    order.push(name);
    json.nodes.forEach((n) => { if (parentName.get(n.name) === name) visit(n.name); });
  };
  visit('pelvis');
  const Q = new Map(), Pos = new Map();
  for (const name of order) {
    const i = rest.byName.get(name);
    const g = rest.globals.get(i);
    const a = [g[0], g[1], g[2], g[4], g[5], g[6], g[8], g[9], g[10]];
    // column-vector rotation matrix at g[0..10] (col*4+row) -> quat
    const m00 = g[0], m10 = g[1], m20 = g[2], m01 = g[4], m11 = g[5], m21 = g[6], m02 = g[8], m12 = g[9], m22 = g[10];
    const tr = m00 + m11 + m22;
    let x, y, z, w;
    if (tr > 0) { const s = Math.sqrt(tr + 1) * 2; w = 0.25 * s; x = (m21 - m12) / s; y = (m02 - m20) / s; z = (m10 - m01) / s; }
    else if (m00 > m11 && m00 > m22) { const s = Math.sqrt(1 + m00 - m11 - m22) * 2; w = (m21 - m12) / s; x = 0.25 * s; y = (m01 + m10) / s; z = (m02 + m20) / s; }
    else if (m11 > m22) { const s = Math.sqrt(1 + m11 - m00 - m22) * 2; w = (m02 - m20) / s; x = (m01 + m10) / s; y = 0.25 * s; z = (m12 + m21) / s; }
    else { const s = Math.sqrt(1 + m22 - m00 - m11) * 2; w = (m10 - m01) / s; x = (m02 + m20) / s; y = (m12 + m21) / s; z = 0.25 * s; }
    Q.set(name, qnorm([x, y, z, w]));
    Pos.set(name, [g[12], g[13], g[14]]);
  }
  const armI = rest.byName.get('SmartRigArmature');
  const armG = rest.globals.get(armI);
  const armQ = qnorm([armG[0], armG[1], armG[2], armG[5]]);
  // armature rest rotation quaternion from its column matrix
  const a00 = armG[0], a10 = armG[1], a20 = armG[2], a01 = armG[4], a11 = armG[5], a21 = armG[6], a02 = armG[8], a12 = armG[9], a22 = armG[10];
  // robust: use matToQuat on a row matrix (transpose glTF col matrix -> row matrix)
  const rowM = [a00, a10, a20, 0, a01, a11, a21, 0, a02, a12, a22, 0, armG[12], armG[13], armG[14], 1];
  const armQ2 = K.matToQuat(rowM);
  const armPos = [armG[12], armG[13], armG[14]];
  return { glb, rest, json, order, parentName, Q, Pos, armQ: armQ2, armPos, nodeIndex: rest.byName };
}

function buildReference(mar, bindFbx) {
  // Kubold bind globals for the mapped bones (by name)
  const bind = P.bindGlobals(bindFbx);
  const kbNameToId = new Map();
  for (const [id, m] of bindFbx.models) kbNameToId.set(m.name, id);
  const kbPos = new Map(), kbQ = new Map();
  for (const [name, id] of kbNameToId) {
    const g = bind.get(id);
    if (!g) continue;
    kbPos.set(name, [g[12], g[13], g[14]]);
    kbQ.set(name, K.matToQuat(g));
  }
  const dirK = new Map();
  for (const [mb, kb] of Object.entries(MAP)) {
    const child = KB_DIR_CHILD[kb];
    if (child && kbPos.has(child)) dirK.set(mb, norm(sub(kbPos.get(child), kbPos.get(kb))));
  }
  // spine_02 reference direction: midpoint between Spine and Spine1 bind directions
  const ds1 = dirK.get('spine_01'), ds3 = dirK.get('spine_03');
  if (ds1 && ds3) dirK.set('spine_02', norm([ds1[0] + ds3[0], ds1[1] + ds3[1], ds1[2] + ds3[2]]));
  const ref = new Map();
  for (const mb of mar.order) {
    const kb = MAP[mb] || (mb === 'spine_02' ? mb : null);
    if (!kb) continue;
    if (mb === 'pelvis') { ref.set(mb, mar.Q.get(mb)); continue; }
    const par = mar.parentName.get(mb);
    const inherited = qmul(ref.get(par), qmul(qconj(mar.Q.get(par)), mar.Q.get(mb)));
    const child = DIR_CHILD[mb];
    let R = inherited;
    if (child && dirK.has(mb)) {
      const dirRestLocal = qrot(qconj(mar.Q.get(mb)), norm(sub(mar.Pos.get(child), mar.Pos.get(mb))));
      const own = qrot(inherited, dirRestLocal);
      R = qmul(shortestArc(own, dirK.get(mb)), inherited);
      // hinge legs: rebuild lower leg / forearm twist from the parent's reference plus the rest twist
      if (mb === 'calf_l' || mb === 'calf_r' || mb === 'lowerarm_l' || mb === 'lowerarm_r') { /* keep natural swing */ }
    }
    ref.set(mb, R);
  }
  return { ref, kbPos, kbQ, dirK };
}

function bakeClip(mar, clip, fbx, locals, bindFbx) {
  const sampler = P.sampleTake(fbx, clip.take);
  const bl = { L: locals };
  const kbNameToId = new Map();
  for (const [id, m] of fbx.models) kbNameToId.set(m.name, id);
  const { ref } = clip.reference;
  const duration = sampler.tMax - sampler.tMin;
  const n = Math.round(duration * 30);
  const dt = 1 / 30;
  const times = [];
  for (let i = 0; i <= n; i++) times.push(i * dt);
  if (Math.abs(times[n] - duration) > 1e-4) times.push(duration);
  const frames = times.map((t) => {
    const ov = sampler.sample(sampler.tMin + t);
    const G = P.poseGlobals(fbx, bl.L, ov);
    const rot = new Map(), pos = new Map();
    for (const [kb, id] of kbNameToId) {
      const g = G.get(id);
      rot.set(kb, K.matToQuat(g));
      pos.set(kb, [g[12], g[13], g[14]]);
    }
    return { t, rot, pos };
  });
  // hips delta (cm) from bind, for root motion / centering (bind skeleton from the main rifle file)
  const bind = P.bindGlobals(bindFbx);
  const bindId = new Map();
  for (const [id, m] of bindFbx.models) bindId.set(m.name, id);
  const hipsBindPos = kbPos(bind, bindId, 'Hips');
  // Kubold root bone forward travel tells the natural clip speed and direction.
  const rootTravel = [frames[frames.length - 1].pos.get('Root')[0] - frames[0].pos.get('Root')[0],
    frames[frames.length - 1].pos.get('Root')[2] - frames[0].pos.get('Root')[2]];
  const hipsDelta = frames.map((f) => {
    const p = f.pos.get('Hips');
    return [(p[0] - hipsBindPos[0]) * 0.01, (p[1] - hipsBindPos[1]) * 0.01, (p[2] - hipsBindPos[2]) * 0.01];
  });
  // leg length scale
  const kbLeg = (kbPos(bind, bindId, 'LeftUpLeg')[1] - kbPos(bind, bindId, 'LeftFoot')[1]) * 0.01;
  const marLeg = mar.Pos.get('thigh_l')[1] - mar.Pos.get('foot_l')[1];
  const s = marLeg / kbLeg;
  // horizontal corrections
  const count = hipsDelta.length;
  const meanEnd = [0, 0, 0];
  for (let a = 0; a < 3; a++) meanEnd[a] = hipsDelta.reduce((sum, d) => sum + d[a], 0) / count;
  const travel = [hipsDelta[count - 1][0] - hipsDelta[0][0], hipsDelta[count - 1][2] - hipsDelta[0][2]];
  const meanAdj = [meanEnd[0] - travel[0] / 2, meanEnd[2] - travel[1] / 2];
  const pelvisRest = mar.Pos.get('pelvis');
  const clipInfo = {
    key: clip.key, take: clip.take, mode: clip.mode, source: clip.fbx, duration, frames: times.length,
    rootTravelCm: [Number(rootTravel[0].toFixed(1)), Number(rootTravel[1].toFixed(1))],
    naturalSpeed: duration > 0 ? Math.hypot(rootTravel[0], rootTravel[1]) / 100 / duration : 0,
    hipsMeanDelta: meanEnd.map((v) => Number(v.toFixed(3))),
    hipsTravel: travel.map((v) => Number(v.toFixed(3))),
    legScale: Number(s.toFixed(4)),
  };
  const rotations = [], translations = [];
  let prev = new Map();
  for (let fi = 0; fi < frames.length; fi++) {
    const f = frames[fi];
    // per-bone world deltas from the Kubold bind
    const dq = new Map();
    for (const [mb, kb] of Object.entries(MAP)) {
      const q0 = clip.reference.kbQ.get(kb);
      const q1 = f.rot.get(kb);
      if (q0 && q1) dq.set(mb, qmul(q1, qconj(q0)));
    }
    if (dq.has('spine_01') && dq.has('spine_03')) dq.set('spine_02', qslerp(dq.get('spine_01'), dq.get('spine_03'), 0.5));
    const world = new Map();
    const local = new Map();
    for (const mb of mar.order) {
      if (!MAP[mb] && mb !== 'spine_02') continue;
      const w = qmul(dq.get(mb), ref.get(mb));
      world.set(mb, w);
      const par = mb === 'pelvis' ? null : mar.parentName.get(mb);
      const parW = par ? world.get(par) : mar.armQ;
      local.set(mb, qnorm(qmul(qconj(parW), w)));
    }
    // pelvis world position
    const d = hipsDelta[fi];
    let dx = d[0], dz = d[2];
    if (clip.mode === 'loop') {
      const u = count > 1 ? fi / (count - 1) : 0;
      dx -= u * travel[0]; dz -= u * travel[1];
    }
    dx -= meanAdj[0]; dz -= meanAdj[1];
    const pWorld = [pelvisRest[0] + s * dx, pelvisRest[1] + s * d[1], pelvisRest[2] + s * dz];
    const pLocal = qrot(qconj(mar.armQ), sub(pWorld, mar.armPos));
    // per joint rotation (with sign continuity) and pelvis translation
    const rotRow = new Map();
    for (const mb of mar.order) {
      if (!local.has(mb)) continue;
      let q = local.get(mb);
      if (fi > 0) {
        const pq = prev.get(mb);
        if (pq && (q[0] * pq[0] + q[1] * pq[1] + q[2] * pq[2] + q[3] * pq[3]) < 0) q = [-q[0], -q[1], -q[2], -q[3]];
      }
      rotRow.set(mb, q);
    }
    prev = rotRow;
    rotations.push(rotRow);
    translations.push(pLocal);
  }
  return { clipInfo, times, rotations, translations, order: mar.order.filter((mb) => MAP[mb] || mb === 'spine_02') };
}

function kbPos(bind, map, name) {
  const g = bind.get(map.get(name));
  return [g[12], g[13], g[14]];
}

// ---- GLB writing ----
function appendAccessor(state, array, type, compType, withBounds) {
  // state: {json, binChunks: [Buffer], viewOffset}
  const { json } = state;
  const compCount = type === 'SCALAR' ? 1 : type === 'VEC3' ? 3 : 4;
  const buf = Buffer.alloc(array.length * 4);
  for (let i = 0; i < array.length; i++) buf.writeFloatLE(array[i], i * 4);
  const offset = state.binLength;
  state.chunks.push(buf);
  state.binLength += buf.length;
  // pad to 4 bytes so every view starts aligned
  const pad = (4 - (state.binLength % 4)) % 4;
  if (pad) { state.chunks.push(Buffer.alloc(pad)); state.binLength += pad; }
  json.bufferViews.push({ buffer: 0, byteOffset: offset, byteLength: buf.length });
  const acc = { bufferView: json.bufferViews.length - 1, componentType: 5126, count: array.length / compCount, type };
  if (withBounds) {
    const min = new Array(compCount).fill(Infinity), max = new Array(compCount).fill(-Infinity);
    for (let i = 0; i < array.length; i++) { const c = i % compCount; min[c] = Math.min(min[c], array[i]); max[c] = Math.max(max[c], array[i]); }
    acc.min = min; acc.max = max;
  }
  json.accessors.push(acc);
  return json.accessors.length - 1;
}
function writeGlb(sharedPath, outPath, clips) {
  const glb = M.loadGlb(sharedPath);
  const json = JSON.parse(JSON.stringify(glb.json));
  // keep only the skeleton node index for animation targets
  const state = { json, chunks: [], binLength: glb.bin.length };
  if (!json.bufferViews) json.bufferViews = [];
  if (!json.accessors) json.accessors = [];
  json.animations = [];
  for (const clip of clips) {
    const { order, times, rotations, translations } = clip;
    const timeAcc = appendAccessor(state, times, 'SCALAR', 5126, true);
    const samplers = [], channels = [];
    for (const mb of order) {
      const nodeIdx = json.nodes.findIndex((n) => n.name === mb);
      if (nodeIdx < 0) throw new Error('marine joint missing in GLB: ' + mb);
      const flat = [];
      for (const frame of rotations) { const q = frame.get(mb); flat.push(q[0], q[1], q[2], q[3]); }
      const acc = appendAccessor(state, flat, 'VEC4', 5126, false);
      samplers.push({ input: timeAcc, output: acc, interpolation: 'LINEAR' });
      channels.push({ sampler: samplers.length - 1, target: { node: nodeIdx, path: 'rotation' } });
      if (mb === 'pelvis') {
        const tf = [];
        for (const t of translations) tf.push(t[0], t[1], t[2]);
        const tAcc = appendAccessor(state, tf, 'VEC3', 5126, false);
        samplers.push({ input: timeAcc, output: tAcc, interpolation: 'LINEAR' });
        channels.push({ sampler: samplers.length - 1, target: { node: nodeIdx, path: 'translation' } });
      }
    }
    json.animations.push({ name: clip.clipInfo.key, samplers, channels });
  }
  // assemble GLB: json chunk + bin chunk
  const binBuf = Buffer.concat([glb.bin, ...state.chunks]);
  json.buffers[0].byteLength = binBuf.length;
  let jsonStr = JSON.stringify(json);
  while (jsonStr.length % 4 !== 0) jsonStr += ' ';
  const jsonBuf = Buffer.from(jsonStr, 'utf8');
  const total = 12 + 8 + jsonBuf.length + 8 + binBuf.length;
  const head = Buffer.alloc(12);
  head.writeUInt32LE(0x46546C67, 0); head.writeUInt32LE(2, 4); head.writeUInt32LE(total, 8);
  const jh = Buffer.alloc(8); jh.writeUInt32LE(jsonBuf.length, 0); jh.writeUInt32LE(0x4E4F534A, 4);
  const bh = Buffer.alloc(8); bh.writeUInt32LE(binBuf.length, 0); bh.writeUInt32LE(0x004E4942, 4);
  fs.writeFileSync(outPath, Buffer.concat([head, jh, jsonBuf, bh, binBuf]));
  return state.binLength;
}

module.exports = { MAP, CLIPS, buildMarine, buildReference, bakeClip, writeGlb };

if (require.main === module) {
  const PROJECT_ROOT = path.resolve(__dirname, '..', '..');
  const GEN_DIR = path.join(PROJECT_ROOT, 'Saved', 'AssetGen', 'marine_animations');
  const shared = process.argv[2] || path.join(GEN_DIR, 'marine_animations_shared.glb');
  const out = process.argv[3] || path.join(GEN_DIR, 'kubold_rifle.glb');
  const reportPath = path.join(GEN_DIR, 'kubold_rifle_report.json');
  if (!fs.existsSync(shared)) { console.error('missing shared Marine GLB: ' + shared); process.exit(1); }
  const mar = buildMarine(shared);
  const fbxCache = new Map();
  const clips = [];
  const infos = [];
  const riflePath = path.join(PROJECT_ROOT, 'Kubold', 'RifleAnimsetPro', 'Animations', 'RifleAnimsetPro.fbx');
  if (!fs.existsSync(riflePath)) { console.error('missing FBX: ' + riflePath); process.exit(1); }
  const bindFbx = K.parseFbx(riflePath);
  for (const clip of CLIPS) {
    const fbxPath = path.join(PROJECT_ROOT, clip.fbx);
    if (!fs.existsSync(fbxPath)) { console.error('missing FBX: ' + fbxPath); process.exit(1); }
    if (!fbxCache.has(fbxPath)) fbxCache.set(fbxPath, K.parseFbx(fbxPath));
    const fbx = fbxCache.get(fbxPath);
    clip.reference = buildReference(mar, bindFbx);
    const bl = P.bindLocals(fbx);
    const locals = bl.L.size ? bl.L : P.bindLocalsFrom(fbx, bindFbx).L;
    const baked = bakeClip(mar, clip, fbx, locals, bindFbx);
    clips.push(baked);
    infos.push(baked.clipInfo);
    const info = baked.clipInfo;
    console.log('  ' + info.key + ' <- ' + info.take + ': ' + info.duration.toFixed(3) + ' s, ' + info.frames + ' frames, natural speed ' + info.naturalSpeed.toFixed(2) + ' m/s');
  }
  const size = writeGlb(shared, out, clips);
  fs.writeFileSync(reportPath, JSON.stringify({ source_glb: shared, output_glb: out, clips: infos }, null, 2));
  console.log('wrote ' + out + ' (' + size + ' bytes)');
  console.log('wrote ' + reportPath);
}
