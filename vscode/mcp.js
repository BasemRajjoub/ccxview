#!/usr/bin/env node
// MCP server (stdio, no dependencies) for ccxview. Everything runs the native
// program hidden and in the background, except ccxview_show,
// ccxview_view_screenshot and ccxview_logs, which talk to the extension in an
// open VS Code.
// Answers are kept short on purpose: they are read by a language model.
const fs = require('fs');
const os = require('os');
const path = require('path');
const http = require('http');
const crypto = require('crypto');
const readline = require('readline');
const { execFile, execFileSync, spawn } = require('child_process');

const HOME = path.join(os.homedir(), '.ccxview-vscode');
const VERSION = '0.3.3';

function executable() {
  if (process.env.CCXVIEW_EXE) return process.env.CCXVIEW_EXE;
  let cfg;
  try { cfg = JSON.parse(fs.readFileSync(path.join(HOME, 'config.json'), 'utf8')); } catch { return 'ccxview'; }
  if (cfg.executable) return cfg.executable;
  throw new Error(`the ccxview extension has no native ccxview for ${cfg.platform || process.platform + '-' + process.arch} ` +
    '(there are: Windows x64, Linux x64, macOS Apple Silicon). Build ccxview and set the VS Code setting ' +
    '"ccxview.executable" (or the CCXVIEW_EXE environment variable) to it. ccxview_show works without it.');
}

// a vsix packed on Windows carries no exec bit; a vsix downloaded on macOS may be quarantined
const prepared = new Set();
function prepare(exe) {
  if (prepared.has(exe) || process.platform === 'win32' || !path.isAbsolute(exe) || !fs.existsSync(exe)) return;
  prepared.add(exe);
  try { fs.accessSync(exe, fs.constants.X_OK); } catch { try { fs.chmodSync(exe, 0o755); } catch {} }
  if (process.platform === 'darwin') try { execFileSync('xattr', ['-d', 'com.apple.quarantine', exe], { stdio: 'ignore' }); } catch {}
}

// Linux: ccxview draws through X11/GLX. Pictures are made on a private Xvfb (no
// window on the user's desktop), else on $DISPLAY (CCXVIEW_HEADLESS keeps the window off the
// screen there), else there is nothing to draw on.
let xvfb = null;
function display() {
  if (process.platform !== 'linux') return Promise.resolve(undefined);
  return xvfb ||= new Promise(res => {
    const fallback = () => { xvfb = null; res(process.env.DISPLAY || null); };
    let x;
    try {
      x = spawn('Xvfb', ['-displayfd', '3', '-screen', '0', '3840x2400x24', '-nolisten', 'tcp'],
        { stdio: ['ignore', 'ignore', 'ignore', 'pipe'] });
    } catch { return fallback(); }
    let got = '', done = false;
    const finish = d => {
      if (done) return;
      done = true;
      clearTimeout(timer);
      x.stdio[3].destroy();
      x.unref();
      if (d) { xvfb = Promise.resolve(d); res(d); } else fallback();
    };
    const timer = setTimeout(() => { x.kill(); finish(null); }, 15000);
    x.stdio[3].on('data', s => { got += s; if (/\n/.test(got)) finish(':' + got.trim()); });
    x.on('error', () => finish(null));
    x.on('exit', () => { xvfb = null; finish(null); });
    const stop = () => { try { x.kill(); } catch {} };
    process.on('exit', stop);
  });
}
for (const s of ['SIGINT', 'SIGTERM', 'SIGHUP']) process.on(s, () => process.exit(0));

const NO_DISPLAY = 'ccxview needs an X display to render on Linux, and there is none: install Xvfb ' +
  '(Debian/Ubuntu: sudo apt install xvfb; Fedora: sudo dnf install xorg-x11-server-Xvfb; Arch: sudo pacman -S xorg-server-xvfb), ' +
  'or run the agent inside a desktop session that has DISPLAY set. ccxview_info and ccxview_help work without one.';

// a few ccxview at a time: each one loads a model and opens a GL context
let running = 0;
const queue = [];
async function slot(fn) {
  if (running >= 3) await new Promise(r => queue.push(r));
  else running++;
  try { return await fn(); }
  finally { if (queue.length) queue.shift()(); else running--; }
}

