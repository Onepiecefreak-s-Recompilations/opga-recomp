#!/usr/bin/env node
// gmf-compose: builds a fighter body model (.gmf) from a skinned FBX, in place of a base fighter's body, so the base's
// animation bank drives the new mesh by node name (ledger P243; docs/mod-system-design.md 12.2.2).
//   node tools/gmf-compose.mjs --fbx <in.fbx> --base <source> --out <out.gmf> [options]
//   node tools/gmf-compose.mjs --check [--apf <oga2.apf>]
//   node tools/gmf-compose.mjs --selftest [--apf <oga2.apf>] [--fbx <in.fbx> --base <source> [--rename a=b,...]]
//
// <source> as in tools/gmf.mjs (`vanilla:nam` = chara/nam_1p_a.pac nam_1p.gmf). A mod ships the written .gmf in a
// derived `a` pack of its base: `[[entry]] name = "nam_1p.gmf"  op = "replace"  file = "<path>"` (phase 6 files.a).
//
// What it writes. The base's .gmf with its first model (the body) replaced; the other models (parts, damage dummy, the
// after-image sprites, the face morph targets) stay the base's, since the bank's hang tracks put the parts on body
// nodes by name (LibObjMan::PlayMotion 802C8BC8 stores the hang parent unchecked, 802C8D4C). The body:
//   - .act2: every node of the base body (its name, parent and rest transform), the FBX bones in place of the base
//     nodes of the same name (rest from the FBX bind pose, in the base's rest layout: translation and rotation
//     M = Rz * Ry * Rx, no scale), then the FBX bones the base lacks. The skeleton root (the FBX node above
//     Body_Pelvis) becomes `origin`. So every name the bank, `_hit.bin` and the game's bone-slot table (0x802E6B40:
//     origin, hang, Body_Pelvis, Head_Face, ...) look for exists.
//   - .gpl2: one object per FBX mesh and material, named `<mesh>Shape` (FBX `objLHand_A` -> `objLHand_AShape`, so the
//     bank's hand visibility tracks find it): skinned (positions and normals interleaved, 6 components) when a vertex
//     has two influences, else unskinned (3 components in bind space, a state 4 per node and a GX_VA_PNMTXIDX per
//     vertex, as vanilla hands and weapons); one triangle display list per 0x7FF8 corners, a texture state, the base
//     body's TEV mode 1 and material colour; one link per object and its name in the user list of every node that moves
//     it.
//   - .skn2: one entry per skinned object: rigid groups (2 to 680 vertices) and two-bone groups (2 to 338), each on a
//     fresh 32-byte block; skin weights cut to the two largest and renormalised to u8 pairs adding up to 0x100. A group
//     of one vertex carries it twice: LMSkin::TransformRigid 802DB3DC / TransformBlend 802DB4E8 loop n - 1 times.
//   - .tpl2: each material's PNG as CMPR (opaque) or RGB5A3 (with alpha), area-averaged down to --max-texture, encoded
//     by tools/gxtex.mjs (P244); the tag-1 texture-name table lists every image (LMDisp::GetTextureName 802DB848
//     returns NULL for an index not in it).
// The mesh is scaled so its Body_Pelvis stands at the base's pelvis height: the bank keys the pelvis translation in
// nearly every slot (vault references/model-formats "Fighter body rigs").
//
// Options:
//   --textures <dir>        where the PNGs are (default: the FBX's folder; a texture is looked up by its file name)
//   --rename a=b,c=d        FBX bone renames before anything else (Law: Body_Prebis=Body_Pelvis,RReg_Thigh=...)
//   --drop <mesh>,...       FBX meshes left out (default obj_face_ikari,obj_face_damage,face_ikari,face_damage: the
//                           Cardass expression faces; the normal face stays, static)
//   --keep <mesh>,...       only these FBX meshes
//   --scale <s>             rig units -> game units (default: the base's pelvis height / the FBX pelvis height)
//   --max-texture <n>       largest texture side (default 256; vanilla bodies use 32-256)
//   --cull none|back|keep   object cull bits 0x100 / 0x200 / none (default none: two-sided)
//   --report                prints the report (nodes added, objects, groups, textures, sizes)
//
// --check     every vanilla fighter body (chara/*_1p_a.pac *_1p.gmf, model 0) decoded to the composer's input
//             (bones, triangles with bind-space positions, normals, UVs and weights, the textures), composed again
//             and decoded: the node tree and rest transforms equal, every triangle's corners equal within the
//             quantisation, every object inside the limits, the written file a fixed point of tools/gmf.mjs; and the
//             texture codecs on the body textures (CMPR / RGB5A3 decoded, encoded, decoded: mean error bound).
// --selftest  without the disc: a synthetic rig (a 1,500-vertex two-bone strip) through the composer (group splits at
//             680 / 338, 32-byte blocks, weights summing to 0x100, the display lists, the links and user lists), the
//             PNG reader and the texture codecs; with the disc: vanilla:nam through --check's round trip; with --fbx
//             and --base: the FBX composed and the result checked (structure, limits, every base node present, the
//             pelvis at the base's height, the lowest vertex within 5 cm of the floor).
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import * as G from './gmf.mjs';
import { fbxScene, invert, mul, apply } from './fbx.mjs';
import * as gx from './gxtex.mjs';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const DEFAULT_APF = G.DEFAULT_APF;
const USAGE = [
  'node tools/gmf-compose.mjs --fbx <in.fbx> --base <source> --out <out.gmf> [--textures <dir>] [--rename a=b,...] [--drop m,...] [--keep m,...] [--scale s] [--max-texture n] [--cull none|back|keep] [--report]',
  'node tools/gmf-compose.mjs --check [--apf <oga2.apf>]',
  'node tools/gmf-compose.mjs --selftest [--apf <oga2.apf>] [--fbx <in.fbx> --base <source> [--rename a=b,...]]',
];
export class ComposeError extends Error {}
const assert = (ok, why) => { if (!ok) throw new ComposeError(why); };
const hex = G.hex;

// ---- textures: tools/gxtex.mjs (P244; PNG reading, CMPR / RGB5A3 as aurora decodes them) ----

export const readPng = (buf) => gx.readPng(buf);
export const encodeTexture = (img, format) => gx.encodeImage(img, format).data;
export const decodeTexture = (data, width, height, format) => gx.decodeImage({ width, height, format, data, palette: null });
// Area average down by powers of two until both sides are at most `max`.
export function shrink(img, max) {
  let w = img.width, h = img.height;
  while (w > max || h > max) { w = Math.max(1, w >> 1); h = Math.max(1, h >> 1); }
  return gx.fit(img, w, h);
}

const hasAlpha = (img) => { for (let i = 3; i < img.rgba.length; i += 4) if (img.rgba[i] < 250) return true; return false; };

// ---- rest transform decomposition (M = Rz * Ry * Rx, column vectors) ----

