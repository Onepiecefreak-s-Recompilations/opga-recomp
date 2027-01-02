// fbx: a reader of binary FBX files (7.x) for tools/gmf-compose.mjs: the node tree, the scene (models with their
// local and global transforms, meshes with polygons, normals, UVs, colours and materials, skin clusters, the bind pose)
// in the file's own units. It reads only; ASCII FBX is refused.
//
//   import { readFbx, fbxScene } from './fbx.mjs';
//   readFbx(buffer)  -> { version, top: [{ name, props, children }] }
//   fbxScene(buffer) -> { models, meshes, materials, textures, settings }
//
// The node reader is the one of programs/ModResearch/fbx-cardass/fbxinfo.mjs (session 1362becf), which read all ten
// Cardass files; the scene part follows the FBX SDK conventions (Lcl Translation / Rotation / Scaling with
// Pre- / PostRotation, pivots and offsets, rotation order; layer elements ByPolygonVertex / ByControlPoint / ByPolygon /
// AllSame with Direct or IndexToDirect references; Skin deformers with Cluster Indexes / Weights / Transform /
// TransformLink). Matrices are column-major 4x4 arrays (m[c * 4 + r]) acting on column vectors.
import zlib from 'node:zlib';

export class FbxError extends Error {}

export function readFbx(buf) {
  if (buf.toString('latin1', 0, 18) !== 'Kaydara FBX Binary') throw new FbxError('not a binary FBX file (ASCII FBX is not read)');
  const version = buf.readUInt32LE(23);
  const wide = version >= 7500;
  let pos = 27;
  function readProp() {
    const t = String.fromCharCode(buf[pos]); pos++;
    switch (t) {
      case 'Y': { const v = buf.readInt16LE(pos); pos += 2; return v; }
      case 'C': { const v = buf[pos] !== 0; pos += 1; return v; }
      case 'I': { const v = buf.readInt32LE(pos); pos += 4; return v; }
      case 'F': { const v = buf.readFloatLE(pos); pos += 4; return v; }
      case 'D': { const v = buf.readDoubleLE(pos); pos += 8; return v; }
      case 'L': { const v = buf.readBigInt64LE(pos); pos += 8; return v; }
      case 'S': case 'R': {
        const n = buf.readUInt32LE(pos); pos += 4;
        const s = buf.subarray(pos, pos + n); pos += n;
        return t === 'S' ? s.toString('utf8') : Buffer.from(s);
      }
      case 'f': case 'd': case 'l': case 'i': case 'b': {
        const len = buf.readUInt32LE(pos), enc = buf.readUInt32LE(pos + 4), clen = buf.readUInt32LE(pos + 8);
        pos += 12;
        let data = buf.subarray(pos, pos + clen); pos += clen;
        if (enc === 1) data = zlib.inflateSync(data);
        const sz = { f: 4, d: 8, l: 8, i: 4, b: 1 }[t];
        const out = new Array(len);
        for (let k = 0; k < len; k++) {
          const o = k * sz;
          out[k] = t === 'f' ? data.readFloatLE(o) : t === 'd' ? data.readDoubleLE(o)
            : t === 'l' ? data.readBigInt64LE(o) : t === 'i' ? data.readInt32LE(o) : data[o];
        }
        return out;
      }
      default: throw new FbxError(`property type ${t} at ${pos - 1}`);
    }
  }
  function readNode() {
    const end = wide ? Number(buf.readBigUInt64LE(pos)) : buf.readUInt32LE(pos);
    const nprops = wide ? Number(buf.readBigUInt64LE(pos + 8)) : buf.readUInt32LE(pos + 4);
    pos += wide ? 24 : 12;
    const nlen = buf[pos]; pos++;
    const name = buf.toString('latin1', pos, pos + nlen); pos += nlen;
    if (end === 0) return null;
    const props = [];
    for (let k = 0; k < nprops; k++) props.push(readProp());
    const children = [];
    while (pos < end) { const c = readNode(); if (c) children.push(c); }
    pos = end;
    return { name, props, children };
  }
  const top = [];
  while (pos < buf.length - 160) { const n = readNode(); if (!n) break; top.push(n); }
  return { version, top };
}