async function run(args, cwd, timeout = 180000) {
  const exe = executable();
  prepare(exe);
  const env = { ...process.env, CCXVIEW_HEADLESS: '1' };   // macOS, Linux: render without a visible window
  if (!args.includes('--check') && !args.includes('--help')) {   // the rest opens a GL window
    const d = await display();
    if (d === null) throw new Error(NO_DISPLAY);
    if (d) env.DISPLAY = d;
  }
  return slot(() => new Promise((res, rej) => {
    execFile(exe, args, { cwd, env, timeout, maxBuffer: 32 << 20, windowsHide: true }, (err, out, errout) => {
      if (err) {
        if (err.code === 'ENOENT') return rej(new Error(`ccxview was not found at ${exe}. Set "ccxview.executable" in VS Code or CCXVIEW_EXE.`));
        if (err.code === 'EACCES') return rej(new Error(`${exe} is not executable: chmod +x "${exe}"`));
        if (err.killed) return rej(new Error(`ccxview did not finish within ${timeout / 1000} s`));
        // --check exits 2 when the file was read with complaints; the output still has the answers
        if (args.includes('--check') && err.code === 2) { res({ out, err: errout }); return; }
        return rej(new Error([out, errout].filter(s => s && s.trim()).join('\n').trim() || String(err.message)));
      }
      res({ out, err: errout });
    });
  }));
}

function model(file) {
  if (typeof file !== 'string' || !file) throw new Error('file is required');
  const abs = path.resolve(file);
  if (!fs.existsSync(abs)) throw new Error('no such file: ' + abs);
  return abs;
}

// The program prints the description once per described frame: keep the last.
const lastDescribe = out => out.slice(Math.max(0, out.lastIndexOf('\nmodel: ') + 1)).replace(/\r/g, '').trim();

// ccxview exits 0 and shows something else when it cannot do what was asked: what
// it says in --describe is what tells a wrong answer from a right one.
function checkRun(a, described) {
  const msgs = (/^messages: \d+\n([\s\S]*)/m.exec(described)?.[1] || '').split('\n').map(l => l.trim()).filter(Boolean);
  if (/^model: .*, 0 nodes, 0 elements, 0 surface triangles/m.test(described))
    throw new Error(['the model did not load: 0 nodes, 0 elements', ...msgs].join('\n'));
  const refused = msgs.filter(m => m.startsWith('--'));
  if (refused.length) throw new Error(refused.join('\n') + '\nccxview_info lists the fields and their components.');
  if (a.step != null && String(a.step) !== 'all') {
    const at = /^position: (\d+) of (\d+)/m.exec(described), n = +a.step;
    if (!at) throw new Error(`increment ${a.step} was asked for, but the model has no results`);
    if (n === 0 || (n > 0 && n !== +at[1])) throw new Error(`there is no increment ${a.step}: the model has ${at[2]} (1..${at[2]})`);
  }
  if (a.field && !a.calc) {
    const shown = /^field: (.*)$/m.exec(described);
    if (!shown || !shown[1].toLowerCase().startsWith(a.field.split(':')[0].toLowerCase()))
      throw new Error(`field "${a.field}" is not available at this step (ccxview shows: ${shown ? shown[1] : 'none'}). ccxview_info lists the fields.`);
  }
}

// what ccxview would ignore without a word
function checkArgs(a, file) {
  if (a.range) {
    const r = String(a.range).split(',');
    if (r.length !== 2 || r.some(x => !x.trim() || !Number.isFinite(+x))) throw new Error('range must be LO,HI, e.g. 0,250');
  }
  if (a.only) {
    const sets = [...deckNames(modelFiles(file)).elsets];
    if (!sets.some(s => s.toLowerCase() === a.only.toLowerCase()))
      throw new Error(`no element set "${a.only}"` + (sets.length ? '. There are: ' + list(sets) : ': the model has no deck with element sets'));
  }
}

// ccxview up to 0.2.8 ignores --size when a side is 200 px or less
function sizeFor(asked) {
  const m = /^(\d+)x(\d+)$/.exec(asked);
  if (!m || !+m[1] || !+m[2]) throw new Error('size must be WIDTHxHEIGHT, e.g. 800x560');
  const k = Math.max(1, 208 / Math.min(+m[1], +m[2]));
  const size = Math.round(m[1] * k) + 'x' + Math.round(m[2] * k);
  return { size, note: k > 1 ? `\nsize ${size}: ${asked} is below the smallest ccxview renders` : '' };
}

// --- the options shared by pictures, exports and the live tab

const CMAPS = ['Fast', 'Cool-warm', 'Viridis', 'Turbo', 'Heat', 'Rainbow', 'Jet', 'Inferno',
  'Rainbow desat.', 'Cividis', 'Plasma', 'Black body', 'Kindlmann', 'Warm', 'Cool'];

