// Regression test for edit_weapon_holds.js --check:
//   node test_edit_weapon_holds_check.js [shared.glb]
// The untouched shared GLB must pass the level-hold check. A temporary copy with the
// left wrist lowered straight down in world space in one shared clip must fail the same
// check from the tilt limit while the forward direction still passes. The source shared
// GLB is never changed; both temp files are written to the system temp folder.
const fs = require('fs');
const os = require('os');
const path = require('path');
const { spawnSync } = require('child_process');

const script = path.join(__dirname, 'edit_weapon_holds.js');
const projectRoot = path.resolve(__dirname, '..', '..');
const sharedPath = path.resolve(process.argv[2] || path.join(projectRoot, 'Saved', 'AssetGen', 'marine_animations', 'marine_animations_shared.glb'));

function readGlb(file) {
  const data = fs.readFileSync(file);
  let off = 12, json = null, bin = null;
  while (off < data.length) {
    const len = data.readUInt32LE(off), type = data.readUInt32LE(off + 4);
    off += 8;
    const chunk = data.subarray(off, off + len);
    if (type === 0x4E4F534A) json = JSON.parse(chunk.toString('utf8'));
    else if (type === 0x004E4942) bin = Buffer.from(chunk);
    off += len;
  }
  if (!json || !bin) throw new Error('invalid GLB: ' + file);
  return { json, bin };
}

function writeGlb(file, g) {
  let jbuf = Buffer.from(JSON.stringify(g.json), 'utf8');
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
  fs.writeFileSync(file, Buffer.concat([header, jh, jbuf, bh, bbuf]));
}

const quatMul = (a, b) => [
  a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1],
  a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
  a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3],
  a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]];
const quatConj = q => [-q[0], -q[1], -q[2], q[3]];
function quatNorm(q) {
  const l = Math.hypot(...q) || 1;
  return q.map(v => v / l);
}
function quatRotate(q, v) {
  const r = quatMul(quatMul(q, [v[0], v[1], v[2], 0]), quatConj(q));
  return [r[0], r[1], r[2]];
}
function quatSlerp(a, b, t) {
  let d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
  let bb = b;
  if (d < 0) { d = -d; bb = b.map(v => -v); }
  if (d > 0.9995) return quatNorm(a.map((v, i) => v + (bb[i] - v) * t));
  const th = Math.acos(Math.min(1, Math.max(-1, d))), s = Math.sin(th);
  const wa = Math.sin((1 - t) * th) / s, wb = Math.sin(t * th) / s;
  return quatNorm(a.map((v, i) => v * wa + bb[i] * wb));
}

function readAccessor(g, index) {
  const acc = g.json.accessors[index], view = g.json.bufferViews[acc.bufferView];
  const comps = acc.type === 'VEC4' ? 4 : acc.type === 'VEC3' ? 3 : 1;
  if (!view || acc.componentType !== 5126) {
    throw new Error('unexpected animation accessor ' + index);
  }
  const base = (view.byteOffset || 0) + (acc.byteOffset || 0);
  const stride = view.byteStride || comps * 4;
  const out = [];
  for (let i = 0; i < acc.count; i++) {
    if (comps === 1) {
      out.push(g.bin.readFloatLE(base + i * stride));
    } else {
      const row = [];
      for (let k = 0; k < comps; k++) row.push(g.bin.readFloatLE(base + i * stride + k * 4));
      out.push(row);
    }
  }
  return out;
}

function sampleAnimation(channel, t) {
  if (channel.times.length === 1 || t <= channel.times[0]) return channel.values[0];
  if (t >= channel.times[channel.times.length - 1]) return channel.values[channel.values.length - 1];
  let lo = 0, hi = channel.times.length - 1;
  while (hi - lo > 1) {
    const mid = (lo + hi) >> 1;
    if (channel.times[mid] <= t) lo = mid; else hi = mid;
  }
  const a = channel.values[lo], b = channel.values[hi];
  const alpha = (t - channel.times[lo]) / Math.max(1e-6, channel.times[hi] - channel.times[lo]);
  if (channel.path === 'rotation') return quatSlerp(a, b, alpha);
  return a.map((v, i) => v + (b[i] - v) * alpha);
}

