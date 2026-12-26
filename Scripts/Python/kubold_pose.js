'use strict';
// Kubold FBX pose sampling on the Kubold bind skeleton (row-vector matrices, cm, Y-up, +Z forward).
const K = require('./kubold_fbx.js');
const { FBX_TICKS, I4, mul, trans, scaleM, eulerRow, invertRigid, matToQuat } = K;

function curveSamples(obj) {
  const kt = obj.children.find((x) => x.name === 'KeyTime').props[0].values();
  const kv = obj.children.find((x) => x.name === 'KeyValueFloat').props[0].values();
  return { t: kt, v: kv };
}

function sampleTake(fbx, takeName) {
  const items = K.animationCurveNodeTargets(fbx, takeName);
  const perModel = new Map();
  let tMin = Infinity, tMax = -Infinity;
  const layers = new Set();
  for (const it of items) {
    const prop = it.nodeName === 'Lcl Translation' ? 'T' : it.nodeName === 'Lcl Rotation' ? 'R' : it.nodeName === 'Lcl Scaling' ? 'S' : null;
    if (!prop) continue;
    const chans = {};
    for (const [k, obj] of Object.entries(it.curves)) {
      const axis = String(k).split('|').pop();
      if (axis.length !== 1 || 'XYZ'.indexOf(axis) < 0) continue;
      const s = curveSamples(obj);
      chans['XYZ'.indexOf(axis)] = { t: s.t, v: s.v };
      tMin = Math.min(tMin, s.t[0] / FBX_TICKS); tMax = Math.max(tMax, s.t[s.t.length - 1] / FBX_TICKS);
    }
    if (!Object.keys(chans).length) continue;
    layers.add(it.layerName);
    if (!perModel.has(it.modelId)) perModel.set(it.modelId, {});
    if (!perModel.get(it.modelId)[prop]) perModel.get(it.modelId)[prop] = { channels: chans };
  }
  const interp = (ch, t) => {
    const n = ch.t.length;
    if (t <= ch.t[0] / FBX_TICKS) return ch.v[0];
    if (t >= ch.t[n - 1] / FBX_TICKS) return ch.v[n - 1];
    let lo = 0, hi = n - 1;
    while (hi - lo > 1) { const mid = (lo + hi) >> 1; if (ch.t[mid] / FBX_TICKS <= t) lo = mid; else hi = mid; }
    const t0 = ch.t[lo] / FBX_TICKS, t1 = ch.t[hi] / FBX_TICKS;
    const f = t1 > t0 ? (t - t0) / (t1 - t0) : 0;
    return ch.v[lo] + (ch.v[hi] - ch.v[lo]) * f;
  };
  const sample = (t) => {
    const out = new Map();
    for (const [modelId, props] of perModel) {
      const ov = {};
      for (const [prop, entry] of Object.entries(props)) {
        const v = [0, 0, 0];
        for (const [idx, ch] of Object.entries(entry.channels)) v[Number(idx)] = interp(ch, t);
        ov[prop] = v;
      }
      out.set(modelId, ov);
    }
    return out;
  };
  return { sample, tMin, tMax, items, layers: [...layers], animatedModels: perModel.size };
}

function composeFbx(model, T, Reuler, S, mode) {
  // Row-vector convention (v' = v * M), same product order as Babylon.js computeFBXLocalMatrix:
  // SpInv * S * Sp * Soff * RpInv * RpostInv * R * Rpre * Rp * Roff * T
  const p = model.props;
  const roff = p['RotationOffset'] || [0, 0, 0];
  const rp = p['RotationPivot'] || [0, 0, 0];
  const pre = p['PreRotation'] || [0, 0, 0];
  const post = p['PostRotation'] || [0, 0, 0];
  const soff = p['ScalingOffset'] || [0, 0, 0];
  const sp = p['ScalingPivot'] || [0, 0, 0];
  const order = p['RotationOrder'];
  const R = eulerRow(Reuler, order);
  const Rpre = eulerRow(pre, 0); // PreRotation / PostRotation always XYZ
  const RpostInv = invertRigid(eulerRow(post, 0));
  let m = trans(-sp[0], -sp[1], -sp[2]);
  m = mul(m, scaleM(S[0], S[1], S[2]));
  m = mul(m, trans(sp[0], sp[1], sp[2]));
  m = mul(m, trans(soff[0], soff[1], soff[2]));
  m = mul(m, trans(-rp[0], -rp[1], -rp[2]));
  m = mul(m, RpostInv);
  m = mul(m, R);
  m = mul(m, Rpre);
  m = mul(m, trans(rp[0], rp[1], rp[2]));
  m = mul(m, trans(roff[0], roff[1], roff[2]));
  m = mul(m, trans(T[0], T[1], T[2]));
  return m;
}