export function restFromMatrix(m) {
  const sx = Math.hypot(m[0], m[1], m[2]), sy = Math.hypot(m[4], m[5], m[6]), sz = Math.hypot(m[8], m[9], m[10]);
  const r = [m[0] / sx, m[1] / sx, m[2] / sx, 0, m[4] / sy, m[5] / sy, m[6] / sy, 0, m[8] / sz, m[9] / sz, m[10] / sz, 0];
  const sb = Math.max(-1, Math.min(1, -r[2]));
  const b = Math.asin(sb);
  let a, c;
  if (Math.abs(sb) < 0.99999) { a = Math.atan2(r[6], r[10]); c = Math.atan2(r[1], r[0]); }
  else { a = Math.atan2(-r[9], r[5]); c = 0; }
  const clean = (v) => (Math.abs(v) < 1e-7 ? 0 : v);
  return { pos: [m[12], m[13], m[14]].map(clean), rot: [a, b, c].map(clean), scale: [sx, sy, sz] };
}
export function matrixFromRest({ pos, rot }) {
  const [a, b, c] = rot, ca = Math.cos(a), sa = Math.sin(a), cb = Math.cos(b), sb = Math.sin(b), cc = Math.cos(c), sc = Math.sin(c);
  // Rz * Ry * Rx
  return [cc * cb, sc * cb, -sb, 0, cc * sb * sa - sc * ca, sc * sb * sa + cc * ca, cb * sa, 0, cc * sb * ca + sc * sa, sc * sb * ca - cc * sa, cb * ca, 0, pos[0], pos[1], pos[2], 1];
}

// ---- the composer's input (a rig) ----
// { bones: [{ name, parent (name | null), pos: [3], rot: [3] }] (local rest, game units, root first),
//   materials: [{ name, image: { width, height, rgba } | null, raw: { hdr, data } | null, alpha }],
//   meshes: [{ name, material (index | -1), flags?, tris: [[{ p, n, uv, w: [[boneName, weight]] } x3]] }] }

// FBX -> rig.
export function rigFromFbx(file, { rename = {}, drop = ['obj_face_ikari', 'obj_face_damage', 'face_ikari', 'face_damage'], keep = null, textures = null, scale = null, pelvisHeight = null, log = () => {} } = {}) {
  const sc = fbxScene(fs.readFileSync(file));
  const nameOf = (m) => rename[m.name] ?? m.name;
  const limbs = [...sc.models.values()].filter((m) => m.type === 'LimbNode' || m.type === 'Root');
  assert(limbs.length, `${file}: no skeleton (LimbNode models)`);
  const pelvis = limbs.find((m) => nameOf(m) === 'Body_Pelvis');
  assert(pelvis, `${file}: no Body_Pelvis bone (rename one with --rename)`);
  // skeleton root: the topmost LimbNode ancestor of the pelvis
  let root = pelvis;
  while (root.parent !== null && ['LimbNode', 'Root'].includes(sc.models.get(root.parent).type)) root = sc.models.get(root.parent);
  // rig space: the root's parent space (the FBX top nodes' scale, such as Cardass' 0.03, drops out)
  const top = root.parent !== null ? sc.models.get(root.parent).global : G_IDENT();
  const toRig = invert(top);
  // bind globals: cluster TransformLink where a mesh binds the bone, else the node's global
  const bind = new Map();
  for (const me of sc.meshes) for (const c of me.clusters) if (c.bone && c.transformLink && !bind.has(c.bone.id)) bind.set(c.bone.id, c.transformLink);
  const rigOf = (m) => mul(toRig, bind.get(m.id) ?? m.global);
  const under = (m) => { for (let x = m; x; x = x.parent !== null ? sc.models.get(x.parent) : null) if (x === root) return true; return false; };
  const skel = limbs.filter(under);
  const pelvisY = rigOf(pelvis)[13] - rigOf(root)[13];
  const s = scale ?? (pelvisHeight ? pelvisHeight / pelvisY : 0.01);
  log(`fbx ${path.basename(file)}: ${skel.length} bones under ${root.name}, pelvis ${pelvisY.toFixed(3)} rig units, scale ${s.toFixed(6)}`);
  const S = [s, 0, 0, 0, 0, s, 0, 0, 0, 0, s, 0, 0, 0, 0, 1];
  const rigRoot = rigOf(root), rootInv = invert(rigRoot);
  // game space = S * inverse(root bind) * rig (the root at the origin)
  const game = (m) => mul(S, mul(rootInv, m));
  const gameBind = new Map(skel.map((m) => [m.id, game(rigOf(m))]));
  const bones = [];
  const order = [];
  const walk = (m) => { order.push(m); for (const c of m.children.map((id) => sc.models.get(id)).filter((x) => skel.includes(x))) walk(c); };
  walk(root);
  const names = new Set();
  for (const m of order) {
    const name = m === root ? 'origin' : nameOf(m);
    assert(!names.has(name), `${file}: two bones named ${name}`);
    names.add(name);
    const par = m === root ? null : sc.models.get(m.parent);
    // the local transform in rig units (the uniform scale cancels in parent^-1 * child), its translation scaled
    const local = par ? mul(invert(gameBind.get(par.id)), gameBind.get(m.id)) : mul(invert(S), gameBind.get(m.id));
    const r = restFromMatrix(local);
    r.pos = r.pos.map((v) => v * s);
    if (m !== root && (Math.abs(r.scale[0] - 1) > 1e-3 || Math.abs(r.scale[1] - 1) > 1e-3 || Math.abs(r.scale[2] - 1) > 1e-3)) log(`  bone ${name}: bind scale ${r.scale.map((v) => v.toFixed(3))} dropped`);
    bones.push({ name, parent: par ? (par === root ? 'origin' : nameOf(par)) : null, pos: r.pos, rot: r.rot });
  }
  const boneName = (m) => (m === root ? 'origin' : nameOf(m));
  // materials
  const texDir = textures ?? path.dirname(file);
  const materials = [], matIndex = new Map();
  const material = (mt) => {
    if (!mt) return -1;
    if (matIndex.has(mt.id)) return matIndex.get(mt.id);
    let image = null;
    if (mt.texture) {
      const base = path.basename(mt.texture.file.replaceAll('\\', '/'));
      const cands = [path.join(texDir, base), path.join(path.dirname(file), base)];
      const found = cands.find((c) => fs.existsSync(c));
      if (found) image = readPng(fs.readFileSync(found));
      else log(`  material ${mt.name}: texture ${base} not found in ${texDir}; drawn untextured`);
    }
    const i = materials.length;
    materials.push({ name: (mt.texture ? path.basename(mt.texture.file.replaceAll('\\', '/')).replace(/\.[^.]*$/, '') : mt.name).slice(0, 31), image, raw: null });
    matIndex.set(mt.id, i);
    return i;
  };
  // meshes
  const meshes = [];
  for (const me of sc.meshes) {
    if (keep ? !keep.includes(me.name) : drop.includes(me.name)) { log(`  mesh ${me.name}: left out`); continue; }
    if (!me.polys.length) continue;
    const meshG = game(mul(toRig, me.model ? me.model.global : G_IDENT()));
    const nrmM = invert(meshG); // normals: inverse transpose
    const infl = me.cps.map(() => []);
    for (const c of me.clusters) {
      if (!c.bone || !gameBind.has(c.bone.id)) continue;
      c.indexes.forEach((i, k) => { const w = c.weights[k] ?? 1; if (w > 1e-5) infl[i].push([boneName(c.bone), w]); });
    }
    let unskinned = 0;
    if (!me.clusters.length) {
      // a mesh without a skin follows its parent bone (or the root)
      const par = me.model?.parent !== null && me.model ? sc.models.get(me.model.parent) : null;
      const b = par && gameBind.has(par.id) ? boneName(par) : 'origin';
      infl.forEach((l) => l.push([b, 1]));
    }
    for (const l of infl) if (!l.length) { l.push(['origin', 1]); unskinned++; }
    if (unskinned) log(`  mesh ${me.name}: ${unskinned} control points without weights bound to origin`);
    const byMat = new Map();
    for (const poly of me.polys) {
      const mi = material(poly.material);
      if (!byMat.has(mi)) byMat.set(mi, []);
      const cs = poly.corners.map((c) => {
        const p = apply(meshG, me.cps[c.cp]);
        let n = c.n ? [0, 1, 2].map((r) => nrmM[r * 4] * c.n[0] + nrmM[r * 4 + 1] * c.n[1] + nrmM[r * 4 + 2] * c.n[2]) : [0, 1, 0];
        const l = Math.hypot(...n) || 1; n = n.map((v) => v / l);
        return { p, n, uv: c.uv[0] ? [c.uv[0][0], 1 - c.uv[0][1]] : [0, 0], w: infl[c.cp], cp: c.cp };
      });
      for (let i = 1; i + 1 < cs.length; i++) byMat.get(mi).push([cs[0], cs[i], cs[i + 1]]);
    }
    const mats = [...byMat.keys()];
    for (const [mi, tris] of byMat) meshes.push({ name: mats.length > 1 ? `${me.name}_${mats.indexOf(mi)}` : me.name, material: mi, tris });
  }
  return { bones, materials, meshes, scale: s };
}
const G_IDENT = () => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];

