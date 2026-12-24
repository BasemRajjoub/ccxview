// ccxview for VS Code: the Emscripten build of ccxview in a webview, plus a
// localhost bridge through which mcp.js lets AI agents open and look at views.
const vscode = require('vscode');
const fs = require('fs');
const os = require('os');
const path = require('path');
const http = require('http');
const crypto = require('crypto');
const { spawn, execFileSync } = require('child_process');
const agents = require('./agents');
const { serve } = require('./dataserver');
const { fields } = require('./fieldhttp');

const HOME = path.join(os.homedir(), '.ccxview-vscode');
const BRIDGES = path.join(HOME, 'bridges');
const MAX_INDEX = 1.2e9;   // the mesh the tab can still build a view of (with room for fields)
let serveDirs = 0;
const SIBLINGS = /\.(frd|inp|dat|sta|cvg|cel|nam|ccxview|fbd)$/i;

const views = new Map();        // key(fsPath) -> view
const pendingArgs = new Map();  // key(fsPath) -> args for the view about to open
const key = p => process.platform === 'win32' ? path.resolve(p).toLowerCase() : path.resolve(p);

// the native builds in the package, by platform-arch (Windows on Arm runs the x64 one)
const BUNDLED = {
  'win32-x64': 'win32-x64/ccxview.exe', 'win32-arm64': 'win32-x64/ccxview.exe',
  'linux-x64': 'linux-x64/ccxview', 'darwin-arm64': 'darwin-arm64/ccxview',
};
const PLATFORM = process.platform + '-' + process.arch;

// data directories of extension hosts that are gone
function sweep(root) {
  for (const n of fs.existsSync(root) ? fs.readdirSync(root) : []) {
    try { process.kill(Number(n.split('-')[0]), 0); }
    catch { fs.rmSync(path.join(root, n), { recursive: true, force: true }); }
  }
}

// null: no native ccxview for this machine (the tab still works, it is WebAssembly)
function executable(ctx) {
  const set = vscode.workspace.getConfiguration('ccxview').get('executable');
  if (set) return set;
  return BUNDLED[PLATFORM] ? path.join(ctx.extensionPath, 'bin', BUNDLED[PLATFORM]) : null;
}

const NO_NATIVE = `ccxview has no native build for ${PLATFORM} (there are: Windows x64, Linux x64, macOS Apple Silicon). ` +
  'The viewer tab works without it; for the native window and the agents\' pictures, build ccxview and set "ccxview.executable".';

// a vsix packed on Windows carries no exec bit; a vsix downloaded on macOS may be quarantined
function makeRunnable(exe) {
  if (!exe || process.platform === 'win32' || !fs.existsSync(exe)) return;
  try { fs.accessSync(exe, fs.constants.X_OK); } catch { try { fs.chmodSync(exe, 0o755); } catch {} }
  if (process.platform === 'darwin')
    try { execFileSync('xattr', ['-d', 'com.apple.quarantine', exe], { stdio: 'ignore' }); } catch {}
}

// The model, the files ccxview reads beside it, and what its deck *INCLUDEs.
function modelFiles(file) {
  const dir = path.dirname(file);
  const stem = path.basename(file, path.extname(file)).toLowerCase();
  const out = new Map([[path.basename(file), file]]);
  for (const n of fs.readdirSync(dir)) {
    const l = n.toLowerCase();
    if (SIBLINGS.test(n) && (l.startsWith(stem + '.') || l.startsWith(stem + '_')))
      out.set(n, path.join(dir, n));
  }
  const queue = [...out].filter(([n]) => /\.inp$/i.test(n)).map(e => e[1]);
  while (queue.length) {
    const deck = queue.pop();
    if (fs.statSync(deck).size > 256 * 1024 * 1024) continue;
    for (const m of fs.readFileSync(deck, 'latin1').matchAll(/^\*INCLUDE\s*,\s*INPUT\s*=\s*"?([^",\r\n]+)/gim)) {
      const abs = path.resolve(dir, m[1].trim());
      const rel = path.relative(dir, abs).split(path.sep).join('/');
      if (rel.startsWith('..') || path.isAbsolute(rel) || out.has(rel) || !fs.existsSync(abs)) continue;
      out.set(rel, abs);
      queue.push(abs);
    }
  }
  return out;
}

