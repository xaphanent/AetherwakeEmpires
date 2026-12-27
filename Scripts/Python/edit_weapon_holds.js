// Re-author both arms of every weapon-holding animation so the right hand grips the
// handle and the left hand supports the barrel. The body, legs and head stay animated.
// glTF axes for these clips: +X = character left, +Y = up, +Z = character forward.
// Run with Bun:
//   bun edit_weapon_holds.js <input.glb> <output.glb>
//   bun edit_weapon_holds.js <shared.glb> --check   (read-only level-hold guard)
// With --vault the vault clip gets the two-hand rifle hold across the chest; the body,
// legs and head keep the clip's own vault motion.
const fs = require('fs');

const compSize = {5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4};
const compCount = {SCALAR: 1, VEC2: 2, VEC3: 3, VEC4: 4, MAT4: 16};

// Right-hand grip from Walk_Forward_While_Shooting_inplace, sampled with the pelvis root
// rotation locked to its reference pose (Unreal root lock). The old fixed left-hand world
// rotation REF_HAND_L kinked the wrist against the forearm, so the long-gun support hand
// is now built from the forearm (see makeSupportHand).
const REF_HAND_R = qnorm([-0.7660, -0.1927, 0.1422, -0.5966]);
const REF_HAND_L = qnorm([-0.6122, 0.5523, 0.4909, -0.2814]);

// Support hand on the weapon fore-end: palm up, fingers along the barrel, wrist bend capped.
const SUPPORT_MAX_WRIST_BEND_DEG = 32;

// Right wrist target relative to the shoulder midpoint [left, up, forward] in metres.
// The left wrist sits d metres forward of the right wrist, on the same line. An optional
// drop lowers the left wrist by that many metres so the weapon line points at the deck.
const HOLDS = {
  Idle: { grip: [-0.05, -0.18, 0.10], d: 0.16 },
  Combat_Stance: { grip: [-0.04, 0.00, 0.14], d: 0.16 },
  Crouch_and_Step_Back: { grip: [-0.05, -0.14, 0.12], d: 0.16 },
  // Shared crouch-walk backward clip: the enemy reload clip and a Marine showcase clip. It
  // keeps the level two-hand hold (no drop), so the barrel follows the facing for the
  // hand-line rigs and the left palm sits on the weapon line. The Sniper cover low-ready
  // hold (muzzle toward the deck) is its own clip, Sniper_CoverCrouching, below.
  Cautious_Crouch_Walk_Backward_inplace: { grip: [-0.05, -0.24, 0.07], d: 0.16 },
  Cautious_Crouch_Walk_Forward_inplace: { grip: [-0.05, -0.18, 0.12], d: 0.16 },
  Crouch_Walk_Left_with_Gun_inplace: { grip: [-0.04, -0.04, 0.13], d: 0.16 },
  Rifle_Charge_inplace: { grip: [-0.05, -0.20, 0.12], d: 0.16 },
  Walk_Backward_with_Gun_inplace: { grip: [-0.04, -0.04, 0.13], d: 0.16 },
  Walk_Fight_Forward_inplace: { grip: [-0.05, -0.10, 0.13], d: 0.16 },
  Walk_Forward_While_Shooting_inplace: { grip: [-0.04, -0.02, 0.14], d: 0.16 },
};
const DEFAULT_HOLD = { grip: [-0.05, -0.10, 0.12], d: 0.16 };

// Shared clips must keep the level two-hand hold: the left wrist sits straight ahead of the
// right wrist (+Z forward, no upward or downward drop), so the barrel line has no tilt and
// dots 1.0 on forward. A family hold with a drop (Sniper low-ready) must stay in its own clip.
const LEVEL_HOLD_MAX_TILT_DEG = 1.0;
const LEVEL_HOLD_MIN_FORWARD_DOT = 0.999;

