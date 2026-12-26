// Retarget the CoverShooter Unity FBX clips onto the shared Marine skeleton.
//
// Reads Saved/AssetGen/marine_animations/marine_animations_shared.glb and the CoverShooter
// FBX files under CoverShooter/, then writes:
//   Saved/AssetGen/marine_animations/cover_shooter.glb
//   Saved/AssetGen/marine_animations/cover_shooter_report.json
//
// The CoverShooter files have no full BindPose and store their exported frame in the static
// locals; the shared T-pose bind comes from CoverShooter/Tpose.fbx.meta. Each clip is
// turned to face +Z, its horizontal travel is removed (in-place), and the leg length is
// scaled to the Marine skeleton.
//
// Usage: node retarget_cover_shooter.js [shared_glb] [out_glb]
'use strict';
const fs = require('fs');
const path = require('path');
const K = require('./kubold_fbx.js');
const C = require('./cover_shooter_fbx.js');
const R = require('./retarget_kubold_rifle.js');
const { qmul, qconj, qnorm, qrot } = K;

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
function axisY(angle) { return [0, Math.sin(angle / 2), 0, Math.cos(angle / 2)]; }

// marine bone -> CoverShooter bone
const MAP = {
  pelvis: 'Hips',
  spine_01: 'Spine', spine_02: 'Spine1', spine_03: 'Spine2', neck_01: 'Neck', head: 'Head',
  clavicle_l: 'LeftShoulder', upperarm_l: 'LeftArm', lowerarm_l: 'LeftForeArm', hand_l: 'LeftHand',
  clavicle_r: 'RightShoulder', upperarm_r: 'RightArm', lowerarm_r: 'RightForeArm', hand_r: 'RightHand',
  thigh_l: 'LeftUpLeg', calf_l: 'LeftLeg', foot_l: 'LeftFoot', ball_l: 'LeftToeBase',
  thigh_r: 'RightUpLeg', calf_r: 'RightLeg', foot_r: 'RightFoot', ball_r: 'RightToeBase',
};
const FINGERS = ['thumb', 'index', 'middle', 'ring', 'pinky'];
const CS_FINGER = { thumb: 'Thumb', index: 'Index', middle: 'Middle', ring: 'Ring', pinky: 'Pinky' };
for (const finger of FINGERS) {
  for (const side of ['l', 'r']) {
    const cSide = side === 'l' ? 'Left' : 'Right';
    for (let j = 1; j <= 3; j++) MAP[`${finger}_0${j}_${side}`] = `${cSide}Hand${CS_FINGER[finger]}${j}`;
  }
}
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
const CS_DIR_CHILD = {
  Hips: 'Spine', Spine: 'Spine1', Spine1: 'Spine2', Spine2: 'Neck', Neck: 'Head',
  LeftShoulder: 'LeftArm', LeftArm: 'LeftForeArm', LeftForeArm: 'LeftHand', LeftHand: 'LeftHandMiddle1',
  RightShoulder: 'RightArm', RightArm: 'RightForeArm', RightForeArm: 'RightHand', RightHand: 'RightHandMiddle1',
  LeftUpLeg: 'LeftLeg', LeftLeg: 'LeftFoot', LeftFoot: 'LeftToeBase',
  RightUpLeg: 'RightLeg', RightLeg: 'RightFoot', RightFoot: 'RightToeBase',
};
for (const finger of ['Thumb', 'Index', 'Middle', 'Ring', 'Pinky']) for (const side of ['Left', 'Right']) {
  for (let j = 1; j <= 2; j++) CS_DIR_CHILD[`${side}Hand${finger}${j}`] = `${side}Hand${finger}${j + 1}`;
}

// key -> { fbx, move: 'forward' | 'backward' | 'hold', mode: 'loop' | 'hold' }
// move='forward'/'backward' sets the facing from the root travel direction (the files face
// +Z or -Z in different clips); move='hold' aligns the pelvis yaw from the T-pose bind.
const CLIPS = [
  { key: 'Cover_Rifle_WalkForward', fbx: 'CoverShooter/Rifle_Walk_Forward.fbx', mode: 'loop', move: 'forward' },
  { key: 'Cover_Rifle_RunBackward', fbx: 'CoverShooter/Rifle_Run_Bacward.fbx', mode: 'loop', move: 'backward' },
  { key: 'Cover_Pistol_WalkForward', fbx: 'CoverShooter/Pistol_Walk_Forward_001.fbx', mode: 'loop', move: 'forward' },
  { key: 'Cover_Pistol_RunBackward', fbx: 'CoverShooter/Pistol_Run_Backwards.fbx', mode: 'loop', move: 'backward' },
];