const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
const sizeText = n => n >= 1e9 ? (n / 1e9).toFixed(1) + ' GB' : Math.max(1, Math.round(n / 1e6)) + ' MB';

// A native window can open where this extension runs: not over SSH without a display.
function canOpenNative(ctx) {
  if (!executable(ctx)) return false;
  return !vscode.env.remoteName || !!(process.env.DISPLAY || process.env.WAYLAND_DISPLAY);
}

class View {
  constructor(ctx, file, panel, args) {
    Object.assign(this, { ctx, file, panel, args, log: [], waiters: [], shots: new Map(), ready: false,
                          servers: new Map(), starting: new Set(), http: null, gen: 0, saving: new Map(),
                          dir: path.join(ctx.globalStorageUri.fsPath, 'serve', process.pid + '-' + (++serveDirs)) });
    panel.webview.onDidReceiveMessage(m => this.onMessage(m));
    this.render();
  }

  uri(p) { return this.panel.webview.asWebviewUri(vscode.Uri.file(p)).toString(); }
  entry(name, p) { return { name, url: this.uri(p), size: fs.statSync(p).size }; }
  get limit() { return vscode.workspace.getConfiguration('ccxview').get('maxTabFileMB') * 1e6; }

  // the native ccxview that can feed this tab a large model, or null
  feeder() {
    if (vscode.env.uiKind === vscode.UIKind.Web) return null;
    if (vscode.workspace.getConfiguration('ccxview').get('largeFiles') !== 'auto') return null;
    return executable(this.ctx);
  }

  // what the page is to read: files whole, .frd files through a server, or neither (refuse)
  plan() {
    const files = modelFiles(this.file);
    const roots = new Set([path.dirname(this.file), this.dir]);
    const dir = path.dirname(this.file);
    const compared = [];
    let extra = 0;
    // a flag value that names a file (--compare run1.frd, --stl pin.stl) is mounted too
    const argv = this.args.map((a, i) => {
      const abs = path.resolve(dir, a);
      if (a.startsWith('-') || !fs.existsSync(abs) || !fs.statSync(abs).isFile()) return a;
      const sub = 'arg' + (extra++);
      for (const [rel, p] of modelFiles(abs)) { files.set(sub + '/' + rel, p); roots.add(path.dirname(p)); }
      if (this.args[i - 1] === '--compare' && /\.frd$/i.test(abs)) compared.push(sub + '/' + path.basename(abs));
      return '/ccx/' + sub + '/' + path.basename(abs);
    });
    const size = p => fs.statSync(p).size;
    let bytes = 0;
    for (const p of files.values()) bytes += size(p);
    const served = [];
    if (bytes > this.limit) {
      const stem = path.basename(this.file, path.extname(this.file)).toLowerCase();
      const main = [...files.keys()].find(n => n.toLowerCase() === stem + '.frd');
      const rest = [...files].filter(([n]) => !/\.frd$/i.test(n)).reduce((s, [, p]) => s + size(p), 0);
      if (!main || rest > this.limit || !this.feeder()) return { refuse: bytes };
      served.push({ model: 0, name: main, frd: files.get(main) });
      for (const n of compared.slice(-1)) served.push({ model: 1, name: n, frd: files.get(n) });
      for (const n of [...files.keys()]) if (/\.frd$/i.test(n)) files.delete(n);
    }
    return { files: [...files].map(([n, p]) => this.entry(n, p)), roots, argv, served };
  }