const view = {
  field: { type: 'string', description: 'e.g. STRESS (von Mises), STRESS:SXX, DISP, DISP:D2' },
  calc: { type: 'string', description: 'calculated field instead, e.g. "S1 - S3"' },
  step: { type: 'integer', description: 'increment, 1-based' },
  look: { type: 'string', enum: ['iso', '+x', '-x', '+y', '-y', '+z', '-z'] },
  azimuth: { type: 'number', description: 'rotate: degrees around the up axis (default view 35)' },
  elevation: { type: 'number', description: 'rotate: degrees above the horizon (default view 30)' },
  zoom: { type: 'number' },
  cut: { type: 'string', description: 'section cut AXIS:POS[:flip], POS 0..1 along the axis, e.g. z:0.5' },
  deform: { type: 'number', description: 'deformation scale; 0 = undeformed; omit = automatic' },
  range: { type: 'string', description: 'legend limits LO,HI' },
  colormap: { type: 'string', enum: CMAPS },
  bands: { type: 'integer', description: 'colour steps, 0 = smooth' },
  labels: { type: 'string', description: 'comma list: minmax, node, elem, value, loads, supports' },
  only: { type: 'string', description: 'show only this element set' },
  background: { type: 'string', enum: ['plain', 'abaqus', 'ansys', 'studio', 'white'] },
  args: { type: 'array', items: { type: 'string' }, description: 'further ccxview CLI tokens (see ccxview_help)' },
};

function viewFile(a) {
  const rad = d => (d * Math.PI / 180).toFixed(5);
  let s = '';
  if (a.azimuth != null) s += `cam_yaw = ${rad(a.azimuth)}\n`;
  if (a.elevation != null) s += `cam_pitch = ${rad(a.elevation)}\n`;
  const dir = path.join(HOME, 'views');
  fs.mkdirSync(dir, { recursive: true });
  const p = path.join(dir, crypto.createHash('sha1').update(s).digest('hex').slice(0, 12) + '.ini');
  if (!fs.existsSync(p)) fs.writeFileSync(p, s);
  return p;
}

function viewArgs(a) {
  const r = [];
  const opt = kv => r.push('--opt', kv);
  if (a.field) r.push('--field', a.field);
  if (a.calc) r.push('--calc', a.calc);
  if (a.step != null) r.push('--step', String(a.step));
  if (a.look) r.push('--look', a.look);
  if (a.azimuth != null || a.elevation != null) r.push('--view', viewFile(a));
  if (a.zoom != null) r.push('--zoom', String(a.zoom));
  if (a.cut) {
    const m = /^([xyz]):([\d.]+)(:flip)?$/i.exec(a.cut);
    if (!m) throw new Error('cut must look like z:0.5 or x:0.3:flip');
    opt('clip_on=1'); opt('clip_axis=' + 'xyz'.indexOf(m[1].toLowerCase())); opt('clip_pos=' + m[2]);
    if (m[3]) opt('clip_flip=1');
  }
  if (a.deform === 0) opt('deform=0');
  else if (a.deform != null) opt('deform_scale=' + a.deform);
  if (a.range) r.push('--range', a.range);
  if (a.colormap) opt('cmap=' + Math.max(0, CMAPS.indexOf(a.colormap)));
  if (a.bands != null) opt('bands=' + a.bands);
  if (a.labels) r.push('--labels', a.labels);
  if (a.only) r.push('--set', a.only);
  if (a.background) r.push('--background', a.background);
  return r.concat(a.args || []);
}

// --- working copies: ccxview writes its exports beside the model

const SIBLINGS = /\.(frd|inp|dat|sta|cvg|cel|nam|fbd)$/i;

function modelFiles(file) {
  const dir = path.dirname(file);
  const stem = path.basename(file, path.extname(file)).toLowerCase();
  const out = new Map([[path.basename(file), file]]);
  for (const n of fs.readdirSync(dir)) {
    const l = n.toLowerCase();
    if (SIBLINGS.test(n) && (l.startsWith(stem + '.') || l.startsWith(stem + '_')))
      out.set(n, path.join(dir, n));
  }
  const todo = [...out].filter(([n]) => /\.inp$/i.test(n)).map(e => e[1]);
  while (todo.length) {
    const deck = todo.pop();
    if (fs.statSync(deck).size > 256 << 20) continue;
    for (const m of fs.readFileSync(deck, 'latin1').matchAll(/^\*INCLUDE\s*,\s*INPUT\s*=\s*"?([^",\r\n]+)/gim)) {
      const abs = path.resolve(dir, m[1].trim()), rel = path.relative(dir, abs);
      if (rel.startsWith('..') || path.isAbsolute(rel) || out.has(rel) || !fs.existsSync(abs)) continue;
      out.set(rel, abs);
      todo.push(abs);
    }
  }
  return out;
}

