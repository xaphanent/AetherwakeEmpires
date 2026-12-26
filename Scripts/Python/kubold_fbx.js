// Kubold FBX -> Marine skeleton retarget helper library (Node 22).
'use strict';
const fs = require('fs');
const zlib = require('zlib');

// ---------- small matrix / quaternion helpers (row-vector 4x4: v' = v * M) ----------
const I4 = () => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
function mul(a, b) {
  const r = new Array(16).fill(0);
  for (let i = 0; i < 4; i++) for (let k = 0; k < 4; k++) {
    const aik = a[i * 4 + k];
    if (aik === 0) continue;
    for (let c = 0; c < 4; c++) r[i * 4 + c] += aik * b[k * 4 + c];
  }
  return r;
}
function trans(x, y, z) { const m = I4(); m[12] = x; m[13] = y; m[14] = z; return m; }
function scaleM(x, y, z) { const m = I4(); m[0] = x; m[5] = y; m[10] = z; return m; }
// row-vector rotation about axis (angles in radians), right-handed positive angle
function rotX(a) { const c = Math.cos(a), s = Math.sin(a); return [1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 0, 0, 1]; }
function rotY(a) { const c = Math.cos(a), s = Math.sin(a); return [c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1]; }
function rotZ(a) { const c = Math.cos(a), s = Math.sin(a); return [c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]; }
const D2R = Math.PI / 180;
// FBX euler order: default XYZ applies X first (row: Rx * Ry * Rz)
function eulerRow(e, order) {
  const x = e[0] * D2R, y = e[1] * D2R, z = e[2] * D2R;
  const rx = rotX(x), ry = rotY(y), rz = rotZ(z);
  switch (String(order || 0)) {
    case '6': // eSphericXYZ
    case '0': case 'XYZ': return mul(mul(rx, ry), rz);
    case '1': case 'XZY': return mul(mul(rx, rz), ry);
    case '2': case 'YZX': return mul(mul(ry, rz), rx);
    case '3': case 'YXZ': return mul(mul(ry, rx), rz);
    case '4': case 'ZXY': return mul(mul(rz, rx), ry);
    case '5': case 'ZYX': return mul(mul(rz, ry), rx);
    default: return mul(mul(rx, ry), rz);
  }
}
function invertRigid(m) {
  // invert row-vector rigid transform (rotation + translation, uniform scale ignored)
  const r = I4();
  for (let i = 0; i < 3; i++) for (let j = 0; j < 3; j++) r[i * 4 + j] = m[j * 4 + i];
  const tx = m[12], ty = m[13], tz = m[14];
  r[12] = -(tx * r[0] + ty * r[4] + tz * r[8]);
  r[13] = -(tx * r[1] + ty * r[5] + tz * r[9]);
  r[14] = -(tx * r[2] + ty * r[6] + tz * r[10]);
  return r;
}
function matToQuat(m) {
  // row-vector matrix: convert to column-vector rotation (transpose of 3x3) then quaternion
  const r00 = m[0], r01 = m[4], r02 = m[8];
  const r10 = m[1], r11 = m[5], r12 = m[9];
  const r20 = m[2], r21 = m[6], r22 = m[10];
  // normalize columns (remove scale/shear)
  const n0 = Math.hypot(r00, r10, r20), n1 = Math.hypot(r01, r11, r21), n2 = Math.hypot(r02, r12, r22);
  const a = [r00 / n0, r10 / n0, r20 / n0, r01 / n1, r11 / n1, r21 / n1, r02 / n2, r12 / n2, r22 / n2];
  const m00 = a[0], m01 = a[3], m02 = a[6], m10 = a[1], m11 = a[4], m12 = a[7], m20 = a[2], m21 = a[5], m22 = a[8];
  const tr = m00 + m11 + m22;
  let x, y, z, w;
  if (tr > 0) { const s = Math.sqrt(tr + 1) * 2; w = 0.25 * s; x = (m21 - m12) / s; y = (m02 - m20) / s; z = (m10 - m01) / s; }
  else if (m00 > m11 && m00 > m22) { const s = Math.sqrt(1 + m00 - m11 - m22) * 2; w = (m21 - m12) / s; x = 0.25 * s; y = (m01 + m10) / s; z = (m02 + m20) / s; }
  else if (m11 > m22) { const s = Math.sqrt(1 + m11 - m00 - m22) * 2; w = (m02 - m20) / s; x = (m01 + m10) / s; y = 0.25 * s; z = (m12 + m21) / s; }
  else { const s = Math.sqrt(1 + m22 - m00 - m11) * 2; w = (m10 - m01) / s; x = (m02 + m20) / s; y = (m12 + m21) / s; z = 0.25 * s; }
  return qnorm([x, y, z, w]);
}
function qmul(a, b) {
  return [a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
    a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
    a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
    a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]];
}
function qconj(q) { return [-q[0], -q[1], -q[2], q[3]]; }
function qnorm(q) { const n = Math.hypot(q[0], q[1], q[2], q[3]) || 1; return [q[0] / n, q[1] / n, q[2] / n, q[3] / n]; }
function qslerp(a, b, t) {
  let d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
  if (d < 0) { b = [-b[0], -b[1], -b[2], -b[3]]; d = -d; }
  if (d > 0.9995) { return qnorm([a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t, a[3] + (b[3] - a[3]) * t]); }
  const th = Math.acos(d), s = Math.sin(th);
  const wa = Math.sin((1 - t) * th) / s, wb = Math.sin(t * th) / s;
  return [a[0] * wa + b[0] * wb, a[1] * wa + b[1] * wb, a[2] * wa + b[2] * wb, a[3] * wa + b[3] * wb];
}
function quatToRowMat(q) {
  // quaternion (column-vector convention) -> row-vector 4x4 rotation
  const [x, y, z, w] = q;
  const m00 = 1 - 2 * (y * y + z * z), m01 = 2 * (x * y - z * w), m02 = 2 * (x * z + y * w);
  const m10 = 2 * (x * y + z * w), m11 = 1 - 2 * (x * x + z * z), m12 = 2 * (y * z - x * w);
  const m20 = 2 * (x * z - y * w), m21 = 2 * (y * z + x * w), m22 = 1 - 2 * (x * x + y * y);
  // column matrix is [[m00,m01,m02],[m10,m11,m12],[m20,m21,m22]]; transpose for row-vector usage
  return [m00, m10, m20, 0, m01, m11, m21, 0, m02, m12, m22, 0, 0, 0, 0, 1];
}
function qrot(q, v) {
  const p = [v[0], v[1], v[2], 0];
  const r = qmul(qmul(q, p), qconj(q));
  return [r[0], r[1], r[2]];
}

