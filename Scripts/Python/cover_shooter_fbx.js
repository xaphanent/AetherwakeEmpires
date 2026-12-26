'use strict';
// CoverShooter Unity FBX sampling. The files have no BindPose: their static local
// transforms are the rest pose. Bones use the "Ed:Solving:" prefix.
const K = require('./kubold_fbx.js');
const P = require('./kubold_pose.js');

const PREFIX = 'Ed:Solving:';
const BONES = [
  'Root', 'Hips', 'Spine', 'Spine1', 'Spine2', 'Neck', 'Head',
  'LeftShoulder', 'LeftArm', 'LeftForeArm', 'LeftHand',
  'RightShoulder', 'RightArm', 'RightForeArm', 'RightHand',
  'LeftUpLeg', 'LeftLeg', 'LeftFoot', 'LeftToeBase',
  'RightUpLeg', 'RightLeg', 'RightFoot', 'RightToeBase',
];

function restLocals(fbx) {
  const out = new Map();
  for (const [id, model] of fbx.models) {
    const p = model.props;
    out.set(id, P.composeFbx(
      model,
      p['Lcl Translation'] || [0, 0, 0],
      p['Lcl Rotation'] || [0, 0, 0],
      p['Lcl Scaling'] || [1, 1, 1]));
  }
  return out;
}

function loadClip(path) {
  const fbx = K.parseFbx(path);
  K.indexObjects(fbx);
  const stack = fbx.objs.find((o) => o.name === 'AnimationStack');
  if (!stack) throw new Error('no AnimationStack in ' + path);
  const take = fbx.clean(stack.props[1]);
  const sampler = P.sampleTake(fbx, take);
  const L = restLocals(fbx);
  const ids = new Map();
  for (const [id, model] of fbx.models) {
    const name = model.name.startsWith(PREFIX) ? model.name.slice(PREFIX.length) : model.name;
    if (!ids.has(name)) ids.set(name, id);
  }
  const pose = (t) => P.poseGlobals(fbx, L, sampler.sample(t));
  const rest = new Map();
  for (const name of BONES) {
    const id = ids.get(name);
    rest.set(name, id === undefined ? [0, 0, 0] : [L.get(id)[12], L.get(id)[13], L.get(id)[14]]);
  }
  return { fbx, take, sampler, L, ids, pose, rest, tMin: sampler.tMin, tMax: sampler.tMax };
}

function pos(globals, clip, name) {
  const id = clip.ids.get(name);
  if (id === undefined) return null;
  const m = globals.get(id);
  return [m[12], m[13], m[14]];
}

// Tpose.fbx.meta holds the shared bind pose of all CoverShooter files (the FBX files
// store their exported frame in the static locals, and Tpose.fbx has no full BindPose).
function loadBindMeta(metaPath) {
  const fs = require('fs');
  const lines = fs.readFileSync(metaPath, 'utf8').split(/\r?\n/);
  const start = lines.findIndex((l) => /^    skeleton:/.test(l));
  if (start < 0) throw new Error('no skeleton in ' + metaPath);
  const entries = [];
  let cur = null;
  for (let i = start + 1; i < lines.length; i++) {
    const l = lines[i];
    if (/^    \S/.test(l) && !/^    - /.test(l)) break;
    let m;
    if ((m = l.match(/^    - name: (.*)$/))) {
      if (cur) entries.push(cur);
      cur = { name: m[1] };
    } else if (cur) {
      if ((m = l.match(/^      parentName:(.*)$/))) cur.parent = m[1].trim();
      if ((m = l.match(/^      position: \{x: ([^,]+), y: ([^,]+), z: ([^}]+)\}/))) cur.pos = [+m[1], +m[2], +m[3]];
      if ((m = l.match(/^      rotation: \{x: ([^,]+), y: ([^,]+), z: ([^,]+), w: ([^}]+)\}/))) cur.rot = [+m[1], +m[2], +m[3], +m[4]];
      if ((m = l.match(/^      scale: \{x: ([^,]+), y: ([^,]+), z: ([^}]+)\}/))) cur.scale = [+m[1], +m[2], +m[3]];
    }
  }
  if (cur) entries.push(cur);
  const byName = new Map(entries.map((e) => [e.name, e]));
  const cache = new Map();
  const glob = (name) => {
    if (cache.has(name)) return cache.get(name);
    const e = byName.get(name);
    if (!e) return null;
    const local = K.mul(K.mul(K.scaleM(...(e.scale || [1, 1, 1])), K.quatToRowMat(e.rot || [0, 0, 0, 1])),
      K.trans((e.pos || [0, 0, 0])[0] * 100, (e.pos || [0, 0, 0])[1] * 100, (e.pos || [0, 0, 0])[2] * 100));
    const pg = e.parent ? glob(e.parent) : null;
    const g = pg ? K.mul(local, pg) : local;
    cache.set(name, g);
    return g;
  };
  const q = new Map(), p = new Map();
  for (const e of entries) {
    if (!e.name.startsWith(PREFIX)) continue;
    const g = glob(e.name);
    q.set(e.name.slice(PREFIX.length), K.matToQuat(g));
    p.set(e.name.slice(PREFIX.length), [g[12], g[13], g[14]]);
  }
  return { quats: q, positions: p };
}

module.exports = { PREFIX, BONES, loadClip, loadBindMeta, pos, restLocals };