// Vanilla body model -> rig (for the round trip).
export function rigFromModel(model) {
  const mv = G.meshView(model);
  const gpl = model.members.find((m) => m.ext === 'gpl2').parsed, tpl = model.members.find((m) => m.ext === 'tpl2')?.parsed;
  const names = G.textureNames(gpl.user);
  const bones = mv.nodes.map((n) => ({ name: n.name, parent: n.parent >= 0 ? mv.nodes[n.parent].name : null, pos: n.rest.pos, rot: n.rest.rot }));
  const materials = (tpl?.imgs ?? []).map((im, i) => ({ name: names.find((t) => t.index === i)?.name ?? `tex${i}`, image: null, raw: { hdr: im.hdr, data: im.data } }));
  const meshes = mv.objects.map((o) => ({ name: o.name.replace(/Shape$/, ''), material: o.tex !== null ? o.tex & 0x1FFF : -1, flags: o.flags, wrap: o.tex !== null ? o.tex >>> 16 : 0x11,
    tris: o.tris.map((t) => t.map((c) => ({ p: c.p, n: c.n ?? [0, 1, 0], uv: c.uv[0] ?? [0, 0], w: c.w.map(([b, w]) => [mv.nodes[b].name, w]) }))) }));
  return { bones, materials, meshes, scale: 1 };
}

// ---- the composer ----

const RIGID_MAX = 680, TWO_MAX = 338, CORNERS_PER_LIST = 0x7FF8;
const q16 = (v, frac, what) => { const x = Math.round(v * (1 << frac)); assert(x >= -32768 && x <= 32767, `${what} ${v} does not fit s16 with ${frac} fraction bits`); return x; };

// Node list: base body nodes (FBX rests where the FBX has the bone), then FBX-only bones; depth-first from the root.
export function mergeSkeleton(rig, baseNodes, log = () => {}) {
  const fb = new Map(rig.bones.map((b) => [b.name, b]));
  const bb = new Map((baseNodes ?? []).map((n) => [n.name, n]));
  const all = new Map();
  for (const n of baseNodes ?? []) all.set(n.name, { name: n.name, parent: n.parent, pos: n.pos, rot: n.rot, from: 'base' });
  for (const b of rig.bones) {
    const had = all.get(b.name);
    all.set(b.name, { name: b.name, parent: b.parent, pos: b.pos, rot: b.rot, from: had ? 'both' : 'fbx' });
    if (had && had.parent !== b.parent) log(`  node ${b.name}: parent ${b.parent} (fbx) instead of ${had.parent} (base)`);
  }
  const roots = [...all.values()].filter((n) => !n.parent || !all.has(n.parent));
  for (const r of roots) if (r.parent) { log(`  node ${r.name}: parent ${r.parent} missing; put under origin`); r.parent = 'origin'; }
  assert(all.has('origin'), 'the skeleton has no origin (root) node');
  const rank = (n) => (bb.has(n.name) ? (baseNodes.findIndex((x) => x.name === n.name)) : 100000 + rig.bones.findIndex((x) => x.name === n.name));
  const kidsOf = new Map();
  for (const n of all.values()) if (n.parent) { if (!kidsOf.has(n.parent)) kidsOf.set(n.parent, []); kidsOf.get(n.parent).push(n); }
  const out = [];
  const walk = (n) => { out.push(n); for (const c of (kidsOf.get(n.name) ?? []).sort((a, b) => rank(a) - rank(b))) walk(c); };
  walk(all.get('origin'));
  for (const n of all.values()) if (!out.includes(n)) { log(`  node ${n.name}: not under origin; left out`); }
  assert(out.length <= 0xFFFF, 'too many nodes');
  return out;
}

function uvArray(uvs) {
  const uvMax = Math.max(1e-6, ...uvs.flatMap((u) => u.map(Math.abs)));
  let uvFrac = 14;
  while (uvFrac > 0 && uvMax * (1 << uvFrac) > 32000) uvFrac--;
  const uvData = Buffer.alloc(4 * uvs.length);
  uvs.forEach((u, i) => { uvData.writeInt16BE(q16(u[0], uvFrac, 'uv'), 4 * i); uvData.writeInt16BE(q16(u[1], uvFrac, 'uv'), 4 * i + 2); });
  return { uvFrac, uvData };
}

// An unskinned object: 3-component positions (frac 11) and normals (frac 14) in bind space, one state 4 per node
// (slot k = node), a GX_VA_PNMTXIDX per vertex when there is more than one node (vanilla nam10nShape).
function rigidObject(mesh, verts, tris, uvs, boneSet, nodeIndex, opts) {
  const maxAbs = Math.max(1, ...verts.flatMap((v) => v.p.map(Math.abs)));
  let frac = 14;
  while (frac > 0 && maxAbs * (1 << frac) > 32000) frac--;
  frac = Math.min(frac, opts.frac ?? 11);
  const pos = Buffer.alloc(6 * verts.length), nrm = Buffer.alloc(6 * verts.length);
  verts.forEach((v, i) => {
    v.p.forEach((x, c) => pos.writeInt16BE(q16(x, frac, `${mesh.name} position`), 6 * i + 2 * c));
    v.n.forEach((x, c) => nrm.writeInt16BE(Math.max(-32768, Math.min(32767, Math.round(x * (1 << 14)))), 6 * i + 2 * c));
  });
  assert(verts.length <= 0xFFFF && uvs.length <= 0xFFFF, `${mesh.name}: over 65,535 vertices`);
  const { uvFrac, uvData } = uvArray(uvs);
  // a per-vertex matrix index as in every vanilla unskinned object (state 2 0x829: GX_VA_PNMTXIDX direct)
  const textured = mesh.material >= 0, multi = true;
  const slot = new Map(boneSet.map((b, i) => [b, i]));
  const attrs = [...(multi ? [[0, 1]] : []), [9, 3], [10, 3], ...(textured ? [[13, 3]] : [])];
  const vd = G.vdWord(attrs);
  const per = (multi ? 1 : 0) + 4 + (textured ? 2 : 0);
  const flat = tris.flat(), lists = [];
  for (let i = 0; i < flat.length; i += CORNERS_PER_LIST) {
    const part = flat.slice(i, i + CORNERS_PER_LIST);
    const dl = Buffer.alloc(G.a32(3 + per * part.length));
    dl[0] = 0x90; dl.writeUInt16BE(part.length, 1);
    part.forEach(([vi, ui], k) => {
      let q = 3 + per * k;
      if (multi) { dl[q] = 3 * slot.get(verts[vi].infl[0][0]); q++; }
      dl.writeUInt16BE(vi, q); dl.writeUInt16BE(vi, q + 2); if (textured) dl.writeUInt16BE(ui, q + 4);
    });
    lists.push(dl);
  }
  const states = [];
  if (textured) states.push({ kind: 1, val: ((mesh.wrap ?? 0x11) << 16) | (mesh.material & 0x1FFF), dl: null });
  states.push({ kind: 3, val: opts.tev ?? 1, dl: null });
  states.push({ kind: 2, val: vd, dl: null });
  boneSet.forEach((b, i) => states.push({ kind: 4, val: ((nodeIndex.get(b) << 16) | i) >>> 0, dl: null }));
  // the lists hang on the last state 4 and on repeated state 4 records after it
  lists.forEach((dl, i) => { if (i === 0) states[states.length - 1].dl = dl; else states.push({ kind: 4, val: states[states.length - 1].val, dl }); });
  const ob = { name: `${mesh.name}Shape`, texN: textured ? 1 : 0, flags: mesh.flags ?? opts.flags,
    pos: { cnt: verts.length, fmt: 0x30 | frac, comps: 3, hext: Buffer.alloc(0), data: pos },
    col: { cnt: 1, fmt: 0x50, comps: 4, hext: Buffer.alloc(0), data: Buffer.from(opts.color ?? [0x7F, 0x7F, 0x7F, 0xFF]) },
    nrm: { cnt: verts.length, fmt: 0x3E, comps: 3, hext: Buffer.from('41c80000', 'hex'), data: nrm },
    tex: textured ? [{ cnt: uvs.length, fmt: 0x30 | uvFrac, comps: 2, data: uvData, tpl: opts.tplName, rt: 0 }] : [], texTable: textured,
    states, dispPad: Buffer.alloc(2) };
  return { ob, entry: null, used: new Set(boneSet), stats: { verts: verts.length, slots: verts.length, uvs: uvs.length, tris: tris.length, rigid: 0, two: 0, frac, nodes: boneSet.length } };
}