// Kubold rifle clips keep their retargeted body and legs, but the Kubold arm poses carry
// the rifle across the chest: the left hand sits 16 cm to the left of the right hand, so
// the barrel points 26 degrees left of the facing in the idle and the left hand leaves
// the weapon in the run. Re-solve both arms to the shared rifle hold for the idle, walk
// and run clips so the left wrist sits d metres straight ahead of the right wrist. The
// sprint and low-cover aim clips keep their Kubold arm poses.
const KUBOLD_HOLDS = {
  Kubold_Rifle_Idle: { grip: [-0.05, -0.18, 0.10], d: 0.16 },
  Kubold_Rifle_WalkFwdLoop: { grip: [-0.05, -0.10, 0.13], d: 0.16 },
  // Run, backpedal run and sprint (upright locomotion): the support hand sits on the fore-end
  // of the long rifle body. The 0.16 m hold put it on the magazine well in the run (see
  // WeaponHold_Medium_Rifle_Locomotion.png), and the Kubold arm poses carry the rifle across
  // the chest, 16 cm left of the facing: the left hand sat about 18 cm off the rifle centre
  // line. 0.32 m puts the left wrist ahead of the magazine, on the handguard, straight along
  // the clip forward axis (the default barrel direction along the facing).
  Kubold_Rifle_RunFwdLoop: { grip: [-0.05, -0.20, 0.12], d: 0.32 },
  Kubold_Rifle_RunBwdLoop: { grip: [-0.05, -0.20, 0.12], d: 0.32 },
  // Sprint: the body leans forward and the shoulders sit lower and ahead, so the hold sits
  // close to the chest (2 cm ahead of the shoulder midpoint) to keep the 0.32 m forward
  // left-hand target within arm reach: the run grip left the left arm 8.7 cm short and the
  // 6 cm grip left it 3.0 cm short.
  Kubold_Rifle_SprintLoop: { grip: [-0.05, -0.18, 0.02], d: 0.32 },
};

// CoverShooter clips (retarget_kubold... -> retarget_cover_shooter.js) keep their retargeted
// body and legs. Re-solve the arms to the shared long-gun hold, or to the two-hand pistol
// wrap, so the weapon points along the clip forward axis.
const COVER_HOLDS = {
  Cover_Rifle_WalkForward: { hold: { grip: [-0.05, -0.10, 0.13], d: 0.16 }, pistol: false },
  Cover_Rifle_RunBackward: { hold: { grip: [-0.05, -0.10, 0.12], d: 0.16 }, pistol: false },
  // Pistol uses the extended two-hand grip (both hands on the grip, arms stretched
  // forward), so the cover walk and backward run match the other pistol clips.
  Cover_Pistol_WalkForward: { hold: { grip: [0.00, -0.03, 0.44] }, pistol: true },
  Cover_Pistol_RunBackward: { hold: { grip: [-0.03, -0.03, 0.40] }, pistol: true },
};

// Raised standing hold at tall cover: the Marine stands at the wall and aims over the rim. The
// trigger wrist sits raised above the shoulder midpoint, so the top of the weapon
// clears the 160 cm cover rim by the 12 cm rim clearance rule (TallCoverRimClearance). The
// weapon points straight ahead with no drop, so the whole weapon stays level over the rim.
const COVER_STANDING_GRIP = [-0.05, 0.34, 0.12];

// Kubold-raised standing cover clip: cloned from the Kubold rifle idle body, arms re-solved to
// the raised hold.
const KUBOLD_COVER_STANDING = { name: 'Kubold_CoverStanding', cloneFrom: 'Kubold_Rifle_Idle', grip: COVER_STANDING_GRIP, d: 0.16 };

// Pistol extended hold: both hands wrap the grip and both arms stretch forward, as in
// the design reference photo. The left wrist sits just ahead of, below and left of the
// right wrist, and the left hand is the sagittal mirror of the right grip hand so its
// palm faces the right hand and the fingers wrap around it. The right wrist target sits
// 44 to 45 cm ahead of the shoulder midpoint, near the arm reach limit, so the elbows
// stay extended and the pistol reads at shoulder height. Every pistol clip uses this hold.
const PISTOL_LEFT_OFFSET = [0.010, -0.010, 0.020];
const PISTOL_HAND_L = qnorm([REF_HAND_R[0], -REF_HAND_R[1], -REF_HAND_R[2], REF_HAND_R[3]]);
const PISTOL_COVER_STANDING_GRIP = [-0.03, 0.30, 0.32];
const PISTOL_CLIPS = [
  // Idle, walk, backward walk, run/sprint and cover all use the extended two-hand grip.
  { name: 'Pistol_Idle', source: 'Combat_Stance', grip: [0.02, -0.02, 0.44] },
  { name: 'Pistol_Walk', source: 'Walk_Fight_Forward_inplace', grip: [0.00, -0.03, 0.44] },
  { name: 'Pistol_Backpedal', source: 'Walk_Backward_with_Gun_inplace', grip: [-0.03, -0.03, 0.40] },
  { name: 'Pistol_Run', source: 'Rifle_Charge_inplace', grip: [0.02, -0.04, 0.44] },
  // Pistol low-ready cover: the pistol is too short for the raised standing hold at tall cover,
  // so it keeps this crouch hold. The grip stays 8.5 cm below the shoulder midpoint so the top
  // of the pistol stays at least 12 cm under the 160 cm cover rim on every armor tier.
  { name: 'Pistol_CoverCrouching', source: 'Crouch_Walk_Left_with_Gun_inplace', grip: [0.00, -0.08, 0.44] },
  { name: 'Pistol_CoverStanding', source: 'Combat_Stance', grip: PISTOL_COVER_STANDING_GRIP },
];