const child = (n, name) => n?.children.find((c) => c.name === name);
const kids = (n, name) => n?.children.filter((c) => c.name === name) ?? [];
// "Name\0\x01Class" -> "Name"
export const objName = (s) => String(s).split('\0')[0].replace(/^(Model|Geometry|Material|Texture|Deformer|SubDeformer|Pose)::/, '');

function props70(n) {
  const P = {};
  const p = child(n, 'Properties70');
  if (p) for (const c of p.children) P[c.props[0]] = c.props.length > 5 ? c.props.slice(4) : c.props[4];
  return P;
}

// ---- 4x4 matrices (column-major) ----

export const ident = () => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
export function mul(a, b) {
  const o = new Array(16).fill(0);
  for (let c = 0; c < 4; c++) for (let r = 0; r < 4; r++) { let s = 0; for (let k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k]; o[c * 4 + r] = s; }
  return o;
}
export const translate = ([x, y, z]) => [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1];
export const scale = ([x, y, z]) => [x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1];
const rx = (a) => { const c = Math.cos(a), s = Math.sin(a); return [1, 0, 0, 0, 0, c, s, 0, 0, -s, c, 0, 0, 0, 0, 1]; };
const ry = (a) => { const c = Math.cos(a), s = Math.sin(a); return [c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, 0, 0, 0, 1]; };
const rz = (a) => { const c = Math.cos(a), s = Math.sin(a); return [c, s, 0, 0, -s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]; };
const D2R = Math.PI / 180;
// FBX euler rotation in degrees; order 0 = XYZ (x applied first: M = Rz * Ry * Rx), 1 XZY, 2 YZX, 3 YXZ, 4 ZXY, 5 ZYX.
export function eulerDeg([x, y, z], order = 0) {
  const X = rx(x * D2R), Y = ry(y * D2R), Z = rz(z * D2R);
  const seq = [[X, Y, Z], [X, Z, Y], [Y, Z, X], [Y, X, Z], [Z, X, Y], [Z, Y, X]][order] ?? [X, Y, Z];
  return mul(seq[2], mul(seq[1], seq[0]));
}
export function invert(m) {
  const inv = new Array(16);
  inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
  inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
  inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
  inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
  inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
  inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
  inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
  inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
  inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
  inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
  inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
  inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
  inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
  inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
  inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
  inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
  const det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
  if (Math.abs(det) < 1e-30) throw new FbxError('singular matrix');
  return inv.map((v) => v / det);
}
export const apply = (m, [x, y, z], w = 1) => [0, 1, 2].map((r) => m[r] * x + m[4 + r] * y + m[8 + r] * z + m[12 + r] * w);

// ---- the scene ----

const vec = (v, d) => (Array.isArray(v) && v.length >= 3 ? v.slice(0, 3).map(Number) : d);

// Local transform of a model after the FBX SDK:
// T * Roff * Rp * Rpre * R * Rpost^-1 * Rp^-1 * Soff * Sp * S * Sp^-1.
function localMatrix(P) {
  const T = vec(P['Lcl Translation'], [0, 0, 0]), R = vec(P['Lcl Rotation'], [0, 0, 0]), S = vec(P['Lcl Scaling'], [1, 1, 1]);
  const pre = vec(P.PreRotation, [0, 0, 0]), post = vec(P.PostRotation, [0, 0, 0]);
  const rp = vec(P.RotationPivot, [0, 0, 0]), roff = vec(P.RotationOffset, [0, 0, 0]);
  const sp = vec(P.ScalingPivot, [0, 0, 0]), soff = vec(P.ScalingOffset, [0, 0, 0]);
  const order = Number(P.RotationOrder ?? 0);
  const neg = (v) => v.map((x) => -x);
  let m = translate(T);
  m = mul(m, translate(roff)); m = mul(m, translate(rp));
  m = mul(m, eulerDeg(pre, 0)); m = mul(m, eulerDeg(R, order)); m = mul(m, invert(eulerDeg(post, 0)));
  m = mul(m, translate(neg(rp))); m = mul(m, translate(soff)); m = mul(m, translate(sp)); m = mul(m, scale(S)); m = mul(m, translate(neg(sp)));
  return m;
}