// One skinned object from triangles: { ob (gpl2 object), entry (skn2 entry), bones used }.
function skinnedObject(mesh, nodeIndex, opts) {
  // vertex slots: unique (position, normal, influences) per object; uv array separately
  const key = (c) => `${c.p.map((v) => v.toFixed(5))}|${c.n.map((v) => v.toFixed(4))}|${c.w.map(([b, w]) => `${b}:${w.toFixed(4)}`)}`;
  const verts = [], vmap = new Map(), uvs = [], uvmap = new Map();
  const corner = (c) => {
    // weights: the two largest, renormalised, quantised to u8 / 256
    let w = [...c.w].sort((a, b) => b[1] - a[1]).slice(0, 2);
    const sum = w.reduce((s, x) => s + x[1], 0) || 1;
    w = w.map(([b, x]) => [b, x / sum]);
    let infl;
    if (w.length === 1) infl = [[w[0][0], 256]];
    else {
      const w0 = Math.round(w[0][1] * 256);
      if (w0 >= 256 || w[0][0] === w[1][0]) infl = [[w[0][0], 256]];
      else if (w0 <= 0) infl = [[w[1][0], 256]];
      else infl = [[w[0][0], w0], [w[1][0], 256 - w0]];
    }
    for (const [b] of infl) assert(nodeIndex.has(b), `${mesh.name}: weight on bone ${b}, which is not in the skeleton`);
    const v = { p: c.p, n: c.n, infl };
    const k = key({ p: c.p, n: c.n, w: infl.map(([b, x]) => [b, x]) });
    if (!vmap.has(k)) { vmap.set(k, verts.length); verts.push(v); }
    const uk = `${c.uv[0].toFixed(6)},${c.uv[1].toFixed(6)}`;
    if (!uvmap.has(uk)) { uvmap.set(uk, uvs.length); uvs.push(c.uv); }
    return [vmap.get(k), uvmap.get(uk)];
  };
  const tris = mesh.tris.map((t) => t.map(corner));
  // every corner on one bone and at most 10 bones: an unskinned object drawn with node matrices (state 4)
  const single = verts.every((v) => v.infl.length === 1);
  const boneSet = [...new Set(verts.map((v) => v.infl[0][0]))];
  if (single && boneSet.length <= 10 && opts.rigid !== false) return rigidObject(mesh, verts, tris, uvs, boneSet, nodeIndex, opts);
  // groups: rigid per bone, two-bone per ordered pair; split at the limits
  const groups = new Map();
  verts.forEach((v, i) => {
    const gk = v.infl.length === 1 ? `R:${v.infl[0][0]}` : `B:${v.infl[0][0]}:${v.infl[1][0]}`;
    if (!groups.has(gk)) groups.set(gk, []);
    groups.get(gk).push(i);
  });
  const rigid = [], two = [];
  for (const [gk, list] of [...groups].sort((a, b) => (a[0] < b[0] ? -1 : 1))) {
    const lim = gk[0] === 'R' ? RIGID_MAX : TWO_MAX;
    for (let i = 0; i < list.length; i += lim) (gk[0] === 'R' ? rigid : two).push(list.slice(i, i + lim));
  }
  // frac: the largest that holds every coordinate (vanilla 11)
  const maxAbs = Math.max(1e-6, ...verts.flatMap((v) => v.p.map(Math.abs)), 1);
  let frac = 14;
  while (frac > 0 && maxAbs * (1 << frac) > 32000) frac--;
  frac = Math.min(frac, opts.frac ?? 11);
  // layout in the position array
  const slotOf = new Array(verts.length);
  let end = 0;
  const R = [], B = [];
  const place = (list0, isTwo) => {
    // LMSkin::TransformRigid 802DB3DC and TransformBlend 802DB4E8 loop CTR = n - 1 times (bdnz): a group of one vertex
    // would run 2^32 times, so it carries the vertex twice (the second slot is not referenced)
    const list = list0.length === 1 ? [list0[0], list0[0]] : list0;
    const dst = G.a32(end);
    const first = Math.ceil(dst / 12);
    const off = first * 12 - dst;
    list.forEach((vi, k) => { if (slotOf[vi] === undefined) slotOf[vi] = first + k; });
    const src = Buffer.alloc(off + 12 * list.length);
    const w = isTwo ? Buffer.alloc(2 * list.length) : null;
    list.forEach((vi, k) => {
      const v = verts[vi], q = off + 12 * k;
      v.p.forEach((x, c) => src.writeInt16BE(q16(x, frac, `${mesh.name} position`), q + 2 * c));
      v.n.forEach((x, c) => src.writeInt16BE(Math.max(-32768, Math.min(32767, Math.round(x * (1 << frac)))), q + 6 + 2 * c));
      if (w) { w[2 * k] = v.infl[0][1]; w[2 * k + 1] = v.infl[1][1]; }
    });
    const v0 = verts[list[0]];
    if (isTwo) B.push({ dst, off, n: list.length, b0: nodeIndex.get(v0.infl[0][0]), b1: nodeIndex.get(v0.infl[1][0]), src, w });
    else R.push({ dst, off, n: list.length, bone: nodeIndex.get(v0.infl[0][0]), src });
    end = (first + list.length) * 12;
  };
  for (const l of rigid) place(l, false);
  for (const l of two) place(l, true);
  const slots = end / 12;
  assert(slots <= 0xFFFF, `${mesh.name}: ${slots} vertex slots (u16 limit)`);
  assert(uvs.length <= 0xFFFF, `${mesh.name}: ${uvs.length} texture coordinates (u16 limit)`);
  const posData = Buffer.alloc(end);
  for (const g of [...R, ...B]) g.src.copy(posData, g.dst, 0, g.src.length);
  const { uvFrac, uvData } = uvArray(uvs);
  // display lists: triangles, POS / NRM / TEX0 16-bit indices (state 2 0xC3C)
  const textured = mesh.material >= 0;
  const vd = G.vdWord(textured ? [[9, 3], [10, 3], [13, 3]] : [[9, 3], [10, 3]]);
  const lists = [];
  const flat = tris.flat();
  for (let i = 0; i < flat.length; i += CORNERS_PER_LIST) {
    const part = flat.slice(i, i + CORNERS_PER_LIST);
    const per = textured ? 6 : 4;
    const dl = Buffer.alloc(G.a32(3 + per * part.length));
    dl[0] = 0x90; dl.writeUInt16BE(part.length, 1);
    part.forEach(([vi, ui], k) => { const q = 3 + per * k; dl.writeUInt16BE(slotOf[vi], q); dl.writeUInt16BE(slotOf[vi], q + 2); if (textured) dl.writeUInt16BE(ui, q + 4); });
    lists.push(dl);
  }
  const states = [];
  if (textured) states.push({ kind: 1, val: ((mesh.wrap ?? 0x11) << 16) | (mesh.material & 0x1FFF), dl: null });
  states.push({ kind: 3, val: opts.tev ?? 1, dl: null });
  lists.forEach((dl, i) => states.push({ kind: 2, val: vd, dl: i === 0 ? dl : dl }));
  // one state 2 per list (each state carries its own list)
  const ob = { name: `${mesh.name}Shape`, texN: textured ? 1 : 0, flags: mesh.flags ?? opts.flags,
    pos: { cnt: slots, fmt: 0x30 | frac, comps: 6, hext: Buffer.alloc(0), data: posData },
    col: { cnt: 1, fmt: 0x50, comps: 4, hext: Buffer.alloc(0), data: Buffer.from(opts.color ?? [0x7F, 0x7F, 0x7F, 0xFF]) },
    nrm: { cnt: slots, fmt: 0x30 | frac, comps: 6, hext: Buffer.from('41c80000', 'hex'), data: null },
    tex: textured ? [{ cnt: uvs.length, fmt: 0x30 | uvFrac, comps: 2, data: uvData, tpl: opts.tplName, rt: 0 }] : [], texTable: textured,
    states, dispPad: Buffer.alloc(2) };
  const entry = { frac, pad: 0, R, B, A: [], skip: false };
  const used = new Set(verts.flatMap((v) => v.infl.map(([b]) => b)));
  return { ob, entry, used, stats: { verts: verts.length, slots, uvs: uvs.length, tris: tris.length, rigid: R.length, two: B.length, frac } };
}