  render() {
    const web = this.panel.webview;
    const media = vscode.Uri.file(path.join(this.ctx.extensionPath, 'media'));
    this.ready = false;
    this.failed = false;
    this.log = [];
    this.stopServers();
    const plan = this.plan();
    if (plan.refuse) return this.refuse(plan.refuse, this.limit);
    this.served = plan.served;
    fs.mkdirSync(this.dir, { recursive: true });
    web.options = {
      enableScripts: true,
      localResourceRoots: [media, ...[...plan.roots].map(r => vscode.Uri.file(r))],
    };
    const nonce = crypto.randomBytes(16).toString('hex');
    const config = {
      script: web.asWebviewUri(vscode.Uri.joinPath(media, 'ccxview.js')).toString(),
      files: plan.files,
      // the tab is narrow: the view first; the panels come back with [ and ] or the icon rail
      argv: ['/ccx/' + path.basename(this.file), '--verbose',
        ...(vscode.workspace.getConfiguration('ccxview').get('sidePanels') ? [] : ['--opt', 'scene_on=0', '--opt', 'insp_on=0']),
        ...plan.argv],
      served: plan.served.map(s => s.name),
      nonce,
    };
    web.html = `<!doctype html>
<html><head>
<meta charset="utf-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'nonce-${nonce}' ${web.cspSource} 'wasm-unsafe-eval'; style-src 'unsafe-inline'; connect-src ${web.cspSource} data: blob: http://ccxview.localhost:*; img-src ${web.cspSource} data: blob:; font-src ${web.cspSource} data:; worker-src blob:;">
<style>
  html, body { margin: 0; padding: 0; height: 100%; background: #333; overflow: hidden; }
  #canvas { display: block; width: 100vw; height: 100vh; outline: none; }
  #status { position: fixed; left: 0; right: 0; top: 45%; text-align: center; color: #bbb;
            font: 15px system-ui, sans-serif; pointer-events: none; white-space: pre-wrap; }
</style>
</head><body>
<canvas id="canvas" tabindex="0"></canvas>
<div id="status">loading ccxview...</div>
<script nonce="${nonce}">window.CCX = ${JSON.stringify(config).replace(/</g, '\\u003c')};</script>
<script nonce="${nonce}" src="${web.asWebviewUri(vscode.Uri.joinPath(media, 'boot.js'))}"></script>
</body></html>`;
  }

  // the model again into the page as it stands, so view, step and field stay
  reload() {
    if (!this.ready) return this.render();
    const plan = this.plan();
    if (plan.refuse) return this.render();
    // the old model is still in the page while the new one arrives: two large ones do not fit
    if (plan.files.reduce((n, f) => n + (/\.frd$/i.test(f.name) ? f.size : 0), 0) > 8e8) return this.render();
    this.stopServers();
    this.served = plan.served;
    fs.mkdirSync(this.dir, { recursive: true });
    this.ready = false;
    this.panel.webview.postMessage({ type: 'reload', files: plan.files, served: plan.served.map(s => s.name) });
  }

  stopServers() {
    this.gen++;
    for (const kill of this.starting) kill();     // still indexing
    this.starting.clear();
    for (const s of this.servers.values()) s.dispose();
    this.servers.clear();
    this.http?.close();
    this.http = null;
    this.served = [];
    // a process just killed may still hold its files (Windows): retried, and never an error
    for (const n of fs.existsSync(this.dir) ? fs.readdirSync(this.dir) : [])
      fs.rm(path.join(this.dir, n), { recursive: true, force: true, maxRetries: 20, retryDelay: 250 }, () => {});
  }

  // A native ccxview for frd; resolves to what the page needs to load its index.
  async feed(model, name, frd) {
    const gen = this.gen, exe = this.feeder();
    const stale = () => { if (gen !== this.gen) throw new Error('closed'); };
    this.servers.get(model)?.dispose();
    this.servers.delete(model);
    this.http?.forget();
    const dir = path.join(this.dir, model + '-' + (++serveDirs));
    fs.mkdirSync(dir, { recursive: true });
    makeRunnable(exe);
    let kill;
    const server = await serve(exe, frd, dir, process.env, k => { kill = k; this.starting.add(k); })
      .finally(() => this.starting.delete(kill));
    if (gen !== this.gen) { server.dispose(); stale(); }
    this.servers.set(model, server);
    const ix = server.index;
    this.log.push(`served: ${name}: ${ix.nodes} nodes, ${ix.elems} elements, ${ix.steps} steps, index ${sizeText(ix.bytes)}`);
    if (ix.bytes > MAX_INDEX) throw new Error('the mesh alone is too large for the tab: use the native ccxview');
    if (!this.http) {
      const http = await fields(m => this.servers.get(m), t => this.log.push(t));
      if (gen !== this.gen || this.http) http.close(); else this.http = http;
      stale();
    }
    // loopback as *.localhost: VS Code's service worker takes over 127.0.0.1 and localhost,
    // and asks the page, which is then blocked waiting for this very answer
    const local = await vscode.env.asExternalUri(vscode.Uri.parse(`http://127.0.0.1:${this.http.port}/`));
    const url = `http://ccxview.localhost:${local.authority.split(':')[1] || this.http.port}/${this.http.token}/`;
    return { model, name, fields: url, url: this.uri(ix.path), size: ix.bytes };
  }