// ---------- FBX reader ----------
function parseFbx(file) {
  const buf = fs.readFileSync(file);
  if (!buf.slice(0, 18).toString('latin1').startsWith('Kaydara FBX Binary')) throw new Error('not binary FBX: ' + file);
  function readProp(off) {
    const t = String.fromCharCode(buf[off]); off += 1;
    const scalar = (size, fn) => [fn.call(buf, off), off + size];
    switch (t) {
      case 'Y': return scalar(2, Buffer.prototype.readInt16LE);
      case 'C': return scalar(1, Buffer.prototype.readUInt8);
      case 'I': return scalar(4, Buffer.prototype.readInt32LE);
      case 'F': return scalar(4, Buffer.prototype.readFloatLE);
      case 'D': return scalar(8, Buffer.prototype.readDoubleLE);
      case 'L': return scalar(8, Buffer.prototype.readBigInt64LE);
      case 'f': case 'd': case 'l': case 'i': case 'b': case 'c': {
        const len = buf.readUInt32LE(off), enc = buf.readUInt32LE(off + 4), clen = buf.readUInt32LE(off + 8);
        const raw = buf.slice(off + 12, off + 12 + clen);
        const a = { arr: true, type: t, len, enc };
        const data = () => (enc === 1 ? zlib.inflateSync(raw) : raw);
        if (t === 'd') a.values = () => { const d = data(); const r = new Float64Array(len); for (let i = 0; i < len; i++) r[i] = d.readDoubleLE(i * 8); return r; };
        if (t === 'f') a.values = () => { const d = data(); const r = new Float64Array(len); for (let i = 0; i < len; i++) r[i] = d.readFloatLE(i * 4); return r; };
        if (t === 'l') a.values = () => { const d = data(); const r = new Float64Array(len); for (let i = 0; i < len; i++) r[i] = Number(d.readBigInt64LE(i * 8)); return r; };
        if (t === 'i') a.values = () => { const d = data(); const r = new Float64Array(len); for (let i = 0; i < len; i++) r[i] = d.readInt32LE(i * 4); return r; };
        if (t === 'b' || t === 'c') a.values = () => data();
        return [a, off + 12 + clen];
      }
      case 'S': case 'R': { const len = buf.readUInt32LE(off); off += 4; return [t === 'S' ? buf.slice(off, off + len).toString('utf8') : { raw: len }, off + len]; }
      default: throw new Error('unknown prop type ' + t + ' at ' + off);
    }
  }
  function readNode(off, version) {
    const wide = version >= 7500;
    const endOff = Number(wide ? buf.readBigUInt64LE(off) : buf.readUInt32LE(off));
    const numProps = Number(wide ? buf.readBigUInt64LE(off + 8) : buf.readUInt32LE(off + 4));
    const hdr = wide ? 25 : 13;
    const nameLen = buf.readUInt8(off + hdr - 1);
    if (endOff === 0) return [null, off + hdr + nameLen];
    const name = buf.slice(off + hdr, off + hdr + nameLen).toString('ascii');
    let p = off + hdr + nameLen;
    const props = [];
    for (let i = 0; i < numProps; i++) { const [v, np] = readProp(p); props.push(v); p = np; }
    const children = [];
    while (p < endOff) { const [ch, np] = readNode(p, version); if (!ch) { p = np; break; } children.push(ch); p = np; }
    return [{ name, props, children }, endOff];
  }
  const version = buf.readUInt32LE(23);
  let off = 27;
  const top = [];
  while (off < buf.length - 32) { const [n, np] = readNode(off, version); if (!n) break; top.push(n); off = np; }
  const section = (name) => top.find((x) => x.name === name);
  const clean = (s) => String(s).split('\u0000')[0];
  const gs = {};
  const gsNode = section('GlobalSettings');
  if (gsNode) for (const sec of gsNode.children) if (sec.name === 'Properties70') for (const p of sec.children) gs[clean(p.props[0])] = p.props.slice(4)[0];
  const objs = section('Objects').children;
  const conns = section('Connections').children;
  const models = new Map();
  for (const o of objs) if (o.name === 'Model') models.set(Number(o.props[0]), parseModel(o, clean));
  const parent = new Map();
  for (const c of conns) if (c.props[0] === 'OO') { const ch = Number(c.props[1]), pa = Number(c.props[2]); if (models.has(ch) && models.has(pa)) parent.set(ch, pa); }
  const poseObjects = objs.filter((o) => o.name === 'Pose');
  return { file, version, gs, clean, objs, conns, models, parent, poseObjects };
}
function parseModel(o, clean) {
  const name = clean(o.props[1]);
  const type = clean(o.props[2]);
  const props = {};
  const p70 = o.children.find((x) => x.name === 'Properties70');
  if (p70) for (const p of p70.children) {
    const key = clean(p.props[0]);
    const val = p.props.slice(4);
    props[key] = val.length === 1 ? val[0] : val;
  }
  return { id: Number(o.props[0]), name, type, props };
}
// local row-vector matrix of a model given static props (and optional animated overrides)
function localMatrix(model, ov) {
  const p = model.props;
  const T = (ov && ov.T) || p['Lcl Translation'] || [0, 0, 0];
  const R = (ov && ov.R) || p['Lcl Rotation'] || [0, 0, 0];
  const S = p['Lcl Scaling'] || [1, 1, 1];
  const roff = p['RotationOffset'] || [0, 0, 0];
  const rp = p['RotationPivot'] || [0, 0, 0];
  const pre = p['PreRotation'] || [0, 0, 0];
  const post = p['PostRotation'] || [0, 0, 0];
  const soff = p['ScalingOffset'] || [0, 0, 0];
  const sp = p['ScalingPivot'] || [0, 0, 0];
  const order = p['RotationOrder'];
  let m = trans(T[0], T[1], T[2]);
  m = mul(m, trans(roff[0], roff[1], roff[2]));
  m = mul(m, trans(rp[0], rp[1], rp[2]));
  m = mul(m, eulerRow(pre, order));
  m = mul(m, eulerRow(R, order));
  m = mul(m, invertRigid(eulerRow(post, order)));
  m = mul(m, trans(-rp[0], -rp[1], -rp[2]));
  m = mul(m, trans(soff[0], soff[1], soff[2]));
  m = mul(m, trans(sp[0], sp[1], sp[2]));
  m = mul(m, scaleM(S[0], S[1], S[2]));
  m = mul(m, trans(-sp[0], -sp[1], -sp[2]));
  return m;
}
function globals(fbx, overrides) {
  const out = new Map();
  const get = (id) => {
    if (out.has(id)) return out.get(id);
    const m = fbx.models.get(id);
    const local = localMatrix(m, overrides && overrides.get(id));
    const par = fbx.parent.get(id);
    const g = par !== undefined ? mul(local, get(par)) : local;
    out.set(id, g);
    return g;
  };
  for (const id of fbx.models.keys()) get(id);
  return out;
}

