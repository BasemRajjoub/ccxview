// Drives the extension in a real VS Code, with its own HOME and profile:
//   DISPLAY=:77 node scripts/vscode-e2e.mjs WORKDIR MODEL [--settings JSON] [--shot OUT.png] [--wait S] [--replace NEW.frd] [-- ccxview args]
// prints the view's log; exit 0 when the view loaded the model.
import { spawn, execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';

const argv = process.argv.slice(2);
const dash = argv.indexOf('--');
const viewArgs = dash < 0 ? [] : argv.splice(dash).slice(1);
const opt = name => { const i = argv.indexOf(name); return i < 0 ? null : argv.splice(i, 2)[1]; };
const replace = opt('--replace'), settings = opt('--settings'), shot = opt('--shot'), wait = +(opt('--wait') ?? 4);
const [work, model] = argv.map(a => path.resolve(a));
const root = path.resolve(import.meta.dirname, '..');
const home = path.join(work, 'home'), data = path.join(work, 'data');
fs.rmSync(work, { recursive: true, force: true, maxRetries: 10, retryDelay: 300 });
for (const d of [home, path.join(data, 'User'), path.join(work, 'ext')]) fs.mkdirSync(d, { recursive: true });
fs.writeFileSync(path.join(data, 'User', 'settings.json'), JSON.stringify({
  'security.workspace.trust.enabled': false, 'workbench.startupEditor': 'none', 'update.mode': 'none',
  'telemetry.telemetryLevel': 'off', ...JSON.parse(settings || '{}'),
}));

const env = { ...process.env, HOME: home };
delete env.WAYLAND_DISPLAY;
for (const k of Object.keys(env)) if (k.startsWith('VSCODE_')) delete env[k];
const code = spawn('code', ['--user-data-dir', data, '--extensions-dir', path.join(work, 'ext'),
  '--extensionDevelopmentPath=' + path.join(root, 'vscode'), '--ozone-platform=x11', '--enable-unsafe-swiftshader',
  '--ignore-gpu-blocklist', '--password-store=basic', '--wait', '--new-window', path.dirname(model)],
  { env, stdio: 'ignore', detached: true });

const sleep = ms => new Promise(r => setTimeout(r, ms));
async function bridge() {
  const dir = path.join(home, '.ccxview-vscode', 'bridges');
  for (let i = 0; i < 300; i++, await sleep(200)) {
    const f = fs.existsSync(dir) && fs.readdirSync(dir)[0];
    if (f) return JSON.parse(fs.readFileSync(path.join(dir, f)));
  }
  throw new Error('VS Code did not start the extension');
}
let ok = false;
try {
  const b = await bridge();
  const post = async (route, body) => (await fetch(`http://127.0.0.1:${b.port}${route}`, {
    method: 'POST', headers: { authorization: 'Bearer ' + b.token }, body: JSON.stringify(body),
  })).json();
  await sleep(3000);
  const t0 = Date.now();
  const r = await post('/show', { file: model, args: viewArgs });
  console.log(`ready=${r.ready} after ${((Date.now() - t0) / 1000).toFixed(1)} s`);
  await sleep(wait * 1000);
  if (replace) {          // the solver wrote the file again: the view reloads by itself
    fs.copyFileSync(replace, model);
    await sleep(wait * 1000);
  }
  console.log((await post('/logs', { file: model })).log?.join('\n') ?? r);
  if (shot) {
    const s = await post('/screenshot', { file: model });
    if (s.data) fs.writeFileSync(shot, Buffer.from(s.data, 'base64')); else console.log('no screenshot:', s.error);
  }
  ok = r.ready;
} finally {
  try { process.kill(-code.pid); } catch {}
  try { execFileSync('pkill', ['-f', '--', data]); } catch {}
}
process.exit(ok ? 0 : 1);