function buildBind(metaPath) {
  return C.loadBindMeta(metaPath);
}
function buildReference(mar, bind) {
  const csPos = bind.positions;
  const dirK = new Map();
  for (const [mb, cb] of Object.entries(MAP)) {
    const child = CS_DIR_CHILD[cb];
    if (child && csPos.has(child) && csPos.has(cb)) dirK.set(mb, norm(sub(csPos.get(child), csPos.get(cb))));
  }
  const ref = new Map();
  for (const mb of mar.order) {
    const cb = MAP[mb];
    if (!cb) continue;
    if (mb === 'pelvis') { ref.set(mb, mar.Q.get(mb)); continue; }
    const par = mar.parentName.get(mb);
    const inherited = qmul(ref.get(par), qmul(qconj(mar.Q.get(par)), mar.Q.get(mb)));
    const child = DIR_CHILD[mb];
    let Rq = inherited;
    if (child && dirK.has(mb)) {
      const dirRestLocal = qrot(qconj(mar.Q.get(mb)), norm(sub(mar.Pos.get(child), mar.Pos.get(mb))));
      const own = qrot(inherited, dirRestLocal);
      Rq = qmul(shortestArc(own, dirK.get(mb)), inherited);
    }
    ref.set(mb, Rq);
  }
  return { ref, q0: bind.quats, bindPos: bind.positions };
}

