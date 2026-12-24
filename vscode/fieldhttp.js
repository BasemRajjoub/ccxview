// The fields of served models for the page, which reads them synchronously (so it can
// only be HTTP: a page blocked in a read cannot receive messages). Loopback only, a
// random token in the path. No 'vscode' here.
//   GET /<token>/<model>/<what>/<offset>/<length>  ->  'K' + up to CHUNK bytes of it, or 'E' + why
// what: a field id, or series.<NAME>.<node>.<node>... (those nodes in every increment).
// The status byte also keeps float data from being taken for a byte-order mark.
const http = require('http');
const fs = require('fs');
const crypto = require('crypto');

const CHUNK = 16 << 20, KEEP = 2, TIMEOUT = 60000, SERIES_TIMEOUT = 600000;

// server(model) -> what dataserver.serve resolved to, or undefined
function fields(server, log = () => {}) {
  const token = crypto.randomBytes(24).toString('hex');
  const kept = [];   // [key, Buffer], newest last
  const loading = new Map();   // key -> promise: asked again while it is read, read once
  const load = (model, what) => {
    const key = model + '/' + what;
    if (!loading.has(key)) loading.set(key, read(model, what).finally(() => loading.delete(key)));
    return loading.get(key);
  };
  const read = async (model, what) => {
    const key = model + '/' + what;
    const hit = kept.find(k => k[0] === key);
    if (hit) return hit[1];
    const s = server(model);
    if (!s) throw new Error('that model is closed');
    const t0 = Date.now();
    const [series, name, ...nodes] = what.split('.');
    let f;
    if (series !== 'series') f = await s.get(Number(what));
    else if (/^[A-Za-z0-9_-]{1,15}$/.test(name) && nodes.every(n => /^\d+$/.test(n))) f = await s.series(name, nodes);
    else throw new Error('no such series');
    const data = await fs.promises.readFile(f.path);
    fs.rm(f.path, () => {});
    log(`field ${key}: ${data.length} B in ${Date.now() - t0} ms`);
    kept.push([key, data]);
    if (kept.length > KEEP) kept.shift();
    return data;
  };
  const srv = http.createServer(async (req, res) => {
    const reply = (head, body) => {
      res.writeHead(200, { 'Access-Control-Allow-Origin': '*', 'Cache-Control': 'no-store', 'Content-Length': 1 + body.length });
      res.write(head);
      res.end(body);
    };
    const [, t, model, what, offset, length] = (req.url || '').split('/');
    if (t !== token) { res.writeHead(403); return res.end(); }
    // the page's read has no time-out of its own: it always gets an answer
    const timer = setTimeout(() => { if (!res.headersSent) reply('E', Buffer.from('ccxview did not answer')); }, what?.startsWith('series.') ? SERIES_TIMEOUT : TIMEOUT);
    try {
      const data = await load(Number(model), what);
      if (!res.headersSent) reply('K', data.subarray(Number(offset), Number(offset) + Math.min(Number(length), CHUNK)));
    } catch (e) {
      if (!res.headersSent) reply('E', Buffer.from(String(e.message || e)));
    }
    clearTimeout(timer);
  });
  return new Promise((resolve, reject) => {
    srv.on('error', reject);
    srv.listen(0, '127.0.0.1', () => resolve({
      port: srv.address().port, token, chunk: CHUNK,
      forget: () => { kept.length = 0; },
      close: () => { kept.length = 0; srv.closeAllConnections?.(); srv.close(); },
    }));
  });
}

module.exports = { fields };