// Layer element value per polygon vertex (pvIndex) / control point (cp) / polygon (poly).
function layer(el, valuesName, indexName, width) {
  if (!el) return null;
  const mapping = String(child(el, 'MappingInformationType')?.props[0] ?? 'ByPolygonVertex');
  const ref = String(child(el, 'ReferenceInformationType')?.props[0] ?? 'Direct');
  const values = child(el, valuesName)?.props[0] ?? [];
  const index = child(el, indexName)?.props[0] ?? null;
  const at = (k) => { const j = ref === 'IndexToDirect' && index ? index[k] : k; return values.slice(j * width, j * width + width); };
  return { mapping, get: (pv, cp, poly) => at(mapping === 'ByPolygonVertex' || mapping === 'ByPolygonVertices' ? pv
    : mapping === 'ByControlPoint' || mapping === 'ByVertice' || mapping === 'ByVertex' ? cp : mapping === 'ByPolygon' ? poly : 0), name: String(child(el, 'Name')?.props[0] ?? '') };
}

export function fbxScene(buf) {
  const { version, top } = readFbx(buf);
  const get = (name) => top.find((n) => n.name === name);
  const objs = get('Objects');
  if (!objs) throw new FbxError('no Objects section');
  const gs = props70(get('GlobalSettings'));
  const byId = new Map(objs.children.map((o) => [o.props[0], o]));
  const conns = (get('Connections')?.children ?? []).map((c) => ({ kind: c.props[0], src: c.props[1], dst: c.props[2], prop: c.props[3] }));
  const srcOf = (dst, type) => conns.filter((c) => c.dst === dst && byId.get(c.src)?.name === type).map((c) => c.src);
  const dstOf = (src, type) => conns.filter((c) => c.src === src && byId.get(c.dst)?.name === type).map((c) => c.dst);

  // models
  const models = new Map();
  for (const o of objs.children.filter((x) => x.name === 'Model')) {
    const P = props70(o);
    models.set(o.props[0], { id: o.props[0], name: objName(o.props[1]), type: String(o.props[2]), P, local: localMatrix(P), parent: null, children: [],
      visible: P.Visibility === undefined ? true : Number(P.Visibility) !== 0 });
  }
  for (const m of models.values()) {
    const par = dstOf(m.id, 'Model')[0];
    if (par !== undefined && models.has(par)) { m.parent = par; models.get(par).children.push(m.id); }
  }
  const globalOf = (m) => { if (!m.global) m.global = m.parent !== null ? mul(globalOf(models.get(m.parent)), m.local) : m.local; return m.global; };
  for (const m of models.values()) globalOf(m);

  // bind pose
  const bindPose = new Map();
  for (const pose of objs.children.filter((o) => o.name === 'Pose' && String(o.props[2]) === 'BindPose')) {
    for (const pn of kids(pose, 'PoseNode')) {
      const node = child(pn, 'Node')?.props[0], mx = child(pn, 'Matrix')?.props[0];
      if (node !== undefined && mx) bindPose.set(node, mx.map(Number));
    }
  }

  // textures and materials
  const textures = new Map();
  for (const t of objs.children.filter((o) => o.name === 'Texture')) {
    textures.set(t.props[0], { id: t.props[0], name: objName(t.props[1]), file: String(child(t, 'RelativeFilename')?.props[0] ?? child(t, 'FileName')?.props[0] ?? ''),
      absolute: String(child(t, 'FileName')?.props[0] ?? '') });
  }
  const materials = new Map();
  for (const mt of objs.children.filter((o) => o.name === 'Material')) {
    const P = props70(mt);
    const tex = conns.filter((c) => c.dst === mt.props[0] && textures.has(c.src)).map((c) => ({ prop: c.prop, texture: textures.get(c.src) }));
    const diffuse = tex.find((t) => /Diffuse/i.test(String(t.prop))) ?? tex[0] ?? null;
    materials.set(mt.props[0], { id: mt.props[0], name: objName(mt.props[1]), texture: diffuse?.texture ?? null, textures: tex,
      diffuseColor: vec(P.DiffuseColor ?? P.Diffuse, null), opacity: P.Opacity !== undefined ? Number(P.Opacity) : null, P });
  }

  // meshes
  const meshes = [];
  for (const g of objs.children.filter((o) => o.name === 'Geometry' && String(o.props[2]) === 'Mesh')) {
    const modelId = dstOf(g.props[0], 'Model')[0];
    const model = models.get(modelId) ?? null;
    const verts = child(g, 'Vertices')?.props[0] ?? [];
    const pvi = child(g, 'PolygonVertexIndex')?.props[0] ?? [];
    const cps = [];
    for (let i = 0; i + 2 < verts.length; i += 3) cps.push([verts[i], verts[i + 1], verts[i + 2]]);
    const normal = layer(child(g, 'LayerElementNormal'), 'Normals', 'NormalsIndex', 3);
    const uvs = kids(g, 'LayerElementUV').map((u) => layer(u, 'UV', 'UVIndex', 2));
    const color = layer(child(g, 'LayerElementColor'), 'Colors', 'ColorIndex', 4);
    const matEl = child(g, 'LayerElementMaterial');
    const matMap = matEl ? String(child(matEl, 'MappingInformationType')?.props[0] ?? 'AllSame') : 'AllSame';
    const matIdx = matEl ? child(matEl, 'Materials')?.props[0] ?? [0] : [0];
    const mats = model ? conns.filter((c) => c.dst === modelId && materials.has(c.src)).map((c) => materials.get(c.src)) : [];
    const polys = [];
    let cur = [], pv = 0;
    for (const v of pvi) {
      const cp = v < 0 ? ~v : v;
      cur.push({ cp, pv });
      pv++;
      if (v < 0) {
        const pi = polys.length;
        const mi = matMap === 'AllSame' ? matIdx[0] ?? 0 : matIdx[pi] ?? 0;
        polys.push({ material: mats[mi] ?? null, corners: cur.map(({ cp: c, pv: p }) => ({ cp: c, n: normal ? normal.get(p, c, pi) : null,
          uv: uvs.map((u) => u.get(p, c, pi)), color: color ? color.get(p, c, pi) : null })) });
        cur = [];
      }
    }
    // skin
    const clusters = [];
    for (const d of srcOf(g.props[0], 'Deformer')) {
      const dn = byId.get(d);
      if (String(dn.props[2]) !== 'Skin') continue;
      for (const cl of srcOf(d, 'Deformer')) {
        const cn = byId.get(cl);
        const bone = srcOf(cl, 'Model')[0];
        clusters.push({ name: objName(cn.props[1]), bone: models.get(bone) ?? null, indexes: child(cn, 'Indexes')?.props[0] ?? [], weights: child(cn, 'Weights')?.props[0] ?? [],
          transform: child(cn, 'Transform')?.props[0]?.map(Number) ?? null, transformLink: child(cn, 'TransformLink')?.props[0]?.map(Number) ?? null });
      }
    }
    const blendShapes = srcOf(g.props[0], 'Deformer').filter((d) => String(byId.get(d).props[2]) === 'BlendShape').length;
    meshes.push({ id: g.props[0], name: model?.name ?? objName(g.props[1]), model, cps, polys, uvNames: uvs.map((u) => u.name), hasNormals: !!normal,
      hasColors: !!color, clusters, blendShapes, materials: mats });
  }
  return { version, settings: gs, models, meshes, materials, textures, bindPose };
}
