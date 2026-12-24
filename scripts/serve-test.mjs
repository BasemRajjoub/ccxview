// ccxview --serve through vscode/dataserver.js:  node scripts/serve-test.mjs CCXVIEW MODEL.frd
import { createRequire } from 'node:module';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import assert from 'node:assert';

const { serve } = createRequire(import.meta.url)('../vscode/dataserver.js');
const [exe, model] = process.argv.slice(2).map(a => path.resolve(a));
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ccx-serve-'));
try {
  const frd = path.join(dir, 'm.frd');
  fs.copyFileSync(model, frd);
  const s = await serve(exe, frd, dir);
  assert.strictEqual(fs.statSync(s.index.path).size, s.index.bytes);
  const t0 = Date.now();
  const a = await s.get(0), b = await s.get(0);
  assert.strictEqual(fs.statSync(a.path).size, a.bytes);
  assert.strictEqual(a.bytes % (s.index.nodes * 4), 0);
  assert.strictEqual(b.bytes, a.bytes);
  console.log(`index ${s.index.bytes} B, field 0 ${a.bytes} B in ${Date.now() - t0} ms`);
  await assert.rejects(s.get(1e9), /no such field/);
  fs.appendFileSync(frd, 'x');
  await assert.rejects(s.get(1), /changed/);
  s.dispose();
  await assert.rejects(s.get(2));
  await assert.rejects(serve(exe, path.join(dir, 'none.frd'), dir), /cannot open|stopped/);
  console.log('serve: ok');
} finally {
  fs.rmSync(dir, { recursive: true, force: true });
}