// rig + base .gmf -> { gmf (parsed form), report }
export function compose(rig, base, opts = {}) {
  const log = opts.log ?? (() => {});
  const body = base.models[0];
  const member = (ext) => body.members.find((m) => m.ext === ext);
  const bact = member('act2').parsed, bgpl = member('gpl2').parsed;
  const stem = member('act2').name.replace(/\.act2$/, '');
  const baseNodes = bact.nodes.map((n) => { const r = G.decodeRest(n.rt); return { name: n.name, parent: n.parent >= 0 ? bact.nodes[n.parent].name : null, pos: r.pos, rot: r.rot }; });
  const nodes = mergeSkeleton(rig, opts.keepBaseNodes === false ? [] : baseNodes, log);
  const nodeIndex = new Map(nodes.map((n, i) => [n.name, i]));
  const bcol = bgpl.objs.find((o) => o.col?.cnt === 1)?.col.data;
  const cull = { none: 0x100, back: 0x200, keep: 0 }[opts.cull ?? 'none'];
  assert(cull !== undefined, `--cull ${opts.cull}: none, back or keep`);
  // textures
  const maxTex = opts.maxTexture ?? 256;
  const imgs = [], texNames = [], alphaOf = [];
  rig.materials.forEach((mt, i) => {
    if (mt.raw) { imgs.push({ hdr: mt.raw.hdr, data: mt.raw.data, pal: null }); alphaOf.push(G.imageInfo({ hdr: mt.raw.hdr }).format === 5); }
    else if (mt.image) {
      const img = shrink(mt.image, maxTex);
      const alpha = hasAlpha(img), format = alpha ? 5 : 14;
      imgs.push({ hdr: G.imageHeader({ width: img.width, height: img.height, format }), data: encodeTexture(img, format), pal: null });
      alphaOf.push(alpha);
      log(`  texture ${i} ${mt.name}: ${mt.image.width}x${mt.image.height} -> ${img.width}x${img.height} ${alpha ? 'RGB5A3' : 'CMPR'}`);
    } else {
      // an untextured material still gets a 8x8 white image so every index names a tag-1 entry
      imgs.push({ hdr: G.imageHeader({ width: 8, height: 8, format: 14 }), data: encodeTexture({ width: 8, height: 8, rgba: Buffer.alloc(256, 255) }, 14), pal: null });
      alphaOf.push(false);
    }
    texNames.push({ index: i, name: mt.name.slice(0, 31) });
  });
  assert(imgs.length <= 255, 'more than 255 textures (one byte per tag-1 index)');
  // objects
  const objs = [], ents = [], links = [], users = new Map(), stats = [];
  for (const mesh of rig.meshes) {
    if (!mesh.tris.length) continue;
    const alpha = mesh.material >= 0 && alphaOf[mesh.material];
    const flags = mesh.flags ?? ((alpha ? 0x010824 : 0x018014) | cull);
    const so = skinnedObject({ ...mesh, flags }, nodeIndex, { flags, tplName: `${stem}.tpl2`, color: opts.color ?? (bcol ? [...bcol] : undefined), frac: opts.frac });
    const k = objs.length;
    objs.push(so.ob);
    if (so.entry) ents.push(so.entry);
    links.push({ name: so.ob.name, geo: k, skin: so.entry ? ents.length - 1 : 0xFFFF });
    for (const b of so.used) { if (!users.has(b)) users.set(b, []); users.get(b).push(so.ob.name); }
    stats.push({ name: so.ob.name, ...so.stats, flags, skinned: !!so.entry });
  }
  assert(ents.length <= 35, `${ents.length} skinned objects (limit 35)`);
  assert(ents.length <= 32, `${ents.length} skin entries (limit 32)`);
  const act = { id: 0, c: 0xC, root: 0, u1: 0, u2: 0, pool0: links.length ? links[links.length - 1].name : '', links,
    nodes: G.relinkNodes(nodes.map((n, i) => ({ name: n.name, parent: n.parent ? nodeIndex.get(n.parent) : -1, rt: G.encodeRest({ pos: n.pos, rot: n.rot, flags: 0xB }),
      geo: -1, id: i, inh: 1, draw: 0, users: users.get(n.name) ?? [] }))) };
  const gpl = { objs, user: G.textureNameChunk(texNames) };
  const tpl = { imgs };
  const skn = { k12: 1, hdr: Buffer.alloc(0x10), ents };
  const newBody = { flag: body.flag, hdr: body.hdr, members: [
    { name: `${stem}.act2`, ext: 'act2', parsed: act }, { name: `${stem}.gpl2`, ext: 'gpl2', parsed: gpl },
    { name: `${stem}.tpl2`, ext: 'tpl2', parsed: tpl }, { name: `${stem}.skn2`, ext: 'skn2', parsed: skn }] };
  const models = opts.bodyOnly ? [newBody] : [newBody, ...base.models.slice(1)];
  const added = nodes.filter((n) => n.from === 'base').map((n) => n.name), fbxOnly = nodes.filter((n) => n.from === 'fbx').map((n) => n.name);
  return { gmf: { models, tail: Buffer.alloc(0) }, report: { nodes: nodes.length, baseOnly: added, rigOnly: fbxOnly, objects: stats, textures: imgs.map((im) => G.imageInfo(im)) } };
}