// Shotgun and Sniper reference holds. The weapon follows the line from the right hand to
// the left hand, so `dir` is the weapon direction [left, up, forward] and the left wrist
// sits d metres along it from the right wrist.
// - Shotgun idle and sprint: both hands across the chest, barrel pointing up and to the
//   left across the body.
// - Sniper idle and sprint: both hands low across the body, left hand below the right so
//   the muzzle points toward the deck.
// Each clip is cloned from its source body clip (the arms are fully re-solved), so one
// body clip can feed two family holds.
const FAMILY_HOLD_CLIPS = [
  { name: 'Shotgun_Idle', cloneFrom: 'Combat_Stance', grip: [-0.11, -0.05, 0.13], dir: [0.90, 0.28, 0.34], d: 0.20 },
  { name: 'Shotgun_Sprint', cloneFrom: 'Rifle_Charge_inplace', grip: [-0.11, -0.05, 0.13], dir: [0.90, 0.28, 0.34], d: 0.20 },
  { name: 'Sniper_Idle', cloneFrom: 'Combat_Stance', grip: [-0.12, -0.32, 0.09], dir: [0.82, -0.28, 0.50], d: 0.20 },
  { name: 'Sniper_Sprint', cloneFrom: 'Rifle_Charge_inplace', grip: [-0.12, -0.32, 0.09], dir: [0.82, -0.28, 0.50], d: 0.20 },
  // Sniper cover low-ready: the trigger grip sits far back on the long sniper body, so the
  // weapon is held closer and the muzzle drops toward the deck (drop 0.12) to stay behind
  // the cover face. Cloned from the shared crouch-walk backward body clip so that shared
  // clip keeps the level hold.
  { name: 'Sniper_CoverCrouching', cloneFrom: 'Cautious_Crouch_Walk_Backward_inplace', grip: [-0.05, -0.24, 0.07], d: 0.16, drop: 0.12 },
  // Raised standing hold at tall cover: standing Combat_Stance body, both hands on a level weapon.
  { name: 'Shotgun_CoverStanding', cloneFrom: 'Combat_Stance', grip: COVER_STANDING_GRIP, d: 0.16 },
  // The sniper is 120 cm long: the raised hold keeps it level, 2 cm higher and pulled 27 cm
  // further back than the other holds, so the long forward body stays behind the cover face
  // (never through the wall) while the top of the weapon clears the rim.
  { name: 'Sniper_CoverStanding', cloneFrom: 'Combat_Stance', grip: [-0.05, 0.36, -0.15], d: 0.16 },
];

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
function qslerp(a, b, t) {
  let d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
  let bb = b;
  if (d < 0) { d = -d; bb = b.map(v => -v); }
  if (d > 0.9995) return qnorm(a.map((v, i) => v + (bb[i] - v) * t));
  const th = Math.acos(Math.min(1, Math.max(-1, d))), s = Math.sin(th);
  const wa = Math.sin((1 - t) * th) / s, wb = Math.sin(t * th) / s;
  return qnorm(a.map((v, i) => v * wa + bb[i] * wb));
}
function qFromTo(a, b) {
  const v = [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];
  const w = 1 + a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
  return w < 1e-6 ? [1, 0, 0, 0] : qnorm([v[0], v[1], v[2], w]);
}
const sub = (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]];
const add = (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
const mul = (a, s) => [a[0] * s, a[1] * s, a[2] * s];
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
const len = a => Math.hypot(...a);
const norm = a => mul(a, 1 / (len(a) || 1));
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]];