// ---------- takes ----------
function indexObjects(fbx) {
  if (fbx.byId) return fbx.byId;
  const byId = new Map();
  for (const o of fbx.objs) byId.set(Number(o.props[0]), o);
  const childConns = new Map(); // parentId -> [conn]
  const parentConns = new Map(); // childId -> [conn]
  for (const c of fbx.conns) {
    const id = c.props[0];
    if (id !== 'OO' && id !== 'OP') continue;
    const ch = Number(c.props[1]), pa = Number(c.props[2]);
    if (!parentConns.has(ch)) parentConns.set(ch, []);
    parentConns.get(ch).push(c);
    if (!childConns.has(pa)) childConns.set(pa, []);
    childConns.get(pa).push(c);
  }
  fbx.byId = byId; fbx.childConns = childConns; fbx.parentConns = parentConns;
  return byId;
}
function animationCurveNodeTargets(fbx, takeName) {
  indexObjects(fbx);
  const { objs, models, clean, byId, childConns, parentConns } = fbx;
  const stack = objs.find((o) => o.name === 'AnimationStack' && clean(o.props[1]) === takeName);
  if (!stack) throw new Error('take not found: ' + takeName);
  const stackId = Number(stack.props[0]);
  const layers = (childConns.get(stackId) || []).filter((c) => c.props[0] === 'OO' && byId.get(Number(c.props[1])) && byId.get(Number(c.props[1])).name === 'AnimationLayer')
    .map((c) => Number(c.props[1]));
  const result = [];
  for (const layerId of layers) {
    const layer = byId.get(layerId);
    const curveNodes = (childConns.get(layerId) || []).filter((c) => c.props[0] === 'OO' && byId.get(Number(c.props[1])) && byId.get(Number(c.props[1])).name === 'AnimationCurveNode')
      .map((c) => Number(c.props[1]));
    if (curveNodes.length === 0) continue;
    for (const cn of curveNodes) {
      const targetConn = (parentConns.get(cn) || []).find((c) => c.props[0] === 'OP' && models.has(Number(c.props[2])));
      if (!targetConn) continue;
      const propName = String(targetConn.props[3] || '');
      const curves = {};
      for (const c of (childConns.get(cn) || [])) {
        if (c.props[0] !== 'OP') continue;
        const obj = byId.get(Number(c.props[1]));
        if (!obj || obj.name !== 'AnimationCurveNode' ? false : false) continue;
        const curveObj = byId.get(Number(c.props[1]));
        if (!curveObj || curveObj.name !== 'AnimationCurve') continue;
        curves[String(c.props[3])] = curveObj;
      }
      result.push({ curveNodeId: cn, modelId: Number(targetConn.props[2]), curves, nodeName: propName, layerName: clean(layer.props[1]) });
    }
  }
  return result;
}
function bindPoseLocal(fbx) {
  indexObjects(fbx);
  const { objs, byId, childConns } = fbx;
  const pose = objs.find((o) => o.name === 'Pose' && o.props[2] === 'BindPose') || objs.find((o) => o.name === 'Pose');
  if (!pose) throw new Error('no Pose in FBX');
  const out = new Map();
  for (const pnode of pose.children.filter((c) => c.name === 'PoseNode')) {
    const nodeId = pnode.children.find((c) => c.name === 'Node');
    const mat = pnode.children.find((c) => c.name === 'Matrix');
    if (!nodeId || !mat) continue;
    const id = Number(nodeId.props[0]);
    const vals = Array.from(mat.props[0].values());
    const row = [vals[0], vals[1], vals[2], 0, vals[4], vals[5], vals[6], 0, vals[8], vals[9], vals[10], 0, vals[12], vals[13], vals[14], 1];
    out.set(id, row);
  }
  return out;
}
function bindGlobals(fbx) {
  const local = bindPoseLocal(fbx);
  const out = new Map();
  const get = (id) => {
    if (out.has(id)) return out.get(id);
    const l = local.get(id) || localMatrix(fbx.models.get(id), null);
    const par = fbx.parent.get(id);
    const g = par !== undefined ? mul(l, get(par)) : l;
    out.set(id, g);
    return g;
  };
  for (const id of fbx.models.keys()) get(id);
  return out;
}
function bindLocalTRS(fbx) {
  const local = bindPoseLocal(fbx);
  const out = new Map();
  for (const [id, m] of local) {
    const sx = Math.hypot(m[0], m[1], m[2]) || 1, sy = Math.hypot(m[4], m[5], m[6]) || 1, sz = Math.hypot(m[8], m[9], m[10]) || 1;
    out.set(id, { T: [m[12], m[13], m[14]], R: matToQuat(m), S: [sx, sy, sz], M: m });
  }
  return out;
}
function curveSamples(obj) {
  const kt = obj.children.find((x) => x.name === 'KeyTime').props[0].values();
  const kv = obj.children.find((x) => x.name === 'KeyValueFloat').props[0].values();
  return { t: kt, v: kv };
}
const FBX_TICKS = 46186158000;
// Returns a function(timeSeconds) -> Map(modelId -> {T,R,S}) plus take range.
function makeTakeSampler(fbx, takeName) {
  const items = animationCurveNodeTargets(fbx, takeName);
  const perModel = new Map();
  let tMin = Infinity, tMax = -Infinity;
  for (const it of items) {
    const node = it.nodeName; // "Lcl Translation" etc.
    let prop, map;
    if (node === 'Lcl Translation') { prop = 'T'; map = { X: 0, Y: 1, Z: 2 }; }
    else if (node === 'Lcl Rotation') { prop = 'R'; map = { X: 0, Y: 1, Z: 2 }; }
    else if (node === 'Lcl Scaling') { prop = 'S'; map = { X: 0, Y: 1, Z: 2 }; }
    else continue; // aux / visibility etc.
    if (!perModel.has(it.modelId)) perModel.set(it.modelId, {});
    const entry = { channels: {} };
    for (const [k, obj] of Object.entries(it.curves)) {
      const axis = k.split('|').pop();
      if (!(axis in map)) continue; // d|X, d|Y, d|Z
      const s = curveSamples(obj);
      entry.channels[map[axis]] = { t: s.t, v: s.v };
      tMin = Math.min(tMin, s.t[0] / FBX_TICKS); tMax = Math.max(tMax, s.t[s.t.length - 1] / FBX_TICKS);
    }
    if (Object.keys(entry.channels).length === 0) continue;
    perModel.get(it.modelId)[prop] = entry;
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
        const base = fbx.models.get(modelId).props[prop === 'T' ? 'Lcl Translation' : prop === 'R' ? 'Lcl Rotation' : 'Lcl Scaling'] || (prop === 'S' ? [1, 1, 1] : [0, 0, 0]);
        const v = [base[0], base[1], base[2]];
        for (const [idx, ch] of Object.entries(entry.channels)) v[Number(idx)] = interp(ch, t);
        ov[prop] = v;
      }
      out.set(modelId, ov);
    }
    return out;
  };
  return { sample, tMin, tMax, items };
}