  async startServers() {
    const gen = this.gen;
    for (const s of this.served) {
      let m;
      try { m = await this.feed(s.model, s.name, s.frd); }
      catch (e) { m = { model: s.model, name: s.name, error: e.message }; }
      if (gen !== this.gen) return;
      this.panel.webview.postMessage({ type: 'index', ...m });
    }
  }

  // The page's Open and Compare: VS Code's picker, which reaches files of any size.
  async pick(kind) {
    const post = m => this.panel.webview.postMessage({ type: 'picked', ...m });
    const uris = await vscode.window.showOpenDialog({
      defaultUri: vscode.Uri.file(path.dirname(this.file)),
      filters: kind === 2 ? { 'CalculiX results': ['frd'] } : { 'CalculiX models': ['frd', 'inp', 'dat', 'fbd', 'stl'] },
    });
    if (!uris?.length) return post({});
    const file = uris[0].fsPath;
    if (kind !== 2) { await show(file, null, false); return post({}); }
    try {
      const name = path.basename(file), to = '/open/' + name;
      if (fs.statSync(file).size > this.limit) {
        if (!this.feeder()) throw new Error(name + ' is too large for the tab');
        return post({ path: to, index: await this.feed(1, name, file) });
      }
      const copy = path.join(this.dir, 'picked.frd');
      fs.copyFileSync(file, copy);
      post({ path: to, file: this.entry(name, copy) });
    } catch (e) { vscode.window.showErrorMessage('ccxview: ' + e.message); post({}); }
  }

  // an export, piece by piece; then the Save dialog (CCXVIEW_SAVE_DIR: there, for the tests)
  async download(m) {
    const part = path.join(this.ctx.globalStorageUri.fsPath, `export-${path.basename(this.dir)}-${this.gen}-${m.id}`);
    fs.mkdirSync(path.dirname(part), { recursive: true });
    if (!this.saving.has(m.id)) fs.writeFileSync(part, '');
    this.saving.set(m.id, part);
    fs.appendFileSync(part, m.data);
    if (!m.done) return;
    this.saving.delete(m.id);
    const name = path.basename(m.name), dir = process.env.CCXVIEW_SAVE_DIR;
    const to = dir ? path.join(dir, name)
      : (await vscode.window.showSaveDialog({ defaultUri: vscode.Uri.file(path.join(path.dirname(this.file), name)) }))?.fsPath;
    if (to) fs.copyFileSync(part, to);
    fs.rmSync(part, { force: true });
  }

  // the ParaView series, written beside the model as the native program does
  beside(m) {
    try { this.writeBeside(m); }
    catch (e) { vscode.window.showErrorMessage('ccxview: the export could not be written: ' + e.message); }
  }

  writeBeside(m) {
    if (!/^[^/\\]+_paraview(\.pvd|\/[^/\\]+)$/.test(m.name) || m.name.includes('..')) return;
    const to = path.join(path.dirname(this.file), m.name);
    fs.mkdirSync(path.dirname(to), { recursive: true });
    fs.writeFileSync(to, m.data);
  }