function makeHelpers(g) {
  const nameToIndex = new Map(g.j.nodes.map((n, i) => [n.name, i]));
  const nm = name => nameToIndex.get(name);
  function world(vals, name) {
    const start = nm(name);
    if (start === undefined) return null;
    let idx = start, chain = [];
    while (idx !== undefined) { chain.unshift(idx); idx = g.parent[idx]; }
    let pos = [0, 0, 0], rot = [0, 0, 0, 1];
    for (const id of chain) {
      const n = g.j.nodes[id], ch = vals[id] || {};
      pos = add(pos, qrot(rot, ch.translation || n.translation || [0, 0, 0]));
      rot = qnorm(qmul(rot, ch.rotation || n.rotation || [0, 0, 0, 1]));
    }
    return { pos, rot };
  }
  function solveArm(vals, prefix, target, poleHint, handTargetRot) {
    const upper = world(vals, 'upperarm_' + prefix);
    const lower = world(vals, 'lowerarm_' + prefix);
    const hand = world(vals, 'hand_' + prefix);
    const clav = world(vals, 'clavicle_' + prefix);
    const S = upper.pos, E = lower.pos, H = hand.pos;
    const L1 = len(sub(E, S)), L2 = len(sub(H, E));
    const toT = sub(target, S);
    const wanted = len(toT);
    const d = Math.min(Math.max(wanted, Math.abs(L1 - L2) + 0.001), L1 + L2 - 0.001);
    const dir = norm(toT);
    let pole = sub(poleHint, mul(dir, dot(poleHint, dir)));
    if (len(pole) < 1e-4) pole = [1, 0, 0];
    pole = norm(pole);
    const cosA = Math.min(1, Math.max(-1, (L1 * L1 + d * d - L2 * L2) / (2 * L1 * d)));
    const sinA = Math.sqrt(Math.max(0, 1 - cosA * cosA));
    const newElbow = add(S, add(mul(dir, cosA * L1), mul(pole, sinA * L1)));
    const newWrist = add(S, mul(dir, d));
    const upperRot = qnorm(qmul(qFromTo(norm(sub(E, S)), norm(sub(newElbow, S))), upper.rot));
    vals[nm('upperarm_' + prefix)] = { ...(vals[nm('upperarm_' + prefix)] || {}), rotation: qnorm(qmul(qconj(clav.rot), upperRot)) };
    const lowerDelta = qFromTo(norm(sub(H, E)), norm(sub(newWrist, newElbow)));
    const lowerRot = qnorm(qmul(lowerDelta, lower.rot));
    vals[nm('lowerarm_' + prefix)] = { ...(vals[nm('lowerarm_' + prefix)] || {}), rotation: qnorm(qmul(qconj(upperRot), lowerRot)) };
    const handRot = typeof handTargetRot === 'function'
      ? handTargetRot(newWrist, newElbow)
      : (handTargetRot || qnorm(qmul(lowerDelta, hand.rot)));
    vals[nm('hand_' + prefix)] = { ...(vals[nm('hand_' + prefix)] || {}), rotation: qnorm(qmul(qconj(lowerRot), handRot)) };
    return { wrist: newWrist, shortfall: wanted - d };
  }
  return { nm, world, solveArm };
}

// Support hand on the barrel: the palm faces up under the fore-end and the fingers point
// forward along the barrel. The fingers turn toward the forearm by the amount that keeps
// the wrist bend at SUPPORT_MAX_WRIST_BEND_DEG or less, so the hand never kinks sideways
// against the forearm whatever pose the arm solver finds.
function makeSupportHand(helpers, barrelDir) {
  const ideal = norm(barrelDir || [0, 0.10, 1]);
  const rest = helpers.world({}, 'hand_l');
  const fingerWorld = norm(sub(helpers.world({}, 'middle_01_l').pos, rest.pos));
  const knuckle = sub(helpers.world({}, 'index_01_l').pos, helpers.world({}, 'pinky_01_l').pos);
  const palmWorld = norm(cross(fingerWorld, knuckle));
  const fingerLocal = qrot(qconj(rest.rot), fingerWorld);
  const palmLocal = norm(qrot(qconj(rest.rot), palmWorld));
  const thirdLocal = cross(fingerLocal, palmLocal);
  const maxBend = SUPPORT_MAX_WRIST_BEND_DEG * Math.PI / 180;
  return (newWrist, newElbow) => {
    const fore = norm(sub(newWrist, newElbow));
    let f = ideal;
    const bend = Math.acos(Math.max(-1, Math.min(1, dot(ideal, fore))));
    if (bend > maxBend) {
      const side = norm(sub(fore, mul(ideal, dot(ideal, fore))));
      f = norm(add(mul(ideal, Math.cos(bend - maxBend)), mul(side, Math.sin(bend - maxBend))));
    }
    const n = norm(sub([0, 1, 0], mul(f, dot([0, 1, 0], f))));
    const thirdWorld = cross(f, n);
    // Rotation R = world * local^T, columns of local are (finger, palm, third).
    const w = [f, n, thirdWorld], l = [fingerLocal, palmLocal, thirdLocal];
    const m = [[0, 0, 0], [0, 0, 0], [0, 0, 0]];
    for (let i = 0; i < 3; i++) for (let j = 0; j < 3; j++) for (let k = 0; k < 3; k++) m[i][j] += w[k][i] * l[k][j];
    const tr = m[0][0] + m[1][1] + m[2][2];
    let x, y, z, qw;
    if (tr > 0) { const s = Math.sqrt(tr + 1) * 2; qw = 0.25 * s; x = (m[2][1] - m[1][2]) / s; y = (m[0][2] - m[2][0]) / s; z = (m[1][0] - m[0][1]) / s; }
    else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) { const s = Math.sqrt(1 + m[0][0] - m[1][1] - m[2][2]) * 2; qw = (m[2][1] - m[1][2]) / s; x = 0.25 * s; y = (m[0][1] + m[1][0]) / s; z = (m[0][2] + m[2][0]) / s; }
    else if (m[1][1] > m[2][2]) { const s = Math.sqrt(1 + m[1][1] - m[0][0] - m[2][2]) * 2; qw = (m[0][2] - m[2][0]) / s; x = (m[0][1] + m[1][0]) / s; y = 0.25 * s; z = (m[1][2] + m[2][1]) / s; }
    else { const s = Math.sqrt(1 + m[2][2] - m[0][0] - m[1][1]) * 2; qw = (m[1][0] - m[0][1]) / s; x = (m[0][2] + m[2][0]) / s; y = (m[1][2] + m[2][1]) / s; z = 0.25 * s; }
    return qnorm([x, y, z, qw]);
  };
}