module.exports = { indexObjects, parseFbx, globals, localMatrix, makeTakeSampler, animationCurveNodeTargets, curveSamples, FBX_TICKS,
  I4, mul, trans, scaleM, rotX, rotY, rotZ, eulerRow, invertRigid, matToQuat, qmul, qconj, qnorm, qslerp, quatToRowMat, qrot };

if (require.main === module) {
  // debug: node kubold_retarget.js <fbx> poses [take] [timeFrac...]
  const [file, mode, takeName, ...fracs] = process.argv.slice(2);
  const fbx = parseFbx(file);
  const idOf = (name) => { for (const [id, m] of fbx.models) if (m.name === name) return id; return -1; };
  const show = (g, label) => {
    const P = (n) => { const id = idOf(n); if (id < 0) return n + '=?'; const m = g.get(id); return n + '=(' + m[12].toFixed(1) + ',' + m[13].toFixed(1) + ',' + m[14].toFixed(1) + ')'; };
    console.log(label, ['Hips', 'Spine', 'Spine1', 'Neck', 'Head', 'LeftShoulder', 'LeftArm', 'LeftHand', 'RightHand', 'LeftUpLeg', 'LeftFoot', 'LeftToeBase', 'RightFoot', 'RightToeBase'].map(P).join(' '));
  };
  if (mode === 'poses') {
    show(globals(fbx, null), 'rest:');
    if (takeName) {
      const sampler = makeTakeSampler(fbx, takeName);
      console.log('take', takeName, 'range', sampler.tMin.toFixed(3), sampler.tMax.toFixed(3), 'models', sampler.items.length);
      const names = ['Lcl Translation', 'Lcl Rotation', 'Lcl Scaling'];
      console.log('curveNode names', [...new Set(sampler.items.map((i) => i.nodeName))]);
      for (const f of fracs.length ? fracs : [0, 0.5, 0.999]) {
        const t = sampler.tMin + (sampler.tMax - sampler.tMin) * Number(f);
        const ov = sampler.sample(t);
        show(globals(fbx, ov), 't=' + t.toFixed(3) + ':');
      }
    }
  }
  if (mode === 'bindpose') {
    for (const pose of fbx.poseObjects) {
      console.log('pose', fbx.clean(pose.props[1]), 'type', pose.props[2]);
      const g = globals(fbx, null);
      for (const pn of pose.children.filter((c) => c.name === 'PoseNode').slice(0, 6)) {
        const nodeId = Number(pn.children.find((c) => c.name === 'Node').props[0]);
        const mat = pn.children.find((c) => c.name === 'Matrix').props[0].values();
        const nm = fbx.models.has(nodeId) ? fbx.models.get(nodeId).name : nodeId;
        console.log(' ', nm, 'poseMatrix row-vector:', Array.from(mat).map((v) => +v.toFixed(3)).join(','));
        const gm = g.get(nodeId);
        console.log('   staticGlobal T:', gm[12].toFixed(2), gm[13].toFixed(2), gm[14].toFixed(2), 'R row:', gm.slice(0, 3).map((v) => +v.toFixed(3)), gm.slice(4, 7).map((v) => +v.toFixed(3)), gm.slice(8, 11).map((v) => +v.toFixed(3)));
      }
    }
  }
  if (mode === 'takes') {
    const stacks = fbx.objs.filter((o) => o.name === 'AnimationStack').map((o) => fbx.clean(o.props[1]));
    console.log(stacks.join('\n'));
  }
}