async function staged(file, fn) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ccxview-mcp-'));
  try {
    const files = modelFiles(file);
    for (const [rel, src] of files) {
      const dst = path.join(dir, rel);
      fs.mkdirSync(path.dirname(dst), { recursive: true });
      try { fs.linkSync(src, dst); } catch { fs.copyFileSync(src, dst); }
    }
    const before = new Set(fs.readdirSync(dir));
    const made = () => fs.readdirSync(dir).filter(n => !before.has(n));
    return await fn(path.join(dir, path.basename(file)), dir, made);
  } finally { fs.rmSync(dir, { recursive: true, force: true }); }
}

// --- what is in a result file

async function scanFrd(file) {
  const fields = new Map(), times = [];
  let cur = null, last = null;
  const rl = readline.createInterface({ input: fs.createReadStream(file, 'latin1'), crlfDelay: Infinity });
  for await (const l of rl) {
    if (l.startsWith('  100C')) {
      const t = l.trim().split(/\s+/);
      const id = t[1] + ' ' + t[2];
      if (id !== last) { last = id; times.push(+t[2]); }
    } else if (l.startsWith(' -4')) {
      const name = l.trim().split(/\s+/)[1];
      cur = fields.has(name) ? null : [];
      if (cur) fields.set(name, cur);
    } else if (cur && l.startsWith(' -5')) {
      const c = l.trim().split(/\s+/)[1];
      if (c !== 'ALL') cur.push(c);
    }
  }
  return { fields, times };
}

function deckNames(files) {
  const sets = { nsets: new Set(), elsets: new Set(), materials: new Set() };
  for (const [n, p] of files) {
    if (!/\.inp$/i.test(n) || fs.statSync(p).size > 256 << 20) continue;
    for (const l of fs.readFileSync(p, 'latin1').split('\n')) {
      if (l[0] !== '*' || l[1] === '*') continue;
      const kw = l.split(',')[0].trim().toUpperCase();
      const get = k => new RegExp(',\\s*' + k + '\\s*=\\s*([^,\\r\\s]+)', 'i').exec(l)?.[1];
      if (kw === '*NSET' || kw === '*NODE') { const v = get('NSET'); if (v) sets.nsets.add(v); }
      if (kw === '*ELSET' || kw === '*ELEMENT') { const v = get('ELSET'); if (v) sets.elsets.add(v); }
      if (kw === '*MATERIAL') { const v = get('NAME'); if (v) sets.materials.add(v); }
    }
  }
  return sets;
}

const list = (xs, max = 40) => xs.length > max ? xs.slice(0, max).join(', ') + ` ... (${xs.length} in all)` : xs.join(', ');
const num = v => String(+v.toPrecision(6));

// --- values

function readCsv(p) {
  const rows = [], lines = fs.readFileSync(p, 'utf8').split('\n');
  const head = lines[0].trim().split(',');
  for (let i = 1; i < lines.length; i++) {
    if (!lines[i]) continue;
    const c = lines[i].split(',');
    rows.push({ id: +c[0], x: +c[1], y: +c[2], z: +c[3], v: c.length > 4 && c[c.length - 1].trim() !== '' ? +c[c.length - 1] : NaN });
  }
  return { head, rows };
}

async function values(file, a, step) {
  return staged(file, async (f, dir, made) => {
    const args = [f, '--no-sidecar', ...viewArgs({ field: a.field, calc: a.calc, step, args: a.args })];
    if (a.set) {
      // an element set selects elements: its nodes are what has the values
      const d = deckNames(modelFiles(file)), is = xs => [...xs].some(x => x.toLowerCase() === a.set.toLowerCase());
      args.push('--select', 'set:' + a.set, ...(is(d.elsets) && !is(d.nsets) ? ['--select', 'nodes'] : []), '--select', 'csv');
    }
    else args.push('--export', 'csv');
    // the CSV is written as the model loads; two frames only let --describe print (not the 30 a shot waits for)
    const r = await run([...args, '--describe', '--frames', '2'], dir);
    const d = lastDescribe(r.out);
    checkRun({ ...a, step }, d);
    const csv = made().find(n => /\.csv$/i.test(n));
    if (!csv) throw new Error(a.set ? `nothing selected by set "${a.set}". ccxview_info lists the sets.` : 'no values were written\n' + d);
    return {
      rows: readCsv(path.join(dir, csv)).rows,
      label: (/^field: (.*)$/m.exec(d) || [, a.calc || 'field'])[1],
      position: (/^position: (.*)$/m.exec(d) || [, ''])[1],
    };
  });
}

