// Runs in the webview: fetches the model's files, puts them in the Emscripten
// file system, then starts ccxview with the same argv the native program takes.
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

  // a webview cannot download: ccxview's exports go to a Save dialog instead
  const blobs = new Map();
  const createURL = URL.createObjectURL.bind(URL);
  URL.createObjectURL = o => { const u = createURL(o); if (o instanceof Blob) blobs.set(u, o); return u; };
  const click = HTMLAnchorElement.prototype.click;
  HTMLAnchorElement.prototype.click = function () {
    const blob = this.download && blobs.get(this.href);
    if (!blob) return click.call(this);
    blobs.delete(this.href);
    const name = this.download, r = new FileReader();
    r.onload = () => vscode.postMessage({ type: 'download', name, data: r.result.slice(r.result.indexOf(',') + 1) });
    r.readAsDataURL(blob);
  };

  window.addEventListener('message', e => {
    const m = e.data;
    if (m.type !== 'shot') return;
    try {
      const url = canvas.toDataURL('image/png');
      vscode.postMessage({ type: 'shot', id: m.id, data: url.slice(url.indexOf(',') + 1) });
    } catch (err) { vscode.postMessage({ type: 'shot', id: m.id, error: String(err) }); }
  });

  const fail = t => {
    status.textContent = t;
    if (!status.isConnected) document.body.appendChild(status);
    vscode.postMessage({ type: 'failed', text: t });
  };

  // The .frd files go straight into the WebAssembly heap, the rest into its file system.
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
  // a block the server wrote: into the heap, then registered under a path (once: freed when read)
  const hold = (path, ptr, size, once) => {
    const len = path.length * 4 + 1, name = Module._malloc(len);
    Module.stringToUTF8(path, name, len);
    Module._cv_web_file(name, ptr, size, once);
    Module._free(name);
  };
  const put = async f => {
    const p = '/ccx/' + f.name;
    Module.FS.mkdirTree(p.slice(0, p.lastIndexOf('/')));
    if (!/\.frd$/i.test(f.name)) {
      Module.FS.writeFile(p, new Uint8Array(await (await get(f)).arrayBuffer()), { canOwn: true });
      return;
    }
    const ptr = await intoHeap(f);
    Module.FS.writeFile(p, new Uint8Array(0));    // it has to exist: the deck beside it is looked for
    hold(p, ptr, f.size, 0);
  };

  // A model too large for the tab (C.served): its .frd stays with the native ccxview, which
  // sends the mesh once and then single fields.
  let indexed, waiting = 0;
  const index = new Promise((res, rej) => { indexed = { res, rej }; });
  const busy = n => {
    waiting += n;
    status.textContent = 'loading field...';
    if (waiting && !status.isConnected) document.body.appendChild(status);
    else if (!waiting) status.remove();
  };
  const putIndex = async () => {
    status.textContent = 'reading ' + C.served + ' (a large file takes a while)...';
    vscode.postMessage({ type: 'boot' });
    const f = await index;
    const ptr = await intoHeap(f);
    const p = '/ccx/' + C.served;
    Module.FS.mkdirTree('/ccx');
    Module.FS.writeFile(p, new Uint8Array(0));
    hold(p, ptr, f.size, 1);
  };
  const field = async m => {
    try {
      if (m.error) throw new Error(m.error);
      const ptr = await intoHeap(m);
      Module._cv_web_field(m.id, ptr, m.size / 4);
    } catch (e) {
      const len = e.message.length * 4 + 1, why = Module._malloc(len);
      Module.stringToUTF8(e.message, why, len);
      Module._cv_web_field_failed(m.id, why);
      Module._free(why);
    }
    busy(-1);
    vscode.postMessage({ type: 'got', id: m.id });
  };
  window.addEventListener('message', e => {
    const m = e.data;
    if (m.type === 'index') m.error ? indexed.rej(new Error(m.error)) : indexed.res(m);
    else if (m.type === 'field') field(m);
  });

  window.Module = {
    canvas,
    arguments: C.argv,
    noInitialRun: true,
    cvWant: id => { busy(1); vscode.postMessage({ type: 'want', id }); },
    print: t => { console.log(t); log(t); },
    printErr: t => { console.error(t); log(t); },
    onAbort: what => fail('ccxview stopped: ' + what),
    onRuntimeInitialized: async () => {
      try {
        for (const f of C.files) await put(f);
        if (C.served) await putIndex();
      } catch (e) { return fail('could not read the model: ' + (e?.message || e?.stack || String(e))); }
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
