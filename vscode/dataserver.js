// The native ccxview as the file side of a view (ccxview --serve): one process per view.
// No 'vscode' here, so scripts/serve-test.mjs drives it too.
const { spawn } = require('child_process');
const readline = require('readline');
const path = require('path');

// Resolves once the index is written: { index: {path, bytes}, get(id), dispose() }.
function serve(exe, frd, dir, env, onStart) {
  return new Promise((resolve, reject) => {
    const child = spawn(exe, ['--serve', frd, '--serve-dir', dir], { env, windowsHide: true, stdio: ['pipe', 'pipe', 'pipe'] });
    const pending = new Map();    // field id -> {resolve, reject}[]
    let errors = '', gone = null, opened = false;
    const lost = why => {
      if (gone) return;
      gone = new Error(why);
      reject(gone);
      for (const list of pending.values()) for (const p of list) p.reject(gone);
      pending.clear();
    };
    child.stderr.on('data', d => { errors = (errors + d).slice(-2000); });
    onStart?.(() => { lost('closed'); child.kill(); });
    child.stdin.on('error', () => {});
    child.on('error', e => lost('cannot run ccxview: ' + e.message));
    child.on('close', code => lost(`ccxview stopped (${code}) ${errors}`.trim()));
    readline.createInterface({ input: child.stdout }).on('line', line => {
      let m;
      try { m = JSON.parse(line); } catch { return; }
      if (m.ready) {
        opened = true;
        let tag = 0x80000000;
        const ask = (id, command) => new Promise((res, rej) => {
          if (gone) return rej(gone);
          if (!pending.has(id)) { pending.set(id, []); child.stdin.write(command + '\n'); }
          pending.get(id).push({ resolve: res, reject: rej });
        });
        resolve({
          index: { path: path.join(dir, m.file), bytes: m.bytes, nodes: m.nodes, elems: m.elems, steps: m.steps },
          get: id => ask(id >>> 0, `get ${id >>> 0}`),
          series: (name, nodes) => { const t = ++tag; return ask(t, `series ${t} ${name} ${nodes.join(' ')}`); },
          dispose: () => { lost('closed'); child.stdin.end(); child.kill(); },
        });
      } else if (m.id !== undefined) {
        const list = pending.get(m.id) || [];
        pending.delete(m.id);
        for (const p of list) {
          if (m.error) p.reject(new Error(m.error));
          else p.resolve({ path: path.join(dir, m.file), bytes: m.bytes });
        }
      } else if (m.error && !opened) lost(m.error);
    });
  });
}

module.exports = { serve };