// Structure checks of a composed (written) .gmf: parses, fixed point, display lists, skin blocks, limits, names.
export function checkComposed(buf, baseNames = []) {
  const p = [];
  const g = G.parseGmf(buf);
  if (!G.writeGmf(g).equals(buf)) p.push('not a fixed point of tools/gmf.mjs');
  const st = {};
  p.push(...G.checkFile(buf, st));
  const body = g.models[0];
  const act = body.members.find((m) => m.ext === 'act2').parsed, gpl = body.members.find((m) => m.ext === 'gpl2').parsed;
  const skn = body.members.find((m) => m.ext === 'skn2')?.parsed, tpl = body.members.find((m) => m.ext === 'tpl2')?.parsed;
  const names = new Set(act.nodes.map((n) => n.name));
  for (const b of baseNames) if (!names.has(b)) p.push(`base node ${b} missing`);
  const linkNames = new Set(act.links.map((l) => l.name));
  for (const n of act.nodes) for (const u of n.users) if (!linkNames.has(u)) p.push(`node ${n.name}: user ${u} names no link`);
  const tagged = new Set(G.textureNames(gpl.user).map((t) => t.index));
  gpl.objs.forEach((ob, i) => {
    for (const s of ob.states ?? []) if (s.kind === 1 && !tagged.has(s.val & 0x1FFF)) p.push(`${ob.name}: texture ${s.val & 0x1FFF} not in the tag-1 table`);
    for (const s of ob.states ?? []) if (s.kind === 1 && (s.val & 0x1FFF) >= (tpl?.imgs.length ?? 0)) p.push(`${ob.name}: texture ${s.val & 0x1FFF} past the .tpl2`);
    if (ob.pos?.comps === 6 && !act.links.some((l) => l.geo === i)) p.push(`${ob.name}: no link`);
  });
  const skinned = gpl.objs.filter((o) => o.pos?.comps === 6).length;
  if (skinned > 35) p.push(`${skinned} skinned objects`);
  if ((skn?.ents.length ?? 0) > 32) p.push(`${skn.ents.length} skin entries`);
  act.links.forEach((l, k) => { const ob = gpl.objs[l.geo]; const want = ob?.pos?.comps === 6 ? gpl.objs.slice(0, l.geo).filter((o) => o.pos?.comps === 6).length : 0xFFFF; if (l.skin !== want) p.push(`link ${k}: skin ${l.skin} (${want} expected)`); });
  for (const E of skn?.ents ?? []) for (const r of E.R) if (r.n > 680) p.push('rigid group over 680');
  for (const E of skn?.ents ?? []) for (const r of [...E.R, ...E.B]) if (r.n < 2) p.push('skin group of fewer than 2 vertices (TransformRigid / TransformBlend loop n - 1 times)');
  for (const E of skn?.ents ?? []) for (const r of E.B) if (r.n > 338) p.push('two-bone group over 338');
  return [...new Set(p)];
}

// ---- round trip (vanilla body -> rig -> compose -> rig) ----

function compareRigs(a, b, fracTol = 1 / 1024) {
  const p = [];
  const bn = new Map(b.bones.map((x) => [x.name, x]));
  for (const x of a.bones) {
    const y = bn.get(x.name);
    if (!y) { p.push(`bone ${x.name} lost`); continue; }
    if (x.parent !== y.parent) p.push(`bone ${x.name}: parent ${y.parent} (${x.parent})`);
    if (x.pos.some((v, i) => Math.abs(v - y.pos[i]) > 1e-5) || x.rot.some((v, i) => Math.abs(v - y.rot[i]) > 1e-5)) p.push(`bone ${x.name}: rest changed`);
  }
  const bm = new Map(b.meshes.map((m) => [m.name, m]));
  let corners = 0, worst = 0, worstW = 0, worstUv = 0;
  for (const m of a.meshes) {
    const n = bm.get(m.name);
    if (!n) { if (m.tris.length) p.push(`mesh ${m.name} lost`); continue; }
    if (n.tris.length !== m.tris.length) { p.push(`mesh ${m.name}: ${n.tris.length} triangles (${m.tris.length})`); continue; }
    m.tris.forEach((t, i) => t.forEach((c, k) => {
      const d = n.tris[i][k];
      corners++;
      worst = Math.max(worst, ...c.p.map((v, j) => Math.abs(v - d.p[j])));
      worstUv = Math.max(worstUv, ...c.uv.map((v, j) => Math.abs(v - d.uv[j])));
      const wa = new Map(c.w.map(([x, w]) => [x, w])), wb = new Map(d.w.map(([x, w]) => [x, w]));
      for (const x of new Set([...wa.keys(), ...wb.keys()])) worstW = Math.max(worstW, Math.abs((wa.get(x) ?? 0) - (wb.get(x) ?? 0)));
    }));
  }
  if (worst > fracTol) p.push(`positions moved by up to ${worst}`);
  if (worstW > 1 / 256 + 1e-9) p.push(`weights changed by up to ${worstW}`);
  if (worstUv > 1 / 4096) p.push(`texture coordinates moved by up to ${worstUv}`);
  return { problems: p, corners, worst, worstW, worstUv };
}

function roundTrip(data, label) {
  const g = G.parseGmf(data);
  const rig = rigFromModel(g.models[0]);
  // vanilla rigid (3-component) objects become skinned ones with weight 1 on their matrix node
  const { gmf } = compose(rig, g, { cull: 'keep' });
  const out = G.writeGmf(gmf);
  const p = checkComposed(out, g.models[0].members.find((m) => m.ext === 'act2').parsed.nodes.map((n) => n.name));
  const back = rigFromModel(G.parseGmf(out).models[0]);
  const cmp = compareRigs(rig, back);
  // textures are copied as they are
  const ti = g.models[0].members.find((m) => m.ext === 'tpl2')?.parsed.imgs ?? [], to = G.parseGmf(out).models[0].members.find((m) => m.ext === 'tpl2').parsed.imgs;
  if (ti.some((im, i) => !im.data.equals(to[i].data))) p.push('texture data changed');
  return { problems: [...p, ...cmp.problems].map((x) => `${label}: ${x}`), corners: cmp.corners, worst: cmp.worst, bytes: [data.length, out.length], textures: ti };
}

function codecError(im) {
  const x = G.imageInfo(im);
  if (x.format !== 14 && x.format !== 5) return null;
  const a = decodeTexture(im.data, x.width, x.height, x.format);
  const enc = encodeTexture(a, x.format);
  if (enc.length !== im.data.length) return { size: true };
  const b = decodeTexture(enc, x.width, x.height, x.format);
  let s = 0;
  for (let i = 0; i < a.rgba.length; i++) s += Math.abs(a.rgba[i] - b.rgba[i]);
  return { format: x.format, mean: s / a.rgba.length, same: enc.equals(im.data) };
}