function parseBox(s) {
  const b = s.split(',').map(Number);
  if (b.length !== 6 || b.some(Number.isNaN)) throw new Error('box must be x0,x1,y0,y1,z0,z1');
  return r => r.x >= b[0] && r.x <= b[1] && r.y >= b[2] && r.y <= b[3] && r.z >= b[4] && r.z <= b[5];
}

const at = r => `${num(r.v)} at node ${r.id} (${num(r.x)}, ${num(r.y)}, ${num(r.z)})`;

function summary(res, a) {
  let rows = res.rows;
  if (a.box) rows = rows.filter(parseBox(a.box));
  if (a.nodes?.length) {
    const by = new Map(rows.map(r => [r.id, r]));
    return a.nodes.map(id => by.has(id) ? at(by.get(id)) : `node ${id}: not in the results`);
  }
  const ok = rows.filter(r => Number.isFinite(r.v));
  if (!ok.length) return ['no values (no nodes match, or the field has no nodal values here)'];
  if (a.above != null || a.below != null) {
    const hit = ok.filter(r => (a.above == null || r.v > a.above) && (a.below == null || r.v < a.below));
    hit.sort((p, q) => a.above != null ? q.v - p.v : p.v - q.v);
    const n = a.top || 10;
    return [`${hit.length} of ${ok.length} nodes match`, ...hit.slice(0, n).map(at), ...(hit.length > n ? [`... ${hit.length - n} more`] : [])];
  }
  ok.sort((p, q) => q.v - p.v);
  const mean = ok.reduce((s, r) => s + r.v, 0) / ok.length;
  const out = [`max ${at(ok[0])}`, `min ${at(ok[ok.length - 1])}`, `mean ${num(mean)} over ${ok.length} nodes`];
  if (a.top) out.push(`top ${a.top}:`, ...ok.slice(0, a.top).map(r => '  ' + at(r)));
  return out;
}

// --- the extension's bridge

function bridges(file) {
  const dir = path.join(HOME, 'bridges');
  const found = [];
  for (const n of fs.existsSync(dir) ? fs.readdirSync(dir) : []) {
    try {
      const p = path.join(dir, n), b = JSON.parse(fs.readFileSync(p, 'utf8'));
      try { process.kill(b.pid, 0); } catch (e) { if (e.code === 'ESRCH') { fs.rmSync(p, { force: true }); continue; } }
      b.time = fs.statSync(p).mtimeMs;
      found.push(b);
    } catch {}
  }
  const inside = (f, d) => { const r = path.relative(d, f); return !r.startsWith('..') && !path.isAbsolute(r); };
  const where = file || process.cwd();
  const score = b => (b.folders || []).some(d => inside(where, d)) ? 1 : (b.folders || []).some(d => inside(process.cwd(), d)) ? 0.5 : 0;
  return found.sort((a, b) => score(b) - score(a) || b.time - a.time);
}

function bridge(route, body, file) {
  const b = bridges(file)[0];
  if (!b) return Promise.reject(new Error('no VS Code window with the ccxview extension is running. ccxview_image works without VS Code.'));
  return new Promise((res, rej) => {
    const req = http.request({ host: '127.0.0.1', port: b.port, path: route, method: 'POST', timeout: 120000,
      headers: { authorization: 'Bearer ' + b.token, 'content-type': 'application/json' } }, r => {
      let s = '';
      r.on('data', d => { s += d; });
      r.on('end', () => {
        try { const o = JSON.parse(s); r.statusCode === 200 ? res(o) : rej(new Error(o.error)); } catch (e) { rej(e); }
      });
    });
    req.on('timeout', () => req.destroy(new Error('VS Code did not answer')));
    req.on('error', rej);
    req.end(JSON.stringify(body));
  });
}

// --- tools

const text = t => [{ type: 'text', text: t }];
const image = data => ({ type: 'image', data, mimeType: 'image/png' });
const file = { type: 'string', description: 'absolute path of the model (.frd, .inp, .stl)' };
const obj = (properties, required = ['file']) => ({ type: 'object', properties, required });

const KINDS = ['mp4', 'gif', 'webp', 'mp4steps', 'gifsteps', 'webpsteps', 'png', 'csv', 'vtk', 'pvd', 'seq', 'seqsteps'];