function sampleChannel(c, t) {
  const inp = c.input, out = c.output;
  if (inp.length === 1 || t <= inp[0]) return out[0];
  if (t >= inp[inp.length - 1]) return out[out.length - 1];
  let lo = 0, hi = inp.length - 1;
  while (hi - lo > 1) {
    const mid = (lo + hi) >> 1;
    if (inp[mid] <= t) lo = mid; else hi = mid;
  }
  const a = out[lo], b = out[hi];
  const alpha = (t - inp[lo]) / Math.max(1e-6, inp[hi] - inp[lo]);
  if (c.path === 'rotation') {
    return Array.isArray(a) ? qslerp(a, b, alpha) : a;
  }
  if (!Array.isArray(a)) return a + (b - a) * alpha;
  return a.map((v, i) => v + (b[i] - v) * alpha);
}

// Vault clip: the Meshy arms leave the fists about 5 cm off the weapon line with the palms
// up, so the closed fingers curl around air above the rifle. Re-solve both arms to the
// two-hand rifle hold across the chest (the weapon grip sits at hand_r and the barrel
// points along the right wrist to the left wrist), the same hold rule as the Shotgun
// across-the-chest hold. The clip's own body, legs, head and pelvis motion stay; the
// pelvis is not locked because the clip carries the vault turn.
const VAULT_HOLD = { grip: [-0.11, -0.06, 0.14], dir: [0.90, -0.22, 0.25], d: 0.20 };

function collectChannels(g, anim) {
  return anim.channels.map(ch => {
    const sampler = anim.samplers[ch.sampler];
    return {
      node: ch.target.node,
      nodeName: g.j.nodes[ch.target.node].name,
      path: ch.target.path,
      outputIndex: sampler.output,
      input: readAcc(g, sampler.input),
      output: readAcc(g, sampler.output),
    };
  });
}

function findArmChannels(channels, anim) {
  const armChannels = {};
  for (const bone of ['upperarm_l', 'lowerarm_l', 'hand_l', 'upperarm_r', 'lowerarm_r', 'hand_r']) {
    const c = channels.find(ch => ch.nodeName === bone && ch.path === 'rotation');
    if (!c) { console.log('  missing rotation channel for', bone, 'in', anim.name); return null; }
    armChannels[bone] = c;
  }
  const times = armChannels.hand_r.input;
  for (const bone of Object.keys(armChannels)) {
    if (armChannels[bone].input.length !== times.length) {
      console.log('  key count mismatch', bone, armChannels[bone].input.length, 'vs', times.length, 'in', anim.name);
      return null;
    }
  }
  return { armChannels, times };
}

// Unreal plays these clips with the pelvis root locked to the reference pose, which removes
// the clip's root yaw. Build the same lock for the pose sampler; the retargeted Kubold clips
// already face forward and keep their own pelvis sway, so they pass lockPelvis=false.
function makePelvisLock(g, helpers, lockPelvis) {
  if (lockPelvis === false) return null;
  const index = helpers.nm('pelvis');
  if (index === undefined) return null;
  return { index, rotation: g.j.nodes[index].rotation || [0, 0, 0, 1] };
}

function samplePose(channels, t, pelvisLock) {
  const vals = {};
  for (const c of channels) {
    (vals[c.node] ||= {})[c.path] = sampleChannel(c, t);
  }
  if (pelvisLock) {
    (vals[pelvisLock.index] ||= {}).rotation = pelvisLock.rotation;
  }
  return vals;
}

