// Regression test for edit_weapon_holds.js --check:
//   node test_edit_weapon_holds_check.js [shared.glb]
// The untouched shared GLB must pass the level-hold check. A temporary copy with the
// left wrist lowered in one shared clip (a drop) must fail the same check. The source
// shared GLB is never changed; both temp files are written to the system temp folder.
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

function dropLeftHand(g, clipName, dropMetres) {
  const nodes = g.json.nodes;
  const handL = nodes.findIndex(n => n.name === 'hand_l');
  if (handL < 0) throw new Error('shared GLB has no hand_l node');
  const anim = (g.json.animations || []).find(a => a.name === clipName);
  if (!anim) throw new Error('shared GLB has no clip ' + clipName);
  const channel = anim.channels.find(c => c.target.node === handL && c.target.path === 'translation');
  if (!channel) throw new Error('clip ' + clipName + ' has no hand_l translation channel');
  const sampler = anim.samplers[channel.sampler];
  const acc = g.json.accessors[sampler.output];
  const view = g.json.bufferViews[acc.bufferView];
  if (!view || acc.componentType !== 5126 || acc.type !== 'VEC3') {
    throw new Error('unexpected hand_l translation accessor');
  }
  const base = (view.byteOffset || 0) + (acc.byteOffset || 0);
  const stride = view.byteStride || 12;
  for (let i = 0; i < acc.count; i++) {
    const y = base + i * stride + 4;
    g.bin.writeFloatLE(g.bin.readFloatLE(y) - dropMetres, y);
  }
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
  dropLeftHand(g, 'Idle', parseFloat(process.argv[3] || '0.08'));
  writeGlb(dropFile, g);
  const drop = runCheck(dropFile);
  const dropReport = report(drop);
  const idleFailed = /Idle\s+frames=\d+\s+tilt=[0-9.]+deg fwdDot=[-0-9.]+\s+level=FAIL/.test(dropReport);
  if (drop.status === 0 || !idleFailed || !/shared clip level hold check failed/.test(dropReport)) {
    console.error('FAIL: dropped shared clip did not fail --check');
    console.error(dropReport);
    process.exitCode = 1;
  } else {
    console.log('PASS: dropped shared clip fails --check');
  }
} finally {
  fs.rmSync(tempDir, { recursive: true, force: true });
}
