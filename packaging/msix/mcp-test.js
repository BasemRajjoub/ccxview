// mcp-test.js MODEL.frd OUT.png -- the MCP server (vscode/mcp.js) as an agent uses it,
// running ccxview by CCXVIEW_EXE: values and a picture. Exit 1 on any failure.
const fs = require('fs');
const path = require('path');
const readline = require('readline');
const { spawn } = require('child_process');

const [model, out] = process.argv.slice(2).map(p => path.resolve(p));
const server = spawn(process.execPath, [path.join(__dirname, '..', '..', 'vscode', 'mcp.js')], { stdio: ['pipe', 'pipe', 'inherit'] });
const waiting = new Map();
readline.createInterface({ input: server.stdout }).on('line', l => {
  const m = JSON.parse(l);
  waiting.get(m.id)?.(m);
});
let id = 0;
const call = (method, params) => new Promise((res, rej) => {
  const n = ++id, timer = setTimeout(() => rej(new Error(method + ': no answer in 5 minutes')), 300000);
  waiting.set(n, m => { clearTimeout(timer); res(m); });
  server.stdin.write(JSON.stringify({ jsonrpc: '2.0', id: n, method, params }) + '\n');
});

(async () => {
  await call('initialize', { protocolVersion: '2025-06-18', capabilities: {}, clientInfo: { name: 'test', version: '1' } });
  for (const [name, args] of [['ccxview_info', { file: model }], ['ccxview_image', { file: model, save: out }]]) {
    const m = await call('tools/call', { name, arguments: args });
    const said = (m.result?.content || []).filter(c => c.type === 'text').map(c => c.text).join('\n') || JSON.stringify(m.error);
    console.log(`--- ${name}\n${said.slice(0, 1500)}`);
    if (!m.result || m.result.isError) throw new Error(name + ' failed');
  }
  if (!fs.existsSync(out)) throw new Error('no picture at ' + out);
  server.kill();
})().catch(e => { console.error(e.message); server.kill(); process.exit(1); });