function forEachSampledFrame(channels, times, pelvisLock, callback) {
  for (let f = 0; f < times.length; f++) {
    callback(samplePose(channels, times[f], pelvisLock), f);
  }
}

// Measure the wrist line (right wrist to left wrist) in the posed skeleton. The shared hold
// is level when the left wrist sits straight ahead of the right wrist: small upward tilt and
// a forward dot near 1.0. A zero-length wrist line reports the worst tilt and no forward dot.
function measureLevelHold(helpers, vals) {
  const sep = sub(helpers.world(vals, 'hand_l').pos, helpers.world(vals, 'hand_r').pos);
  const sepLength = len(sep);
  if (sepLength <= 1e-6) return { tiltDeg: 90, leftForwardDot: 0 };
  const lineDir = mul(sep, 1 / sepLength);
  return {
    tiltDeg: Math.abs(Math.asin(Math.max(-1, Math.min(1, lineDir[1])))) * 180 / Math.PI,
    leftForwardDot: lineDir[2],
  };
}

function createLevelHoldMeasure(helpers) {
  let maxBarrelTiltDeg = 0, minLeftForwardDot = 1;
  return {
    add(vals) {
      const m = measureLevelHold(helpers, vals);
      maxBarrelTiltDeg = Math.max(maxBarrelTiltDeg, m.tiltDeg);
      minLeftForwardDot = Math.min(minLeftForwardDot, m.leftForwardDot);
    },
    result() {
      return {
        maxBarrelTiltDeg,
        minLeftForwardDot,
        levelOk: maxBarrelTiltDeg <= LEVEL_HOLD_MAX_TILT_DEG
          && minLeftForwardDot >= LEVEL_HOLD_MIN_FORWARD_DOT,
      };
    },
  };
}

function processAnimation(g, helpers, anim, hold, pistol, lockPelvis, requireLevelHold) {
  hold = hold || HOLDS[anim.name] || DEFAULT_HOLD;
  const barrelDir = norm(hold.dir || [0, 0, 1]);
  const pistolWrap = !!pistol;
  const leftOffset = pistolWrap ? PISTOL_LEFT_OFFSET
    : add(mul(barrelDir, hold.d === undefined ? 0.16 : hold.d), [0, -(hold.drop || 0), 0]);
  const channels = collectChannels(g, anim);
  const arms = findArmChannels(channels, anim);
  if (!arms) return false;
  const { armChannels, times } = arms;
  const pelvisLock = makePelvisLock(g, helpers, lockPelvis);
  const supportHand = makeSupportHand(helpers, barrelDir);
  const levelMeasure = requireLevelHold ? createLevelHoldMeasure(helpers) : null;
  let maxShortfallR = 0, maxShortfallL = 0, maxSepError = 0;
  let maxBendR = 0, maxBendL = 0;
  // The extended pistol hold follows the chest yaw so a torso twist does not fold one
  // arm or over-stretch the other. Pitch and roll stay out, so the arms keep aiming level
  // forward at shoulder height. The rest chest orientation gives the zero turn.
  const restChestRot = pistolWrap ? helpers.world({}, 'spine_03').rot : null;
  const armBend = (vals, side) => {
    const S = helpers.world(vals, 'upperarm_' + side).pos;
    const E = helpers.world(vals, 'lowerarm_' + side).pos;
    const H = helpers.world(vals, 'hand_' + side).pos;
    const a = norm(sub(S, E)), b = norm(sub(H, E));
    return 180 - Math.acos(Math.max(-1, Math.min(1, dot(a, b)))) * 180 / Math.PI;
  };
  forEachSampledFrame(channels, times, pelvisLock, (vals, f) => {
    const shoulderMid = mul(add(helpers.world(vals, 'upperarm_l').pos, helpers.world(vals, 'upperarm_r').pos), 0.5);
    let chestTurn = [0, 0, 0, 1];
    if (pistolWrap) {
      const delta = qmul(helpers.world(vals, 'spine_03').rot, qconj(restChestRot));
      const turnedForward = qrot(delta, [0, 0, 1]);
      chestTurn = qAxisAngle([0, 1, 0], Math.atan2(turnedForward[0], turnedForward[2]));
    }
    const targetR = add(shoulderMid, qrot(chestTurn, hold.grip));
    const solvedR = helpers.solveArm(vals, 'r', targetR, [-0.45, -1.0, 0.15], REF_HAND_R);
    const targetL = add(solvedR.wrist, leftOffset);
    const solvedL = helpers.solveArm(vals, 'l', targetL, [0.45, -1.0, 0.15],
      pistolWrap ? PISTOL_HAND_L : supportHand);
    if (pistolWrap) {
      maxBendR = Math.max(maxBendR, armBend(vals, 'r'));
      maxBendL = Math.max(maxBendL, armBend(vals, 'l'));
    }
    maxShortfallR = Math.max(maxShortfallR, solvedR.shortfall);
    maxShortfallL = Math.max(maxShortfallL, solvedL.shortfall);
    const sep = sub(solvedL.wrist, solvedR.wrist);
    maxSepError = Math.max(maxSepError, Math.abs(sep[0] - leftOffset[0]) + Math.abs(sep[1] - leftOffset[1])
      + Math.abs(sep[2] - leftOffset[2]));
    if (levelMeasure) levelMeasure.add(vals);
    for (const bone of Object.keys(armChannels)) {
      const local = vals[helpers.nm(bone)].rotation;
      writeAcc(g, armChannels[bone].outputIndex, f, local);
    }
  });
  const level = levelMeasure ? levelMeasure.result() : { maxBarrelTiltDeg: 0, minLeftForwardDot: 1, levelOk: true };
  const levelNote = levelMeasure
    ? ' tilt=' + level.maxBarrelTiltDeg.toFixed(2) + 'deg fwdDot=' + level.minLeftForwardDot.toFixed(3) + ' level=' + (level.levelOk ? 'PASS' : 'FAIL')
    : '';
  console.log('  ' + anim.name.padEnd(40), 'frames=' + times.length,
    'shortR=' + maxShortfallR.toFixed(3), 'shortL=' + maxShortfallL.toFixed(3),
    'sepErr=' + maxSepError.toFixed(3) + levelNote +
    (pistolWrap ? ' bendRmax=' + maxBendR.toFixed(0) + ' bendLmax=' + maxBendL.toFixed(0) : ''));
  return level.levelOk;
}