// Move hand_l down in world space: convert [0, -drop, 0] into the parent bone's local
// frame at each key, so the wrist drops vertically without moving sideways.
function dropLeftHand(g, clipName, dropMetres) {
  const nodes = g.json.nodes;
  const handL = nodes.findIndex(n => n.name === 'hand_l');
  if (handL < 0) throw new Error('shared GLB has no hand_l node');
  const anim = (g.json.animations || []).find(a => a.name === clipName);
  if (!anim) throw new Error('shared GLB has no clip ' + clipName);
  const parents = new Array(nodes.length).fill(-1);
  nodes.forEach((n, i) => (n.children || []).forEach(c => { parents[c] = i; }));
  const channels = new Map();
  anim.channels.forEach((ch, channelIndex) => {
    const sampler = anim.samplers[ch.sampler];
    channels.set(ch.target.node + ':' + ch.target.path, {
      channelIndex, inputIndex: sampler.input, path: ch.target.path,
      times: readAccessor(g, sampler.input),
      values: readAccessor(g, sampler.output),
    });
  });
  const transChannel = channels.get(handL + ':translation');
  const frameChannel = channels.get(nodes.findIndex(n => n.name === 'hand_r') + ':rotation');
  if (!transChannel || !frameChannel) {
    throw new Error('clip ' + clipName + ' has no hand_l translation or hand_r rotation channel');
  }
  const parentRotationAt = t => {
    const chain = [];
    for (let cur = parents[handL]; cur >= 0; cur = parents[cur]) chain.unshift(cur);
    let rot = [0, 0, 0, 1];
    for (const id of chain) {
      const rest = nodes[id].rotation || [0, 0, 0, 1];
      const channel = channels.get(id + ':rotation');
      // The level-hold check locks the pelvis to its rest rotation.
      const local = nodes[id].name === 'pelvis' || !channel
        ? rest : sampleAnimation(channel, t);
      rot = quatNorm(quatMul(rot, local));
    }
    return rot;
  };
  const worldDrop = [0, -dropMetres, 0];
  const values = frameChannel.times.map(t => {
    const parentRot = parentRotationAt(t);
    const localDrop = quatRotate(quatConj(parentRot), worldDrop);
    const worldDelta = quatRotate(parentRot, localDrop);
    if (Math.abs(worldDelta[0]) > 1e-6 || Math.abs(worldDelta[1] + dropMetres) > 1e-6
      || Math.abs(worldDelta[2]) > 1e-6) {
      throw new Error('left wrist drop is not vertical in world space');
    }
    const base = sampleAnimation(transChannel, t);
    return [base[0] + localDrop[0], base[1] + localDrop[1], base[2] + localDrop[2]];
  });
  const pad = (4 - (g.bin.length % 4)) % 4;
  if (pad) g.bin = Buffer.concat([g.bin, Buffer.alloc(pad)]);
  const byteOffset = g.bin.length;
  const data = Buffer.alloc(values.length * 12);
  values.forEach((v, i) => {
    data.writeFloatLE(v[0], i * 12);
    data.writeFloatLE(v[1], i * 12 + 4);
    data.writeFloatLE(v[2], i * 12 + 8);
  });
  g.bin = Buffer.concat([g.bin, data]);
  g.json.bufferViews.push({ buffer: 0, byteOffset, byteLength: data.length });
  const viewIndex = g.json.bufferViews.length - 1;
  g.json.accessors.push({ bufferView: viewIndex, componentType: 5126, count: values.length, type: 'VEC3' });
  const outputIndex = g.json.accessors.length - 1;
  g.json.buffers[0].byteLength = g.bin.length;
  const samplerIndex = anim.samplers.length;
  anim.samplers.push({ input: frameChannel.inputIndex, output: outputIndex, interpolation: 'LINEAR' });
  anim.channels[transChannel.channelIndex].sampler = samplerIndex;
}

function runCheck(file) {
  return spawnSync(process.execPath, [script, file, '--check'], { encoding: 'utf8' });
}

function report(result) {
  return (result.stdout || '') + (result.stderr || '');
}

if (!fs.existsSync(sharedPath)) {
  console.error('missing shared GLB:', sharedPath);
  process.exit(2);
}

const tempDir = fs.mkdtempSync(path.join(os.tmpdir(), 'sr-hold-check-'));
try {
  const levelFile = path.join(tempDir, 'shared_level.glb');
  fs.copyFileSync(sharedPath, levelFile);
  const level = runCheck(levelFile);
  if (level.status !== 0 || !/shared clip level hold check PASS/.test(report(level))) {
    console.error('FAIL: level shared clip did not pass --check');
    console.error(report(level));
    process.exitCode = 1;
  } else {
    console.log('PASS: level shared clip passes --check');
  }

  const dropFile = path.join(tempDir, 'shared_drop.glb');
  const g = readGlb(sharedPath);
  dropLeftHand(g, 'Idle', parseFloat(process.argv[3] || '0.005'));
  writeGlb(dropFile, g);
  const drop = runCheck(dropFile);
  const dropReport = report(drop);
  const idleLine = /Idle\s+frames=\d+\s+tilt=([0-9.]+)deg fwdDot=([-0-9.]+)\s+level=FAIL/.exec(dropReport);
  const tiltDeg = idleLine ? parseFloat(idleLine[1]) : -1;
  const forwardDot = idleLine ? parseFloat(idleLine[2]) : -1;
  const tiltFailed = tiltDeg > 1.0;
  const forwardPassed = forwardDot >= 0.999;
  if (drop.status === 0 || !idleLine || !tiltFailed || !forwardPassed
    || !/shared clip level hold check failed/.test(dropReport)) {
    console.error('FAIL: dropped shared clip did not fail --check from tilt alone');
    console.error(dropReport);
    process.exitCode = 1;
  } else {
    console.log('PASS: world-drop shared clip fails --check from tilt (tilt=' + tiltDeg.toFixed(2)
      + 'deg fwdDot=' + forwardDot.toFixed(3) + ')');
  }
} finally {
  fs.rmSync(tempDir, { recursive: true, force: true });
}