  // The model is too large for the tab (it is read into the page's memory): say so instead of failing.
  refuse(bytes, limit) {
    const web = this.panel.webview;
    const native = canOpenNative(this.ctx);
    const nonce = crypto.randomBytes(16).toString('hex');
    const why = `${path.basename(this.file)} needs ${sizeText(bytes)}; the tab takes up to ${sizeText(limit)} (setting ccxview.maxTabFileMB).`;
    const how = native ? 'The native ccxview reads it directly from disk.'
      : 'The file is on the remote machine: copy it to your computer and open it with ccxview there.';
    web.options = { enableScripts: true, localResourceRoots: [] };
    web.html = `<!doctype html>
<html><head><meta charset="utf-8">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; script-src 'nonce-${nonce}'; style-src 'unsafe-inline';">
<style>body { font: 14px system-ui, sans-serif; padding: 3em; } button { padding: 6px 14px; cursor: pointer; }</style>
</head><body>
<h3>Too large for the VS Code tab</h3>
<p>${esc(why)}</p><p>${esc(how)}</p>
${native ? '<button id="open">Open in ccxview</button>' : ''}
<script nonce="${nonce}">const api = acquireVsCodeApi(); const b = document.getElementById('open');
if (b) b.onclick = () => api.postMessage({ type: 'openNative' });</script>
</body></html>`;
    this.fail(why + ' ' + how + ' For an AI agent: ccxview_image and ccxview_values read it without the tab.');
  }

  fail(text) {
    this.failed = true;
    this.log.push(text);
    for (const w of this.waiters.splice(0)) w();
  }

  onMessage(m) {
    if (m.type === 'log') { this.log.push(m.text); if (this.log.length > 1000) this.log.splice(0, 500); }
    else if (m.type === 'failed') { this.ready = false; this.fail(m.text || 'failed'); }
    else if (m.type === 'ready') {
      this.ready = true;
      for (const w of this.waiters.splice(0)) w();
    } else if (m.type === 'boot') this.startServers();
    else if (m.type === 'reload') this.reload();
    else if (m.type === 'pick') this.pick(m.kind);
    else if (m.type === 'beside') this.beside(m);
    else if (m.type === 'download') this.download(m).catch(e => vscode.window.showErrorMessage('ccxview: ' + e.message));
    else if (m.type === 'openNative') vscode.commands.executeCommand('ccxview.openNative', vscode.Uri.file(this.file));
    else if (m.type === 'shot') {
      const done = this.shots.get(m.id);
      this.shots.delete(m.id);
      if (done) done(m);
    }
  }

  waitReady(ms = 90000) {
    if (this.ready || this.failed) return Promise.resolve();
    return new Promise(res => { this.waiters.push(res); setTimeout(res, ms); });
  }

  screenshot() {
    const id = crypto.randomBytes(6).toString('hex');
    return new Promise((res, rej) => {
      const t = setTimeout(() => { this.shots.delete(id); rej(new Error('the view did not answer (is its tab visible?)')); }, 15000);
      this.shots.set(id, m => { clearTimeout(t); m.error ? rej(new Error(m.error)) : res(m.data); });
      this.panel.webview.postMessage({ type: 'shot', id });
    });
  }
}

function provider(ctx) {
  return {
    openCustomDocument: uri => ({ uri, dispose() {} }),
    resolveCustomEditor(doc, panel) {
      const file = doc.uri.fsPath, k = key(file);
      const view = new View(ctx, file, panel, pendingArgs.get(k) || []);
      pendingArgs.delete(k);
      views.set(k, view);
      let timer;
      const watcher = vscode.workspace.createFileSystemWatcher(
        new vscode.RelativePattern(vscode.Uri.file(path.dirname(file)), '*'));
      const stem = path.basename(file, path.extname(file)).toLowerCase();
      const changed = uri => {
        if (!vscode.workspace.getConfiguration('ccxview').get('reloadOnChange')) return;
        const n = path.basename(uri.fsPath).toLowerCase();
        if (!n.startsWith(stem + '.') || !/\.(frd|inp|dat)$/.test(n)) return;
        clearTimeout(timer);   // a solver writes in bursts: wait until it is quiet
        timer = setTimeout(() => { if (fs.existsSync(file)) view.reload(); }, 1500);
      };
      watcher.onDidChange(changed);
      watcher.onDidCreate(changed);
      panel.onDidDispose(() => {
        clearTimeout(timer);
        watcher.dispose();
        view.stopServers();
        if (views.get(k) === view) views.delete(k);
      });
    },
  };
}