// Read-only guard on an existing shared GLB: sample the stored arm rotations at every frame
// (with the pelvis locked to its reference pose, as Unreal plays these clips) and measure
// the line from the right wrist to the left wrist. A later build step can change the arm
// line after the arm solve, so this check runs on the final shared GLB.
function checkAnimationLevel(g, helpers, anim) {
  const channels = collectChannels(g, anim);
  const arms = findArmChannels(channels, anim);
  if (!arms) return false;
  const { times } = arms;
  const pelvisLock = makePelvisLock(g, helpers);
  const levelMeasure = createLevelHoldMeasure(helpers);
  forEachSampledFrame(channels, times, pelvisLock, vals => levelMeasure.add(vals));
  const level = levelMeasure.result();
  console.log('  ' + anim.name.padEnd(40), 'frames=' + times.length,
    'tilt=' + level.maxBarrelTiltDeg.toFixed(2) + 'deg fwdDot=' + level.minLeftForwardDot.toFixed(3) +
    ' level=' + (level.levelOk ? 'PASS' : 'FAIL'));
  return level.levelOk;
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

// Deep-copies one clip so another family hold can reuse the same body motion with its own
// arm solve. Only the six arm rotation outputs get new accessors and buffer space; every
// other channel stays shared with the source clip.
function cloneAnimation(g, sourceName) {
  const j = g.j;
  const src = (j.animations || []).find(a => a.name === sourceName);
  if (!src) {
    console.error('missing clip to clone:', sourceName);
    process.exit(1);
  }
  const pad = (4 - (g.bin.length % 4)) % 4;
  if (pad) g.bin = Buffer.concat([g.bin, Buffer.alloc(pad, 0)]);
  const cloned = JSON.parse(JSON.stringify(src));
  const armNames = new Set(['upperarm_l', 'lowerarm_l', 'hand_l', 'upperarm_r', 'lowerarm_r', 'hand_r']);
  for (const ch of cloned.channels) {
    if (ch.target.path !== 'rotation' || !armNames.has(j.nodes[ch.target.node].name)) continue;
    const sampler = cloned.samplers[ch.sampler];
    const outAcc = j.accessors[sampler.output];
    const view = j.bufferViews[outAcc.bufferView];
    const offset = view.byteOffset || 0;
    const bytes = Buffer.from(g.bin.slice(offset, offset + view.byteLength));
    j.bufferViews.push({ buffer: 0, byteOffset: g.bin.length, byteLength: view.byteLength });
    g.bin = Buffer.concat([g.bin, bytes]);
    const copy = { ...outAcc, bufferView: j.bufferViews.length - 1 };
    delete copy.byteOffset;
    j.accessors.push(copy);
    sampler.output = j.accessors.length - 1;
  }
  j.buffers[0].byteLength = g.bin.length;
  j.animations.push(cloned);
  return cloned;
}

const inPath = process.argv[2], outPath = process.argv[3], third = process.argv[4];
if (!inPath || !outPath) {
  console.error('usage: bun edit_weapon_holds.js <input.glb> <output.glb> [pistol_output.glb | --kubold | --cover] | <shared.glb> --check');
  process.exit(1);
}
if (outPath === '--check') {
  const g = loadGlb(inPath);
  const helpers = makeHelpers(g);
  const anims = g.j.animations || [];
  if (!anims.length) {
    console.error('no animation clips found in', inPath);
    process.exit(1);
  }
  console.log('checking shared level hold', inPath, 'animations', anims.length);
  let failed = false;
  for (const anim of anims) {
    if (!checkAnimationLevel(g, helpers, anim)) failed = true;
  }
  if (failed) {
    console.error('shared clip level hold check failed on ' + inPath);
    process.exit(1);
  }
  console.log('shared clip level hold check PASS on ' + anims.length + ' clips');
  process.exit(0);
}
const g = loadGlb(inPath);
if (third === '--vault') {
  // Vault clip: re-solve both arms to the vault rifle hold and keep the body motion.
  const helpers = makeHelpers(g);
  let edited = 0;
  for (const anim of g.j.animations || []) {
    if (!anim.channels.some(ch => ch.target.path === 'rotation'
      && g.j.nodes[ch.target.node].name === 'hand_r')) {
      console.error('clip has no hand_r rotation channel:', anim.name, 'in', inPath);
      process.exit(1);
    }
    processAnimation(g, helpers, anim, VAULT_HOLD, false, false);
    edited++;
  }
  if (!edited) {
    console.error('no animation clips found in', inPath);
    process.exit(1);
  }
  saveGlb(g, outPath);
  process.exit(0);
}
if (third === '--cover') {
  // CoverShooter GLB: re-solve the arms of the used clips and keep their retargeted body.
  const helpers = makeHelpers(g);
  let edited = 0;
  for (const anim of g.j.animations || []) {
    const cfg = COVER_HOLDS[anim.name];
    if (!cfg) continue;
    processAnimation(g, helpers, anim, cfg.hold, cfg.pistol, false);
    edited++;
  }
  if (edited !== Object.keys(COVER_HOLDS).length) {
    console.error('missing CoverShooter hold clips in', inPath, 'edited', edited);
    process.exit(1);
  }
  saveGlb(g, outPath);
  process.exit(0);
}
if (third === '--kubold') {
  // Kubold rifle GLB: edit only the idle, walk and run clips and keep every other clip.
  const helpers = makeHelpers(g);
  let edited = 0;
  for (const anim of g.j.animations || []) {
    const hold = KUBOLD_HOLDS[anim.name];
    if (!hold) continue;
    processAnimation(g, helpers, anim, hold, false, false);
    edited++;
  }
  // Raised standing cover hold: clone the Kubold rifle idle body and re-solve the arms.
  const coverStanding = cloneAnimation(g, KUBOLD_COVER_STANDING.cloneFrom);
  coverStanding.name = KUBOLD_COVER_STANDING.name;
  processAnimation(g, helpers, coverStanding, KUBOLD_COVER_STANDING, false, false);
  edited++;
  if (!edited) {
    console.error('no Kubold rifle hold clips found in', inPath);
    process.exit(1);
  }
  saveGlb(g, outPath);
  process.exit(0);
}
const helpers = makeHelpers(g);
console.log('editing', inPath, 'animations', (g.j.animations || []).length);
for (const anim of g.j.animations || []) {
  if (!processAnimation(g, helpers, anim, null, false, true, true)) {
    console.error('shared clip check failed on ' + anim.name + '; output not written');
    process.exit(1);
  }
}
saveGlb(g, outPath);

const pistolOutPath = third;
if (pistolOutPath) {
  const pg = loadGlb(inPath);
  const ph = makeHelpers(pg);
  console.log('building pistol and reference hold clips ->', pistolOutPath);
  const clips = [];
  for (const c of FAMILY_HOLD_CLIPS) {
    const src = cloneAnimation(pg, c.cloneFrom);
    src.name = c.name;
    processAnimation(pg, ph, src, c, false);
    clips.push(src);
  }
  for (const c of PISTOL_CLIPS) {
    // Clone so two pistol clips (idle and cover standing) can share one body source.
    const src = cloneAnimation(pg, c.source);
    src.name = c.name;
    processAnimation(pg, ph, src, c, true);
    clips.push(src);
  }
  pg.j.animations = clips;
  saveGlb(pg, pistolOutPath);
}