const tools = {
  ccxview_info: {
    description: 'Start here. What a CalculiX model contains: size, increments, result fields with components, node sets, element sets, materials, parser messages.',
    inputSchema: obj({ file }),
    call: async a => {
      const f = model(a.file);
      const check = await run(['--check', f], path.dirname(f));
      const out = [(check.out + check.err).trim()];
      const files = modelFiles(f);
      const frd = /\.frd$/i.test(f) ? f : [...files].find(([n]) => /\.frd$/i.test(n))?.[1];
      if (frd) {
        const s = await scanFrd(frd);
        if (s.times.length) out.push(`increments: ${s.times.length}, times: ${list(s.times.map(num), 30)}`);
        for (const [name, comps] of s.fields) out.push(`field ${name}${comps.length ? ': ' + comps.join(' ') : ''}`);
      }
      const d = deckNames(files);
      if (d.nsets.size) out.push('node sets: ' + list([...d.nsets]));
      if (d.elsets.size) out.push('element sets: ' + list([...d.elsets]));
      if (d.materials.size) out.push('materials: ' + list([...d.materials]));
      return text(out.join('\n'));
    },
  },

  ccxview_values: {
    description: 'Exact result values, no picture: max/min/mean with node id and coordinates; or values at given nodes, nodes above/below a limit, within a set or box, or max/min of every increment. Prefer this over screenshots for any numeric question.',
    inputSchema: obj({
      file,
      field: view.field, calc: view.calc,
      step: { description: 'increment (1-based), or "all" for one line per increment' },
      nodes: { type: 'array', items: { type: 'integer' }, description: 'values at these node ids' },
      set: { type: 'string', description: 'only nodes of this node set / element set' },
      box: { type: 'string', description: 'only nodes inside x0,x1,y0,y1,z0,z1' },
      above: { type: 'number' }, below: { type: 'number' },
      top: { type: 'integer', description: 'list the N highest' },
      args: view.args,
    }),
    call: async a => {
      const f = model(a.file);
      if (String(a.step) !== 'all') {
        const res = await values(f, a, a.step);
        return text([`${res.label}, increment ${res.position}`, ...summary(res, a)].join('\n'));
      }
      const frd = /\.frd$/i.test(f) ? f : [...modelFiles(f)].find(([n]) => /\.frd$/i.test(n))?.[1];
      if (!frd) throw new Error('no .frd with increments');
      const n = (await scanFrd(frd)).times.length;
      if (n > 200) throw new Error(`${n} increments: ask for single steps`);
      // three at a time: each increment gets a working copy of the model
      const lines = new Array(n);
      let next = 0;
      await Promise.all(Array.from({ length: Math.min(3, n) }, async () => {
        while (next < n) {
          const i = next++;
          lines[i] = await values(f, a, i + 1)
            .then(res => `${res.position}: ${summary(res, { ...a, top: 0 }).slice(0, a.nodes ? undefined : 2).join(' | ')}`,
              e => `${i + 1}: ${e.message.split('\n')[0]}`);
        }
      }));
      return text([a.field || a.calc || 'default field', ...lines].join('\n'));
    },
  },

  ccxview_image: {
    description: 'Picture of the model, rendered hidden in the background: contour plots, rotation, section cuts, deformation, colours, labels. Several camera angles in one call with "looks". Set save to also keep the PNG.',
    inputSchema: obj({
      file, ...view,
      looks: { type: 'array', items: { type: 'string' }, description: 'one picture per entry, e.g. ["iso","+x","+z"]' },
      size: { type: 'string', description: 'WIDTHxHEIGHT, default 800x560 (1280x800 with ui); larger costs more tokens' },
      ui: { type: 'boolean', description: 'include the program UI (panels, toolbars), for checking or debugging the interface' },
      save: { type: 'string', description: 'absolute .png path to write as well' },
      overwrite: { type: 'boolean', description: 'replace a saved picture that already exists (default: refuse)' },
    }),
    call: async a => {
      const f = model(a.file);
      checkArgs(a, f);
      const { size, note } = sizeFor(a.size || (a.ui ? '1280x800' : '800x560'));
      const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ccxview-mcp-'));
      try {
        const looks = a.looks?.length ? a.looks.slice(0, 7) : [a.look];
        const saveTo = i => looks.length === 1 ? path.resolve(a.save) : path.resolve(a.save).replace(/(\.png)?$/i, `_${looks[i].replace('+', 'p').replace('-', 'm')}.png`);
        const taken = a.save ? looks.map((_, i) => saveTo(i)).filter(p => fs.existsSync(p)) : [];
        if (taken.length && !a.overwrite)
          throw new Error(`already exists, nothing was written: ${list(taken, 7)}\nPass another "save", or overwrite: true if replacing it is intended.`);
        const shots = await Promise.all(looks.map(async (look, i) => {
          const png = path.join(dir, i + '.png');
          const r = await run([f, '--no-sidecar', ...(a.ui ? [] : ['--no-panels']), '--size', size, ...viewArgs({ ...a, look }), '--describe', '--shot', png], path.dirname(f));
          const d = lastDescribe(r.out);
          checkRun(a, d);
          if (!fs.existsSync(png)) throw new Error('no picture was written\n' + d);
          const keep = /^(position|field|legend|deformation):/;
          return { png, info: d.split('\n').filter(l => keep.test(l)).join('\n') };
        }));
        const content = [{ type: 'text', text: shots[0].info + note }];
        shots.forEach((s, i) => {
          if (a.save) {
            const to = saveTo(i);
            fs.mkdirSync(path.dirname(to), { recursive: true });
            fs.copyFileSync(s.png, to);
            content[0].text += '\nsaved ' + to;
          }
          if (shots.length > 1) content.push({ type: 'text', text: looks[i] + ':' });
          content.push(image(fs.readFileSync(s.png).toString('base64')));
        });
        return content;
      } finally { fs.rmSync(dir, { recursive: true, force: true }); }
    },
  },

  ccxview_export: {
    description: 'Write a file from a model, hidden in the background. mp4/gif/webp: animation of the deformation at one increment (webp: full colour, small); mp4steps/gifsteps/webpsteps: animation through all increments; png; csv (nodal values); vtk; pvd (ParaView, all increments); seq/seqsteps (PNG frames). Takes the same view options as ccxview_image. Returns the paths.',
    inputSchema: obj({
      file, kind: { type: 'string', enum: KINDS }, ...view,
      size: { type: 'string', description: 'WIDTHxHEIGHT, default 1280x720 (gif, webp 640x480)' },
      out: { type: 'string', description: 'absolute folder or file path; default: beside the model' },
      overwrite: { type: 'boolean', description: 'replace files that already exist (default: refuse)' },
    }, ['file', 'kind']),
    call: async a => {
      if (!KINDS.includes(a.kind)) throw new Error('kind must be one of ' + KINDS.join(', '));
      const f = model(a.file);
      checkArgs(a, f);
      const { size, note } = sizeFor(a.size || (/^(gif|webp)/.test(a.kind) ? '640x480' : '1280x720'));
      return staged(f, async (copy, dir, made) => {
        const args = [copy, '--no-sidecar', '--no-panels', '--size', size, ...viewArgs(a)];
        if (a.kind === 'png') args.push('--shot', path.join(dir, path.basename(f, path.extname(f)) + '.png'));
        else args.push('--export', a.kind);
        const r = await run([...args, '--describe'], dir, 600000);
        const d = lastDescribe(r.out);
        checkRun(a, d);
        const names = made();
        if (!names.length) throw new Error('nothing was written\n' + d);
        let dest = path.dirname(f), rename = null;
        if (a.out) {
          dest = path.resolve(a.out);
          if (names.length === 1 && path.extname(dest) && !(fs.existsSync(dest) && fs.statSync(dest).isDirectory())) {
            rename = path.basename(dest);
            dest = path.dirname(dest);
          }
        }
        fs.mkdirSync(dest, { recursive: true });
        const taken = names.map(n => path.join(dest, rename || n)).filter(p => fs.existsSync(p));
        if (taken.length && !a.overwrite)
          throw new Error(`already exists, nothing was written: ${list(taken, 6)}\nPass another "out", or overwrite: true if replacing it is intended.`);
        const saved = names.map(n => {
          const to = path.join(dest, rename || n);
          fs.cpSync(path.join(dir, n), to, { recursive: true });
          return to;
        });
        const size_ = p => fs.statSync(p).isDirectory() ? '' : ` (${Math.ceil(fs.statSync(p).size / 1024)} kB)`;
        return text(saved.length > 12
          ? `${saved.length} files in ${dest}, ${path.basename(saved[0])} ... ${path.basename(saved[saved.length - 1])}`
          : saved.map(p => p + size_(p)).join('\n') + note);
      });
    },
  },

  ccxview_report: {
    description: 'Markdown summary of the model definition: mesh and quality, materials, sections, loads, constraints, contact, steps. With out (.md or .pdf) it is saved and only the path returned.',
    inputSchema: obj({ file, out: { type: 'string', description: 'absolute .md or .pdf path' }, overwrite: { type: 'boolean', description: 'replace out if it already exists (default: refuse)' } }),
    call: async a => {
      const f = model(a.file), dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ccxview-mcp-'));
      const out = a.out ? path.resolve(a.out) : path.join(dir, 'report.md');
      try {
        if (a.out && fs.existsSync(out) && !a.overwrite)
          throw new Error(`already exists, nothing was written: ${out}\nPass another "out", or overwrite: true if replacing it is intended.`);
        fs.mkdirSync(path.dirname(out), { recursive: true });
        const before = fs.existsSync(out) ? fs.statSync(out).mtimeMs : null;
        await run([f, '--no-sidecar', '--report', out], path.dirname(f));
        if (!fs.existsSync(out) || fs.statSync(out).mtimeMs === before) throw new Error('no report was written');
        return text(a.out ? 'saved ' + out : fs.readFileSync(out, 'utf8'));
      } finally { fs.rmSync(dir, { recursive: true, force: true }); }
    },
  },

  ccxview_help: {
    description: 'Full ccxview command line reference, for the "args" parameter. Only needed for what the typed parameters do not cover (compare runs, mirror, failure criteria, measurements, glyphs, ...).',
    inputSchema: obj({}, []),
    call: async () => text((await run(['--help'])).out),
  },

  ccxview_show: {
    description: 'Open the model in a tab in VS Code for the user to look at and interact with. Only when the user wants to see it; for your own looking use ccxview_image. Calling again replaces the view options.',
    inputSchema: obj({ file, ...view }),
    call: async a => {
      const f = model(a.file);
      checkArgs(a, f);
      const args = viewArgs(a);
      // the tab cannot say that the model or an option was refused; the program can
      let problem = null;
      try { checkRun(a, lastDescribe((await run([f, '--no-sidecar', ...args, '--describe'], path.dirname(f))).out)); }
      catch (e) { problem = e.message; }
      const r = await bridge('/show', { file: f, args }, f);
      if (problem) throw new Error('opened in VS Code, but:\n' + problem);
      return text(r.ready ? 'shown in VS Code' : 'opened in VS Code, but the view has not reported ready\n' + r.log.slice(-10).join('\n'));
    },
  },

  ccxview_logs: {
    description: 'For debugging: console output of the ccxview tab open in VS Code (WASM build: load log, messages, warnings, JS errors). Without file: the active tab.',
    inputSchema: obj({ file, grep: { type: 'string', description: 'only lines matching this regular expression' } }, []),
    call: async a => {
      const f = a.file ? model(a.file) : undefined;
      const r = await bridge('/logs', { file: f }, f);
      let lines = r.log;
      if (a.grep) { const re = new RegExp(a.grep, 'i'); lines = lines.filter(l => re.test(l)); }
      const cut = Math.max(0, lines.length - 120);
      return text([`${r.file}  ready: ${r.ready}  ${lines.length} lines` + (cut ? `, last 120` : ''), ...lines.slice(cut)].join('\n'));
    },
  },

  ccxview_view_screenshot: {
    description: 'Picture of the ccxview tab open in VS Code as the user sees it now, including what they rotated or clicked. Without file: the active tab.',
    inputSchema: obj({ file }, []),
    call: async a => {
      const f = a.file ? model(a.file) : undefined;
      const r = await bridge('/screenshot', { file: f }, f);
      return [{ type: 'text', text: r.file }, image(r.data)];
    },
  },
};