async function show(file, args, beside) {
  file = path.resolve(file);
  if (!fs.existsSync(file)) throw new Error('no such file: ' + file);
  const k = key(file);
  let view = views.get(k);
  if (view) {
    if (args) { view.args = args; view.render(); }
    view.panel.reveal(undefined, true);
  } else {
    pendingArgs.set(k, args || []);
    const type = /\.frd$/i.test(file) ? 'ccxview.viewer' : 'ccxview.viewerOption';
    await vscode.commands.executeCommand('vscode.openWith', vscode.Uri.file(file), type,
      { viewColumn: beside ? vscode.ViewColumn.Beside : vscode.ViewColumn.Active, preserveFocus: beside });
    for (let i = 0; i < 100 && !(view = views.get(k)); i++) await new Promise(r => setTimeout(r, 100));
    if (!view) throw new Error('the view did not open');
  }
  await view.waitReady(view.served?.length ? 600000 : 90000);
  return { file, ready: view.ready, log: view.log.slice(-40) };
}

function startBridge(ctx) {
  const token = crypto.randomBytes(24).toString('hex');
  const server = http.createServer((req, res) => {
    const reply = (code, obj) => { res.writeHead(code, { 'content-type': 'application/json' }); res.end(JSON.stringify(obj)); };
    if (req.method !== 'POST' || req.headers.authorization !== 'Bearer ' + token) return reply(403, { error: 'forbidden' });
    let body = '';
    req.on('data', d => { body += d; });
    req.on('end', async () => {
      try {
        const p = body ? JSON.parse(body) : {};
        if (req.url === '/show') return reply(200, await show(p.file, p.args || [], true));
        if (req.url === '/views') return reply(200, { views: [...views.values()].map(v => ({ file: v.file, args: v.args, visible: v.panel.visible, ready: v.ready })) });
        if (req.url === '/screenshot' || req.url === '/logs') {
          const all = [...views.values()];
          const v = p.file ? views.get(key(p.file)) : all.find(x => x.panel.active) || all.find(x => x.panel.visible);
          if (!v) throw new Error(p.file ? 'that file has no open ccxview view' : 'no ccxview view is visible');
          if (req.url === '/logs') return reply(200, { file: v.file, ready: v.ready, log: v.log });
          if (!v.panel.visible) { v.panel.reveal(undefined, true); await new Promise(r => setTimeout(r, 800)); }
          return reply(200, { file: v.file, data: await v.screenshot() });
        }
        reply(404, { error: 'unknown route' });
      } catch (e) { reply(500, { error: String(e.message || e) }); }
    });
  });
  const info = path.join(BRIDGES, process.pid + '.json');
  server.listen(0, '127.0.0.1', () => {
    fs.writeFileSync(info, JSON.stringify({
      pid: process.pid, port: server.address().port, token,
      folders: (vscode.workspace.workspaceFolders || []).map(f => f.uri.fsPath),
    }), { mode: 0o600 });
  });
  ctx.subscriptions.push({ dispose() { server.close(); fs.rmSync(info, { force: true }); } });
}

// The sidebar behind the CCX icon: the workspace's models, one click opens one.
function sidebar(ctx) {
  const changed = new vscode.EventEmitter();
  let found = [];
  const scan = async () => {
    const all = await vscode.workspace.findFiles('**/*.{frd,inp,FRD,INP}', '**/{node_modules,.git}/**', 2000);
    // a deck with its results beside it is one model: list the .frd
    const frd = new Set(all.filter(u => /\.frd$/i.test(u.fsPath)).map(u => key(u.fsPath.slice(0, -4))));
    found = all.filter(u => /\.frd$/i.test(u.fsPath) || !frd.has(key(u.fsPath.slice(0, -4))))
      .sort((a, b) => a.fsPath.localeCompare(b.fsPath));
    changed.fire();
  };
  const watcher = vscode.workspace.createFileSystemWatcher('**/*.{frd,inp}', false, true, false);
  let timer;
  const soon = () => { clearTimeout(timer); timer = setTimeout(scan, 500); };
  watcher.onDidCreate(soon);
  watcher.onDidDelete(soon);
  scan();
  ctx.subscriptions.push(watcher, changed, vscode.workspace.onDidChangeWorkspaceFolders(soon),
    vscode.commands.registerCommand('ccxview.refresh', scan),
    vscode.window.registerTreeDataProvider('ccxview.models', {
      onDidChangeTreeData: changed.event,
      getChildren: el => el ? [] : found,
      getTreeItem: uri => {
        const item = new vscode.TreeItem(uri);
        const dir = path.dirname(vscode.workspace.asRelativePath(uri, false));
        item.description = dir === '.' ? '' : dir;
        item.command = { command: 'ccxview.open', title: 'Open in ccxview', arguments: [uri] };
        return item;
      },
    }));
}