export function check(apf = DEFAULT_APF, log = console.log) {
  assert(fs.existsSync(apf), `${apf} does not exist`);
  const listing = (await_listing(apf));
  let files = 0, failed = 0, corners = 0, worst = 0;
  const codec = { 14: [], 5: [] };
  for (const f of listing) {
    const m = /^chara\/([a-z0-9]+)_1p_a\.pac$/.exec(f.path);
    if (!m) continue;
    let src;
    try { src = G.loadSource(`vanilla:${m[1]}`, apf); } catch { continue; }
    files++;
    let r;
    try { r = roundTrip(src.data, src.label); } catch (e) { r = { problems: [`${src.label}: ${e.message}`], corners: 0, worst: 0, textures: [] }; }
    corners += r.corners; worst = Math.max(worst, r.worst);
    for (const im of r.textures) { const e = codecError(im); if (e && !e.size) codec[e.format].push(e.mean); else if (e?.size) r.problems.push(`${src.label}: codec size`); }
    if (r.problems.length) { failed++; for (const x of r.problems.slice(0, 3)) log(`FAIL ${x}`); }
  }
  const mean = (l) => (l.length ? (l.reduce((s, v) => s + v, 0) / l.length) : 0);
  const cm = mean(codec[14]), rm = mean(codec[5]), cx = Math.max(0, ...codec[14]), rx = Math.max(0, ...codec[5]);
  log(`gmf-compose --check: ${files} vanilla bodies, ${files - failed} round trips pass; ${corners} triangle corners, largest position change ${worst.toExponential(2)}; ` +
    `codecs: CMPR ${codec[14].length} images mean error ${cm.toFixed(2)} (largest ${cx.toFixed(2)}), RGB5A3 ${codec[5].length} mean ${rm.toFixed(2)} (largest ${rx.toFixed(2)}) per channel`);
  if (cx > 4) { log('FAIL the CMPR re-encode error is over 4 per channel'); failed++; }
  if (rx > 1) { log('FAIL the RGB5A3 re-encode error is over 1 per channel'); failed++; }
  return { ok: files > 0 && failed === 0, files, failed, corners };
}
import { apfListing } from './fsm.mjs';
function await_listing(apf) { return apfListing(apf); }

// ---- self test ----

function syntheticRig() {
  // a vertical strip of 750 quads (1,502 vertices) on two bones, a two-bone band in the middle; one 16x16 texture
  const bones = [{ name: 'origin', parent: null, pos: [0, 0, 0], rot: [0, 0, 0] }, { name: 'Body_Pelvis', parent: 'origin', pos: [0, 0.7, 0], rot: [0, 0, 0] },
    { name: 'Head_Neck', parent: 'Body_Pelvis', pos: [0, 0.4, 0], rot: [0.1, 0, 0.2] }];
  const tris = [];
  const V = (i, s) => { const y = i / 750; const w = y < 0.6 ? [['Body_Pelvis', 1]] : y > 0.8 ? [['Head_Neck', 1]] : [['Body_Pelvis', 0.7], ['Head_Neck', 0.2], ['origin', 0.1]];
    return { p: [s * 0.1, 0.5 + y, 0], n: [0, 0, 1], uv: [s, y], w }; };
  for (let i = 0; i < 750; i++) { const a = V(i, 0), b = V(i, 1), c = V(i + 1, 0), d = V(i + 1, 1); tris.push([a, b, c], [b, d, c]); }
  const rgba = Buffer.alloc(16 * 16 * 4);
  for (let i = 0; i < 256; i++) { rgba[4 * i] = (i & 15) * 16; rgba[4 * i + 1] = (i >> 4) * 16; rgba[4 * i + 2] = 128; rgba[4 * i + 3] = 255; }
  return { bones, materials: [{ name: 'synth', image: { width: 16, height: 16, rgba }, raw: null }], meshes: [{ name: 'strip', material: 0, tris }] };
}
function syntheticBase() {
  const nodes = G.relinkNodes([
    { name: 'origin', parent: -1, rt: G.encodeRest({}), geo: -1, id: 0, inh: 1, draw: 0, users: [] },
    { name: 'hang', parent: 0, rt: G.encodeRest({ pos: [0, 0.72, 0.38] }), geo: -1, id: 1, inh: 1, draw: 0, users: [] },
    { name: 'Body_Pelvis', parent: 0, rt: G.encodeRest({ pos: [0, 0.7, 0] }), geo: -1, id: 2, inh: 1, draw: 0, users: [] },
    { name: 'Head_End', parent: 2, rt: G.encodeRest({ pos: [0, 0.6, 0] }), geo: -1, id: 3, inh: 1, draw: 0, users: [] }]);
  return { models: [{ flag: 0, hdr: Buffer.alloc(0x1C), members: [{ name: 'syn.act2', ext: 'act2', parsed: { id: 0, c: 0xC, root: 0, u1: 0, u2: 0, nodes, links: [], pool0: '' } },
    { name: 'syn.gpl2', ext: 'gpl2', parsed: { objs: [], user: null } }] }, { flag: 1, hdr: Buffer.alloc(0x1C), members: [{ name: 'syn_dhit.act2', ext: 'act2', parsed: { id: 0, c: 0xC, root: 0, u1: 0, u2: 0, nodes: G.relinkNodes([{ name: 'atk_dumy', parent: -1, rt: G.encodeRest({}), geo: -1, id: 0, inh: 1, draw: 0, users: [] }]), links: [], pool0: '' } }] }], tail: Buffer.alloc(0) };
}
export function selftest({ apf = DEFAULT_APF, fbx = null, base = null, rename = {}, log = console.log } = {}) {
  const p = [];
  // composer on the synthetic rig
  const rig = syntheticRig(), sb = syntheticBase();
  const { gmf, report } = compose(rig, sb, {});
  const buf = G.writeGmf(gmf);
  p.push(...checkComposed(buf, ['origin', 'hang', 'Body_Pelvis', 'Head_End']).map((x) => `synthetic: ${x}`));
  const g = G.parseGmf(buf);
  const E = g.models[0].members.find((m) => m.ext === 'skn2').parsed.ents[0];
  if (E.R.length < 3) p.push(`synthetic: ${E.R.length} rigid groups (a 680 split expected)`);
  if (E.R.some((r) => r.n > 680) || E.B.some((r) => r.n > 338)) p.push('synthetic: group over the limit');
  if (!E.B.length || E.B.some((r) => { for (let i = 0; i < r.n; i++) if (r.w[2 * i] + r.w[2 * i + 1] !== 256) return true; return false; })) p.push('synthetic: two-bone weights');
  const w0 = E.B[0] ? E.B[0].w[0] : 0;
  if (Math.abs(w0 - Math.round(0.7 / 0.9 * 256)) > 1) p.push(`synthetic: weight ${w0} (the two largest renormalised: ${Math.round(0.7 / 0.9 * 256)})`);
  const back = rigFromModel(g.models[0]);
  const cmp = compareRigs({ ...rig, meshes: rig.meshes.map((m) => ({ ...m, tris: m.tris.map((t) => t.map((c) => ({ ...c, w: (() => { const w = [...c.w].sort((a, b) => b[1] - a[1]).slice(0, 2); const s = w.reduce((q, x) => q + x[1], 0); return w.map(([b, x]) => [b, x / s]); })() }))) })) }, back);
  p.push(...cmp.problems.map((x) => `synthetic: ${x}`));
  if (report.baseOnly.join(' ') !== 'hang Head_End' || g.models.length !== 2) p.push(`synthetic: base nodes ${report.baseOnly.join(' ')}, ${g.models.length} models`);
  // rest decomposition
  const rr = restFromMatrix(matrixFromRest({ pos: [1, 2, 3], rot: [0.3, -0.2, 1.1] }));
  if (rr.rot.some((v, i) => Math.abs(v - [0.3, -0.2, 1.1][i]) > 1e-9)) p.push('rest decomposition');
  // PNG and codecs
  const png = readPng(gx.writePng(rig.materials[0].image));
  if (!Buffer.from(png.rgba).equals(rig.materials[0].image.rgba)) p.push('PNG reader');
  const enc = encodeTexture(png, 14), dec = decodeTexture(enc, 16, 16, 14);
  if (enc.length !== 128) p.push('CMPR size');
  let err = 0; for (let i = 0; i < dec.rgba.length; i++) if (i % 4 !== 3) err = Math.max(err, Math.abs(dec.rgba[i] - png.rgba[i]));
  if (err > 40) p.push(`CMPR error ${err}`);   // a 2-D gradient: CMPR holds one colour line per 4x4 block
  const e5 = encodeTexture(png, 5), d5 = decodeTexture(e5, 16, 16, 5);
  let err5 = 0; for (let i = 0; i < d5.rgba.length; i++) err5 = Math.max(err5, Math.abs(d5.rgba[i] - png.rgba[i]));
  if (e5.length !== 512 || err5 > 8) p.push(`RGB5A3 error ${err5}`);
  log(`      synthetic: ${buf.length} bytes, ${E.R.length} rigid + ${E.B.length} two-bone groups, ${cmp.corners} corners; PNG, CMPR (max ${err}), RGB5A3 (max ${err5})`);
  if (fs.existsSync(apf)) {
    const src = G.loadSource('vanilla:nam', apf);
    const r = roundTrip(src.data, src.label);
    p.push(...r.problems);
    log(`      ${src.label}: round trip ${r.corners} corners, largest position change ${r.worst.toExponential(2)}; ${r.bytes[0]} -> ${r.bytes[1]} bytes`);
  } else log(`      ${apf} not found: the disc part skipped`);
  if (fbx && base) {
    const b = G.loadSource(base, apf);
    const bg = G.parseGmf(b.data);
    const bact = bg.models[0].members.find((m) => m.ext === 'act2').parsed;
    const bp = G.decodeRest(bact.nodes.find((n) => n.name === 'Body_Pelvis').rt).pos[1];
    const frig = rigFromFbx(fbx, { pelvisHeight: bp, rename });
    const out = G.writeGmf(compose(frig, bg, {}).gmf);
    p.push(...checkComposed(out, bact.nodes.map((n) => n.name)).map((x) => `${path.basename(fbx)}: ${x}`));
    // the pelvis stands at the base's height, and the mesh on the floor (its lowest vertex within 5 cm of y = 0)
    const cg = G.parseGmf(out), cact = cg.models[0].members.find((m) => m.ext === 'act2').parsed;
    const cp = G.decodeRest(cact.nodes.find((n) => n.name === 'Body_Pelvis').rt).pos[1];
    if (Math.abs(cp - bp) > 1e-3) p.push(`${path.basename(fbx)}: Body_Pelvis rest y ${cp} (base ${bp})`);
    const low = Math.min(...G.meshView(cg.models[0]).objects.flatMap((o) => o.tris.flat().map((c) => c.p[1])));
    if (Math.abs(low) > 0.05) p.push(`${path.basename(fbx)}: lowest vertex at y ${low}`);
    log(`      ${path.basename(fbx)} on ${base}: ${out.length} bytes`);
  }
  return p;
}