const send = m => process.stdout.write(JSON.stringify({ jsonrpc: '2.0', ...m }) + '\n');

async function handle(m) {
  const { id, method, params } = m;
  if (id === undefined || !method) return;
  if (method === 'initialize') return send({ id, result: {
    protocolVersion: params?.protocolVersion || '2025-06-18', capabilities: { tools: {} },
    serverInfo: { name: 'ccxview', version: VERSION },
    instructions: 'CalculiX FEA results viewer. For .frd/.inp files use these tools instead of reading or parsing the files: ccxview_info first, ccxview_values for numbers, ccxview_image for looking.' } });
  if (method === 'ping') return send({ id, result: {} });
  if (method === 'tools/list') return send({ id, result: {
    tools: Object.entries(tools).map(([name, t]) => ({ name, description: t.description, inputSchema: t.inputSchema })) } });
  if (method === 'tools/call') {
    const t = tools[params?.name];
    if (!t) return send({ id, error: { code: -32602, message: 'unknown tool: ' + params?.name } });
    try { return send({ id, result: { content: await t.call(params.arguments || {}) } }); }
    catch (e) { return send({ id, result: { content: text(String(e.message || e)), isError: true } }); }
  }
  send({ id, error: { code: -32601, message: 'method not found: ' + method } });
}

let buf = '';
process.stdin.setEncoding('utf8');
process.stdin.on('data', d => {
  buf += d;
  for (let i; (i = buf.indexOf('\n')) >= 0;) {
    const line = buf.slice(0, i).trim();
    buf = buf.slice(i + 1);
    if (!line) continue;
    let m;
    try { m = JSON.parse(line); } catch { send({ id: null, error: { code: -32700, message: 'parse error' } }); continue; }
    handle(m);
  }
});