// Bind pose matrices in the FBX Pose are world (global) matrices.
function bindGlobals(fbx) {
  const pose = fbx.objs.find((o) => o.name === 'Pose' && o.props[2] === 'BindPose') || fbx.objs.find((o) => o.name === 'Pose');
  const out = new Map();
  for (const pnode of pose.children.filter((c) => c.name === 'PoseNode')) {
    const nodeId = pnode.children.find((c) => c.name === 'Node');
    const mat = pnode.children.find((c) => c.name === 'Matrix');
    const id = Number(nodeId.props[0]);
    const vals = Array.from(mat.props[0].values());
    out.set(id, [vals[0], vals[1], vals[2], 0, vals[4], vals[5], vals[6], 0, vals[8], vals[9], vals[10], 0, vals[12], vals[13], vals[14], 1]);
  }
  return out;
}
function localsFromGlobals(fbx, G) {
  const out = new Map();
  for (const id of fbx.models.keys()) {
    const g = G.get(id) || I4();
    const par = fbx.parent.get(id);
    if (par !== undefined) {
      const pg = G.get(par);
      out.set(id, pg ? mul(g, invertRigid(pg)) : g);
    } else out.set(id, g);
  }
  return out;
}
function bindLocals(fbx) {
  K.indexObjects(fbx);
  const hasPose = fbx.objs.some((o) => o.name === "Pose");
  if (!hasPose) return { G: new Map(), L: new Map() };
  const G = bindGlobals(fbx);
  return { G, L: localsFromGlobals(fbx, G) };
}
// Some Kubold files have no BindPose: use the bind skeleton of another file of the same character, matched by bone name.
function bindLocalsFrom(fbx, bindFbx) {
  K.indexObjects(fbx); K.indexObjects(bindFbx);
  const bg = bindGlobals(bindFbx);
  const byName = new Map();
  for (const [id, m] of bindFbx.models) { const g = bg.get(id); if (g) byName.set(m.name, g); }
  const G = new Map();
  for (const [id, m] of fbx.models) { const g = byName.get(m.name); if (g) G.set(id, g); }
  return { G, L: localsFromGlobals(fbx, G), missing: [...fbx.models.values()].filter((m) => !G.has(fbx.models.get(m.id) ? 0 : 0) && !byName.has(m.name)).map((m) => m.name) };
}
function poseGlobals(fbx, L, ovMap) {
  const out = new Map();
  const get = (id) => {
    if (out.has(id)) return out.get(id);
    const ov = ovMap && ovMap.get(id);
    const b = L.get(id) || I4();
    let local;
    if (ov) {
      const br = matToQuat(b);
      local = composeFbx(fbx.models.get(id), ov.T || [b[12], b[13], b[14]], ov.R || [0, 0, 0], ov.S || [1, 1, 1]);
    } else local = b;
    const par = fbx.parent.get(id);
    const g = par !== undefined ? mul(local, get(par)) : local;
    out.set(id, g);
    return g;
  };
  for (const id of fbx.models.keys()) get(id);
  return out;
}

module.exports = { sampleTake, composeFbx, bindGlobals, bindLocals, bindLocalsFrom, localsFromGlobals, poseGlobals, curveSamples };

if (require.main === module) {
  const [file, takeName, ...fracs] = process.argv.slice(2);
  const fbx = K.parseFbx(file);
  const idOf = (name) => { for (const [id, m] of fbx.models) if (m.name === name) return id; return -1; };
  const show = (g, label) => {
    const P = (n) => { const id = idOf(n); if (id < 0) return n + '=?'; const m = g.get(id); return n + '=(' + m[12].toFixed(1) + ',' + m[13].toFixed(1) + ',' + m[14].toFixed(1) + ')'; };
    console.log(label, ['Root', 'Hips', 'Spine', 'Spine1', 'Neck', 'Head', 'LeftShoulder', 'LeftArm', 'LeftForeArm', 'LeftHand', 'RightHand', 'LeftUpLeg', 'LeftLeg', 'LeftFoot', 'LeftToeBase', 'RightFoot', 'RightToeBase'].map(P).join(' '));
  };
  const bl = bindLocals(fbx);
  show(bl.G, 'bind :');
  const sampler = sampleTake(fbx, takeName);
  console.log('take', takeName, 'range', sampler.tMin.toFixed(4), sampler.tMax.toFixed(4), 'animatedModels', sampler.animatedModels, 'layers', sampler.layers.join(','));
  for (const f of fracs.length ? fracs : [0, 0.5, 0.999]) {
    const t = sampler.tMin + (sampler.tMax - sampler.tMin) * Number(f);
    show(poseGlobals(fbx, bl.L, sampler.sample(t)), 'f=' + f + ' t=' + t.toFixed(3) + ':');
  }
}
