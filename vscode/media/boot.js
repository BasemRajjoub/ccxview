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

  let files;
  try {
    files = await Promise.all(C.files.map(async f => {
      const r = await fetch(f.url);
      if (!r.ok) throw new Error(f.name + ': ' + r.status);
      return { name: f.name, data: new Uint8Array(await r.arrayBuffer()) };
    }));
  } catch (e) { return fail('could not read the model: ' + e.message); }

  window.Module = {
    canvas,
    arguments: C.argv,
    preRun: [() => {
      for (const f of files) {
        const p = '/ccx/' + f.name;
        Module.FS.mkdirTree(p.slice(0, p.lastIndexOf('/')));
        Module.FS.writeFile(p, f.data);
      }
      files = null;
    }],
    print: t => { console.log(t); log(t); },
    printErr: t => { console.error(t); log(t); },
    onAbort: what => fail('ccxview stopped: ' + what),
    onRuntimeInitialized: () => {
      status.remove();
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