// ---- command line ----

function parseList(v) { return v ? v.split(',').map((x) => x.trim()).filter(Boolean) : null; }
function parseMap(v) { const m = {}; for (const kv of parseList(v) ?? []) { const [a, b] = kv.split('='); assert(a && b, `--rename ${kv}: a=b`); m[a] = b; } return m; }

function main(argv) {
  const opt = (name) => { const i = argv.indexOf(name); if (i < 0) return undefined; const v = argv[i + 1]; argv.splice(i, 2); return v; };
  const flag = (name) => { const i = argv.indexOf(name); if (i < 0) return false; argv.splice(i, 1); return true; };
  const apf = path.resolve(opt('--apf') ?? DEFAULT_APF);
  const fbx = opt('--fbx'), base = opt('--base'), out = opt('--out'), textures = opt('--textures');
  const rename = parseMap(opt('--rename')), drop = parseList(opt('--drop')), keep = parseList(opt('--keep'));
  const scale = opt('--scale'), maxTexture = opt('--max-texture'), cull = opt('--cull');
  const report = flag('--report');
  const [mode] = argv;
  if (mode === '--check') return check(apf).ok ? 0 : 1;
  if (mode === '--selftest') {
    const p = selftest({ apf, fbx, base, rename });
    for (const x of p) console.log(`FAIL ${x}`);
    console.log(`gmf-compose --selftest: ${p.length ? 'FAIL' : 'pass'}`);
    return p.length ? 1 : 0;
  }
  if (fbx && base && out && !mode) {
    const lines = [];
    const log = (s) => lines.push(s);
    const b = G.loadSource(base, apf);
    const bg = G.parseGmf(b.data);
    const bact = bg.models[0].members.find((m) => m.ext === 'act2').parsed;
    const pel = bact.nodes.find((n) => n.name === 'Body_Pelvis');
    assert(pel, `${base}: the body has no Body_Pelvis`);
    const rig = rigFromFbx(fbx, { rename, drop: drop ?? undefined, keep, textures, scale: scale ? Number(scale) : null, pelvisHeight: G.decodeRest(pel.rt).pos[1], log });
    const res = compose(rig, bg, { maxTexture: maxTexture ? Number(maxTexture) : 256, cull: cull ?? 'none', log });
    const buf = G.writeGmf(res.gmf);
    const bad = checkComposed(buf, bact.nodes.map((n) => n.name));
    fs.mkdirSync(path.dirname(path.resolve(out)), { recursive: true });
    fs.writeFileSync(out, buf);
    const r = res.report;
    console.log(`gmf-compose: ${out} ${buf.length} bytes (base ${b.label} ${b.data.length}); body ${r.nodes} nodes (${r.baseOnly.length} from the base only, ${r.rigOnly.length} from the FBX only), ` +
      `${r.objects.length} objects, ${r.objects.reduce((s, o) => s + o.tris, 0)} triangles, ${r.objects.reduce((s, o) => s + o.verts, 0)} vertices (${r.objects.filter((o) => o.skinned).length} skinned objects), ${r.textures.length} textures; ${bad.length ? `${bad.length} problem(s)` : 'checks pass'}`);
    if (report) {
      for (const l of lines) console.log(l);
      console.log(`  base-only nodes: ${r.baseOnly.join(' ')}`);
      console.log(`  fbx-only nodes: ${r.rigOnly.join(' ')}`);
      for (const o of r.objects) console.log(`  ${o.name}: ${o.tris} tris, ${o.verts} vertices, ${o.uvs} uvs, ${o.skinned ? `skinned: ${o.slots} slots, ${o.rigid} rigid + ${o.two} two-bone groups` : `unskinned on ${o.nodes} node(s)`}, frac ${o.frac}, flags ${hex(o.flags, 6)}`);
      r.textures.forEach((t, i) => console.log(`  texture ${i}: ${t.width}x${t.height} format ${t.format}`));
    }
    for (const x of bad) console.log(`PROBLEM ${x}`);
    return bad.length ? 1 : 0;
  }
  console.error(USAGE.join('\n'));
  return 2;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  try { process.exitCode = main(process.argv.slice(2)); } catch (e) { console.error(`gmf-compose: ${e instanceof ComposeError || e instanceof G.GmfError ? e.message : e.stack}`); process.exitCode = 1; }
}
