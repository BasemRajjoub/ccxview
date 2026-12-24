// Runs in the webview: fetches the model's files, puts them in the Emscripten file system
// (the .frd straight into its memory), then starts ccxview with the same argv the native
// program takes. A model too large for that (C.served) keeps its .frd with a native
// ccxview, which sends the mesh once and then single fields.
(async () => {
  const vscode = acquireVsCodeApi();
  const C = window.CCX;
  const canvas = document.getElementById('canvas');
  const status = document.getElementById('status');
  const log = t => vscode.postMessage({ type: 'log', text: String(t) });
  canvas.addEventListener('contextmenu', e => e.preventDefault());
  window.addEventListener('error', e => log('js error: ' + e.message + ' (' + e.filename + ':' + e.lineno + ')'));
  window.addEventListener('unhandledrejection', e => log('unhandled rejection: ' + (e.reason?.stack || e.reason)));
  canvas.addEventListener('webglcontextlost', () => log('webgl context lost'));
  const warn = console.warn.bind(console);
  console.warn = (...a) => { warn(...a); log('warn: ' + a.join(' ')); };

  // keep the last frame readable, for screenshots
  const getContext = HTMLCanvasElement.prototype.getContext;
  HTMLCanvasElement.prototype.getContext = function (type, attrs) {
    return getContext.call(this, type, /webgl/.test(type) ? { ...attrs, preserveDrawingBuffer: true } : attrs);
  };

  // a webview cannot download: the extension saves ccxview's exports, sent in pieces
  const blobs = new Map();
  const createURL = URL.createObjectURL.bind(URL);
  URL.createObjectURL = o => { const u = createURL(o); if (o instanceof Blob) blobs.set(u, o); return u; };
  const click = HTMLAnchorElement.prototype.click;
  let downloads = 0, sending = Promise.resolve();
  const save = async (id, name, blob) => {
    const PIECE = 8 << 20;
    for (let at = 0; at === 0 || at < blob.size; at += PIECE) {
      const data = new Uint8Array(await blob.slice(at, at + PIECE).arrayBuffer());
      vscode.postMessage({ type: 'download', id, name, data, done: at + PIECE >= blob.size });
    }
  };
  HTMLAnchorElement.prototype.click = function () {
    const blob = this.download && blobs.get(this.href);
    if (!blob) return click.call(this);
    blobs.delete(this.href);
    const id = ++downloads, name = this.download;
    sending = sending.then(() => save(id, name, blob)).catch(e => log('export: ' + e.message));
  };

  window.addEventListener('message', e => {
    const m = e.data;
    if (m.type !== 'shot') return;
    try {
      const url = canvas.toDataURL('image/png');
      vscode.postMessage({ type: 'shot', id: m.id, data: url.slice(url.indexOf(',') + 1) });
    } catch (err) { vscode.postMessage({ type: 'shot', id: m.id, error: String(err) }); }
  });

  const say = t => {
    status.textContent = t;
    if (!status.isConnected) document.body.appendChild(status);
  };
  const fail = t => { say(t); vscode.postMessage({ type: 'failed', text: t }); };
  const why = e => e?.message || e?.stack || String(e);

  const get = async f => {
    const r = await fetch(f.url);
    if (!r.ok) throw new Error(f.name + ': ' + r.status);
    return r;
  };
  const intoHeap = async f => {
    const r = await get(f);
    const ptr = Module._malloc(f.size || 1) >>> 0;
    if (!ptr) throw new Error(f.name + ': out of memory');
    let n = 0;
    for (const reader = r.body.getReader(); ;) {
      const { done, value } = await reader.read();
      if (done) break;
      if (n + value.length > f.size) throw new Error(f.name + ' changed while it was read');
      Module.HEAPU8.set(value, ptr + n);   // HEAPU8 afresh: growing the memory replaces it
      n += value.length;
    }
    if (n !== f.size) throw new Error(f.name + ' changed while it was read');
    return ptr;
  };
  const cString = text => {
    const len = text.length * 4 + 1, p = Module._malloc(len);
    Module.stringToUTF8(text, p, len);
    return p;
  };
  // a block in the heap, registered under a path (once: freed when read)
  const hold = (path, ptr, size, once) => {
    const name = cString(path);
    const ok = Module._cv_web_file(name, ptr, size, once);
    Module._free(name);
    if (!ok) throw new Error('too many result files for one tab');
  };
  const mount = (path, data) => {
    Module.FS.mkdirTree(path.slice(0, path.lastIndexOf('/')));
    Module.FS.writeFile(path, data, { canOwn: true });
  };
  const put = async (f, path = '/ccx/' + f.name) => {
    if (!/\.frd$/i.test(f.name)) return mount(path, new Uint8Array(await (await get(f)).arrayBuffer()));
    const ptr = await intoHeap(f);
    mount(path, new Uint8Array(0));        // it has to exist: the deck beside it is looked for
    hold(path, ptr, f.size, 0);
  };
  // the mesh and field list of a served .frd; its fields are read from m.fields as needed
  const putIndex = async (m, path) => {
    if (m.error) throw new Error(m.error);
    Module.cvFields = { url: m.fields };
    const ptr = await intoHeap(m);
    mount(path, new Uint8Array(0));
    hold(path, ptr, m.size, 1);
  };

  // answers to 'boot' and 'pick', waited for in turn
  const inbox = [], waiting = [];
  const next = () => new Promise(res => inbox.length ? res(inbox.shift()) : waiting.push(res));
  const served = async names => {
    if (!names.length) return;
    say('reading ' + names.join(', ') + ' (a large file takes a while)...');
    vscode.postMessage({ type: 'boot' });
    for (let i = 0; i < names.length; i++) {
      const m = await next();
      await putIndex(m, '/ccx/' + m.name);
    }
  };

  const reload = async m => {
    try {
      for (const f of m.files) await put(f);
      await served(m.served);
      status.remove();
      Module._cv_web_reload();
      setTimeout(() => vscode.postMessage({ type: 'ready' }), 500);
    } catch (e) { fail('could not reload the model: ' + why(e)); }
  };
  const picked = async m => {
    try {
      if (m.path) {
        Module.FS.mkdirTree('/open');
        if (m.index) await putIndex(m.index, m.path);
        else await put(m.file, m.path);
        Module.cvPickPath = m.path;
      }
      Module.cvPick = m.path ? 2 : 0;
    } catch (e) { Module.cvPick = 0; log('could not open: ' + why(e)); }
    status.remove();
  };
  window.addEventListener('message', e => {
    const m = e.data;
    if (m.type === 'index') waiting.length ? waiting.shift()(m) : inbox.push(m);
    else if (m.type === 'reload') reload(m);
    else if (m.type === 'picked') picked(m);
  });

  window.Module = {
    canvas,
    arguments: C.argv,
    noInitialRun: true,
    // the model (0) and compare (2) pickers are VS Code's: the page cannot reach a large file
    cvPickHost: kind => vscode.postMessage({ type: 'pick', kind }),
    cvReload: () => vscode.postMessage({ type: 'reload' }),
    // a file the native program would write beside the model
    cvBeside: (name, data) => vscode.postMessage({ type: 'beside', name, data }),
    print: t => { console.log(t); log(t); },
    printErr: t => { console.error(t); log(t); },
    onAbort: what => fail('ccxview stopped: ' + what),
    onRuntimeInitialized: async () => {
      try {
        for (const f of C.files) await put(f);
        await served(C.served);
      } catch (e) { return fail('could not read the model: ' + why(e)); }
      status.remove();
      Module.callMain(C.argv);
      // main() loads the model on this thread; report once a few frames are drawn
      setTimeout(() => vscode.postMessage({ type: 'ready' }), 1500);
    },
  };
  const s = document.createElement('script');
  s.id = 'mainScript';
  s.nonce = C.nonce;
  s.src = C.script;
  s.onerror = () => fail('could not load ccxview.js');
  document.body.appendChild(s);
})();