async function connectAgents(mcp) {
  const spec = agents.serverSpec(mcp);
  const copy = { label: '$(clippy) Copy configuration', detail: 'for any other MCP client' };
  const picked = await vscode.window.showQuickPick([...agents.targets(), copy], {
    canPickMany: true, title: 'Add the ccxview MCP server to...',
    placeHolder: 'GitHub Copilot in VS Code already has it. Pick the other agents you use.',
  });
  for (const t of picked || []) {
    if (t === copy) {
      await vscode.env.clipboard.writeText(JSON.stringify({ mcpServers: { ccxview: spec } }, null, 2));
      vscode.window.showInformationMessage('ccxview: MCP configuration copied.');
      continue;
    }
    try {
      const where = t.add(spec);
      vscode.window.showInformationMessage('ccxview: added to ' + t.label + ' (' + where + '). Restart it to pick the server up.');
    } catch (e) { vscode.window.showErrorMessage('ccxview, ' + t.label + ': ' + (e.stderr || e.message)); }
  }
}

function activate(ctx) {
  fs.mkdirSync(BRIDGES, { recursive: true });
  sweep(path.join(ctx.globalStorageUri.fsPath, 'serve'));
  // a path that survives extension updates, for agents configured outside VS Code
  const mcp = path.join(HOME, 'mcp.js');
  fs.copyFileSync(path.join(ctx.extensionPath, 'mcp.js'), mcp);
  const writeConfig = () => {
    const exe = executable(ctx);
    makeRunnable(exe);
    fs.writeFileSync(path.join(HOME, 'config.json'), JSON.stringify({ executable: exe, platform: PLATFORM }));
  };
  writeConfig();
  startBridge(ctx);
  sidebar(ctx);

  const opts = { webviewOptions: { retainContextWhenHidden: true }, supportsMultipleEditorsPerDocument: false };
  const target = uri => uri || vscode.window.activeTextEditor?.document.uri;
  ctx.subscriptions.push(
    vscode.window.registerCustomEditorProvider('ccxview.viewer', provider(ctx), opts),
    vscode.window.registerCustomEditorProvider('ccxview.viewerOption', provider(ctx), opts),
    vscode.workspace.onDidChangeConfiguration(e => e.affectsConfiguration('ccxview.executable') && writeConfig()),
    vscode.commands.registerCommand('ccxview.open', uri => {
      uri = target(uri);
      if (!uri) return vscode.window.showInformationMessage('ccxview: open or select a model file first.');
      return show(uri.fsPath, null, false).catch(e => vscode.window.showErrorMessage('ccxview: ' + e.message));
    }),
    vscode.commands.registerCommand('ccxview.openNative', uri => {
      uri = target(uri);
      const exe = executable(ctx);
      if (!exe) return vscode.window.showErrorMessage(NO_NATIVE);
      makeRunnable(exe);
      const child = spawn(exe, uri ? [uri.fsPath] : [], { detached: true, stdio: 'ignore' });
      child.on('error', e => vscode.window.showErrorMessage('ccxview: ' + e.message));
      child.unref();
    }),
    vscode.commands.registerCommand('ccxview.connectAgents', () => connectAgents(mcp)),
    vscode.commands.registerCommand('ccxview.pick', async () => {
      const uris = await vscode.window.showOpenDialog({ filters: { 'CalculiX models': ['frd', 'inp', 'dat', 'fbd', 'stl'] } });
      if (uris?.length) vscode.commands.executeCommand('ccxview.open', uris[0]);
    }),
    vscode.lm.registerMcpServerDefinitionProvider('ccxview', {
      provideMcpServerDefinitions: () => [
        new vscode.McpStdioServerDefinition('ccxview', process.execPath, [mcp], { ELECTRON_RUN_AS_NODE: '1' }),
      ],
    }),
  );
}

module.exports = { activate, deactivate() {} };
