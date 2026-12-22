// Builds the shader setup list shipped inside the game (runtime/src/initial_pipelines.bin) from one or more
// pipeline_cache.db files, so a player's PC can compile the shaders in the background before a scene needs them.
//   node tools/make-pipeline-seed.mjs [--fresh] <pipeline_cache.db> ...
// The current list is kept and extended; --fresh starts from the given files only. Only setups of the newest config
// version found are written, so after a change of aurora's PipelineConfig use --fresh with newly recorded caches.
// A setup is GX render state (vertex layout, TEV stages, blending) and holds no shader code and no game data.
// File: one zstd frame of records { u32 type, u32 configVersion, u64 hash, u32 firstFrameUsed, u32 size, config[size] },
// little endian, sorted by firstFrameUsed, type and hash. Read by load_embedded_pipelines (aurora gfx/pipeline_cache.cpp).
import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import { DatabaseSync } from 'node:sqlite';
import { fileURLToPath } from 'node:url';

const OUT = path.join(path.dirname(fileURLToPath(import.meta.url)), '..', 'runtime', 'src', 'initial_pipelines.bin');
const args = process.argv.slice(2);
const fresh = args.includes('--fresh');
const files = args.filter((a) => a !== '--fresh');
if (!files.length) { console.error('usage: node tools/make-pipeline-seed.mjs [--fresh] <pipeline_cache.db> ...'); process.exit(2); }

const rows = new Map();
function add(type, version, hash, frame, config) {
  const key = `${type}:${hash}`;
  const old = rows.get(key);
  if (!old || version > old.version) rows.set(key, { type, version, hash, frame, config });
  else old.frame = Math.min(old.frame, frame);
}
if (!fresh && fs.existsSync(OUT)) {
  const raw = zlib.zstdDecompressSync(fs.readFileSync(OUT));
  for (let at = 0; at < raw.length;) {
    const size = raw.readUInt32LE(at + 20);
    add(raw.readUInt32LE(at), raw.readUInt32LE(at + 4), raw.readBigUInt64LE(at + 8), raw.readUInt32LE(at + 16), raw.subarray(at + 24, at + 24 + size));
    at += 24 + size;
  }
}
for (const file of files) {
  const db = new DatabaseSync(file);
  const query = db.prepare('SELECT type, hash, config_version, config, first_frame_used FROM pipeline_cache');
  query.setReadBigInts(true);
  const before = rows.size;
  for (const r of query.all()) add(Number(r.type), Number(r.config_version), BigInt.asUintN(64, r.hash), Number(r.first_frame_used), Buffer.from(r.config));
  db.close();
  console.log(`${file}: ${rows.size - before} new`);
}
const newest = new Map();
for (const r of rows.values()) newest.set(r.type, Math.max(newest.get(r.type) ?? 0, r.version));
const list = [...rows.values()].filter((r) => r.version === newest.get(r.type))
  .sort((a, b) => a.frame - b.frame || a.type - b.type || (a.hash < b.hash ? -1 : 1));
const raw = Buffer.concat(list.flatMap((r) => {
  const head = Buffer.alloc(24);
  head.writeUInt32LE(r.type, 0); head.writeUInt32LE(r.version, 4); head.writeBigUInt64LE(r.hash, 8);
  head.writeUInt32LE(r.frame, 16); head.writeUInt32LE(r.config.length, 20);
  return [head, r.config];
}));
const packed = zlib.zstdCompressSync(raw, { params: { [zlib.constants.ZSTD_c_compressionLevel]: 19, [zlib.constants.ZSTD_c_contentSizeFlag]: 1 }, pledgedSrcSize: raw.length });
fs.mkdirSync(path.dirname(OUT), { recursive: true });
fs.writeFileSync(OUT, packed);
console.log(`${OUT}: ${list.length} setups, ${raw.length} bytes, ${packed.length} packed`);