function bakeClip(mar, clip, bind, reference, projectRoot) {
  const c = C.loadClip(path.join(projectRoot, clip.fbx));
  const duration = c.tMax - c.tMin;
  const n = Math.round(duration * 30);
  const times = [];
  for (let i = 0; i <= n; i++) times.push(i / 30);
  if (Math.abs(times[n] - duration) > 1e-4) times.push(duration);
  const cbToMar = new Map(Object.entries(MAP).map(([mb, cb]) => [cb, mb]));
  const frames = times.map((t) => {
    const G = c.pose(c.tMin + t);
    const rot = new Map(), pos = new Map();
    for (const [cb, mb] of cbToMar) {
      const id = c.ids.get(cb);
      const g = id === undefined ? null : G.get(id);
      if (!g) continue;
      rot.set(mb, K.matToQuat(g));
      pos.set(mb, [g[12], g[13], g[14]]);
    }
    return { t, rot, pos };
  });
  const bindHips = reference.bindPos.get('Hips');
  const rawDelta = frames.map((f) => {
    const p = f.pos.get('pelvis');
    return [(p[0] - bindHips[0]) * 0.01, (p[1] - bindHips[1]) * 0.01, (p[2] - bindHips[2]) * 0.01];
  });
  const first = rawDelta[0], last = rawDelta[rawDelta.length - 1];
  const travelRaw = [last[0] - first[0], last[2] - first[2]];
  let facing = 0;
  if (clip.move === 'hold') {
    const dq = qmul(frames[0].rot.get('pelvis'), qconj(reference.q0.get('Hips')));
    facing = Math.atan2(2 * (dq[3] * dq[1] + dq[0] * dq[2]), 1 - 2 * (dq[1] * dq[1] + dq[2] * dq[2]));
  } else {
    facing = Math.atan2(travelRaw[0], travelRaw[1]);
    if (clip.move === 'backward') facing += Math.PI;
  }
  const qC = axisY(-facing);
  const hipsDelta = rawDelta.map((d) => qrot(qC, d));
  const travel = [hipsDelta[hipsDelta.length - 1][0] - hipsDelta[0][0], hipsDelta[hipsDelta.length - 1][2] - hipsDelta[0][2]];
  const coverLeg = (reference.bindPos.get('LeftUpLeg')[1] - reference.bindPos.get('LeftFoot')[1]) * 0.01;
  const marLeg = mar.Pos.get('thigh_l')[1] - mar.Pos.get('foot_l')[1];
  const s = marLeg / coverLeg;
  const count = hipsDelta.length;
  const meanEnd = [0, 0, 0];
  for (let a = 0; a < 3; a++) meanEnd[a] = hipsDelta.reduce((sum, d) => sum + d[a], 0) / count;
  const meanAdj = clip.mode === 'loop'
    ? [meanEnd[0] - travel[0] / 2, meanEnd[2] - travel[1] / 2]
    : [meanEnd[0], meanEnd[2]];
  const pelvisRest = mar.Pos.get('pelvis');
  const clipInfo = {
    key: clip.key, source: clip.fbx, duration, frames: times.length, mode: clip.mode,
    naturalSpeed: duration > 0 ? Math.hypot(travelRaw[0], travelRaw[1]) / duration : 0,
    yawDeg: Number((-facing / D2R).toFixed(1)),
    travelCm: travel.map((v) => Number((v * 100).toFixed(1))),
    hipsMeanDelta: meanEnd.map((v) => Number(v.toFixed(3))),
    legScale: Number(s.toFixed(4)),
  };
  const rotations = [], translations = [];
  let prev = new Map();
  for (let fi = 0; fi < frames.length; fi++) {
    const f = frames[fi];
    const dq = new Map();
    for (const [mb, cb] of Object.entries(MAP)) {
      const q0 = reference.q0.get(cb), q1 = f.rot.get(mb);
      if (q0 && q1) dq.set(mb, qmul(qC, qmul(q1, qconj(q0))));
    }
    const world = new Map(), local = new Map();
    for (const mb of mar.order) {
      if (!MAP[mb]) continue;
      const w = qmul(dq.get(mb), reference.ref.get(mb));
      world.set(mb, w);
      const par = mb === 'pelvis' ? null : mar.parentName.get(mb);
      const parW = par ? world.get(par) : mar.armQ;
      local.set(mb, qnorm(qmul(qconj(parW), w)));
    }
    const d = hipsDelta[fi];
    let dx = d[0], dz = d[2];
    if (clip.mode === 'loop') {
      const u = count > 1 ? fi / (count - 1) : 0;
      dx -= u * travel[0]; dz -= u * travel[1];
    }
    dx -= meanAdj[0]; dz -= meanAdj[1];
    const pWorld = [pelvisRest[0] + s * dx, pelvisRest[1] + s * d[1], pelvisRest[2] + s * dz];
    const pLocal = qrot(qconj(mar.armQ), sub(pWorld, mar.armPos));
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
  return { clipInfo, times, rotations, translations, order: mar.order.filter((mb) => MAP[mb]) };
}

module.exports = { MAP, CLIPS, buildBind, buildReference, bakeClip };

if (require.main === module) {
  const PROJECT_ROOT = path.resolve(__dirname, '..', '..');
  const GEN_DIR = path.join(PROJECT_ROOT, 'Saved', 'AssetGen', 'marine_animations');
  const shared = process.argv[2] || path.join(GEN_DIR, 'marine_animations_shared.glb');
  const out = process.argv[3] || path.join(GEN_DIR, 'cover_shooter.glb');
  const reportPath = path.join(GEN_DIR, 'cover_shooter_report.json');
  if (!fs.existsSync(shared)) { console.error('missing shared Marine GLB: ' + shared); process.exit(1); }
  const metaPath = path.join(PROJECT_ROOT, 'CoverShooter', 'Tpose.fbx.meta');
  if (!fs.existsSync(metaPath)) { console.error('missing CoverShooter bind meta: ' + metaPath); process.exit(1); }
  const mar = R.buildMarine(shared);
  const bind = buildBind(metaPath);
  const reference = buildReference(mar, bind);
  const clips = [], infos = [];
  for (const clip of CLIPS) {
    const fbxPath = path.join(PROJECT_ROOT, clip.fbx);
    if (!fs.existsSync(fbxPath)) { console.error('missing FBX: ' + fbxPath); process.exit(1); }
    const baked = bakeClip(mar, clip, bind, reference, PROJECT_ROOT);
    clips.push(baked);
    infos.push(baked.clipInfo);
    const i = baked.clipInfo;
    console.log('  ' + i.key + ': ' + i.duration.toFixed(3) + ' s, ' + i.frames + ' frames, natural speed '
      + i.naturalSpeed.toFixed(2) + ' m/s, yaw ' + i.yawDeg + ' deg, travel ' + i.travelCm.join(',') + ' cm');
  }
  const size = R.writeGlb(shared, out, clips);
  fs.writeFileSync(reportPath, JSON.stringify({ source_glb: shared, output_glb: out, bind: metaPath, clips: infos }, null, 2));
  console.log('wrote ' + out + ' (' + size + ' bytes)');
  console.log('wrote ' + reportPath);
}
