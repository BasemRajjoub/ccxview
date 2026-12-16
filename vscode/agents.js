// Registering the ccxview MCP server with AI agents. No vscode dependency.
const fs = require('fs');
const os = require('os');
const path = require('path');
const { execFileSync } = require('child_process');

function which(cmd) {
  try {
    const out = process.platform === 'win32'
      ? execFileSync('where.exe', [cmd], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'], windowsHide: true })
      : execFileSync('/bin/sh', ['-c', 'command -v "$1"', 'sh', cmd], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] });
    return out.split(/\r?\n/).map(s => s.trim()).filter(s => s && path.isAbsolute(s));
  } catch { return []; }
}

// Node if the user has it; otherwise VS Code's own binary running as Node. On macOS
// and Linux by full path: apps started from the Dock or a desktop menu (Claude
// Desktop) do not get the shell's PATH, where nvm or Homebrew put node.
function serverSpec(mcp) {
  const node = which('node')[0];
  if (!node) return { command: process.execPath, args: [mcp], env: { ELECTRON_RUN_AS_NODE: '1' } };
  return { command: process.platform === 'win32' ? 'node' : node, args: [mcp] };
}

// where the Claude Code installers put it, for a VS Code whose PATH lacks it
function findClaude() {
  const found = which('claude');
  if (process.platform === 'win32') return found.find(p => /\.(exe|cmd)$/i.test(p)) || found[0];
  if (found[0]) return found[0];
  const home = os.homedir();
  return [path.join(home, '.local', 'bin', 'claude'), path.join(home, '.claude', 'local', 'claude'),
    '/opt/homebrew/bin/claude', '/usr/local/bin/claude'].find(p => fs.existsSync(p));
}

// the file as it was before we first touched it
function backup(file) {
  if (!fs.existsSync(file + '.ccxview-backup')) fs.copyFileSync(file, file + '.ccxview-backup');
}

function addJson(file, spec) {
  let cfg = {};
  if (fs.existsSync(file)) {
    const raw = fs.readFileSync(file, 'utf8');
    if (raw.trim()) {
      try { cfg = JSON.parse(raw); }
      catch { throw new Error(file + ' is not plain JSON, so it was left alone. Use "Copy configuration" and paste it in by hand.'); }
    }
    backup(file);
  }
  (cfg.mcpServers ||= {}).ccxview = spec;
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, JSON.stringify(cfg, null, 2) + '\n');
  return file;
}

function addToml(file, spec) {
  let raw = fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : '';
  if (raw) backup(file);
  // drop an earlier entry of ours: its table and sub-tables, up to the next other table
  const kept = [];
  let ours = false;
  for (const line of raw.split('\n')) {
    if (/^\s*\[/.test(line)) ours = /^\s*\[mcp_servers\.ccxview[\].]/.test(line);
    if (!ours) kept.push(line);
  }
  raw = kept.join('\n').trimEnd();
  let add = `[mcp_servers.ccxview]\ncommand = ${JSON.stringify(spec.command)}\nargs = ${JSON.stringify(spec.args)}\n`;
  if (spec.env) add += `\n[mcp_servers.ccxview.env]\n${Object.entries(spec.env).map(([k, v]) => `${k} = ${JSON.stringify(v)}`).join('\n')}\n`;
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, (raw ? raw + '\n\n' : '') + add);
  return file;
}

function claudeCode(spec) {
  const bin = findClaude();
  if (!bin) throw new Error('the "claude" command was not found on PATH');
  const run = args => process.platform === 'win32' && /\.cmd$/i.test(bin)
    ? execFileSync('cmd.exe', ['/c', bin, ...args], { encoding: 'utf8', windowsHide: true, stdio: 'pipe' })
    : execFileSync(bin, args, { encoding: 'utf8', windowsHide: true, stdio: 'pipe' });
  try { run(['mcp', 'remove', '--scope', 'user', 'ccxview']); } catch {}
  const env = Object.entries(spec.env || {}).flatMap(([k, v]) => ['-e', `${k}=${v}`]);
  run(['mcp', 'add', '--scope', 'user', 'ccxview', ...env, '--', spec.command, ...spec.args]);
  return 'Claude Code user settings';
}

function targets(home = os.homedir()) {
  const desktop = process.platform === 'win32' ? path.join(process.env.APPDATA || path.join(home, 'AppData', 'Roaming'), 'Claude')
    : process.platform === 'darwin' ? path.join(home, 'Library', 'Application Support', 'Claude') : path.join(home, '.config', 'Claude');
  const json = (label, file) => ({ label, detail: file, add: s => addJson(file, s) });
  return [
    { label: 'Claude Code', detail: 'claude mcp add --scope user', add: claudeCode },
    json('Claude Desktop', path.join(desktop, 'claude_desktop_config.json')),
    json('Cursor', path.join(home, '.cursor', 'mcp.json')),
    json('Windsurf', path.join(home, '.codeium', 'windsurf', 'mcp_config.json')),
    json('Gemini CLI', path.join(home, '.gemini', 'settings.json')),
    { label: 'Codex', detail: path.join(home, '.codex', 'config.toml'), add: s => addToml(path.join(home, '.codex', 'config.toml'), s) },
  ];
}

module.exports = { serverSpec, targets, addJson, addToml };
