// Ownership / ACL test: drives Terminal through QMP key events and checks
// the kernel serial log for the new three-tier permission model.
// Usage: node tools/perm-test.js <qemu.exe>
const {spawn, spawnSync} = require('child_process');
const fs = require('fs');
const readline = require('readline');
const zlib = require('zlib');
const assert = require('assert');
const exe = process.argv[2];
if (!exe) { console.error('usage: node tools/perm-test.js <qemu.exe>'); process.exit(2); }
// Fresh personal volume for this run.
let r = spawnSync(process.execPath, ['tools/mkfs.js', 'build/perm-data.img', '1', '--mbr=2048'], {encoding: 'utf8'});
if (r.status) { console.error(r.stdout, r.stderr); process.exit(2); }
const args = ['-machine','pc,vmport=on','-accel','tcg','-cpu','qemu64','-m','512','-vga','vmware',
  '-netdev','user,id=n0','-device','rtl8139,netdev=n0','-drive','file=build/Statky.img,format=raw,if=ide,snapshot=on',
  '-boot','c','-drive','file=build/perm-data.img,format=raw,if=ide,index=1','-display','none',
  '-qmp','stdio','-serial','file:build/perm.log'];
const share = require('path').join(require('path').dirname(exe), 'share');
if (fs.existsSync(share)) args.unshift('-L', share);
try { fs.unlinkSync('build/perm.log'); } catch (e) {}
const sleep = n => new Promise(r => setTimeout(r, n));
const vm = spawn(exe, args, { windowsHide: true });
vm.stderr.pipe(process.stderr);
let id = 0; const pending = new Map();
readline.createInterface({ input: vm.stdout }).on('line', line => {
  let m; try { m = JSON.parse(line); } catch (e) { return; }
  if (pending.has(m.id)) { pending.get(m.id)(m); pending.delete(m.id); }
});
function send(execute, a = {}) {
  return new Promise((resolve, reject) => {
    const n = ++id; pending.set(n, msg => msg.error ? reject(Error(JSON.stringify(msg.error))) : resolve(msg.return));
    vm.stdin.write(JSON.stringify({ execute, arguments: a, id: n }) + '\n');
  });
}
const SW = 1152, SH = 720;
const move = (x, y) => send('input-send-event', { events: [{ type: 'abs', data: { axis: 'x', value: Math.round(x * 32767 / (SW - 1)) } }, { type: 'abs', data: { axis: 'y', value: Math.round(y * 32767 / (SH - 1)) } }] });
const btn = (down, button = 'left') => send('input-send-event', { events: [{ type: 'btn', data: { button, down } }] });
async function click(x, y, button = 'left') { await move(x, y); await sleep(60); await btn(true, button); await sleep(60); await btn(false, button); await sleep(350); }
function qcodes(ch) {
  if (ch === ' ') return ['spc'];
  if (ch === ':') return ['shift', 'semicolon'];
  if (ch === '/') return ['slash'];
  if (ch === '.') return ['dot'];
  if (ch === '-') return ['minus'];
  if (ch === '_') return ['shift', 'minus'];
  if (ch >= 'A' && ch <= 'Z') return ['shift', ch.toLowerCase()];
  return [ch];
}
async function type(keys) {
  for (const k of keys) {
    const chord = (k.map ? k : qcodes(k)).map(q => ({ type: 'qcode', data: q }));
    await send('send-key', { keys: chord, 'hold-time': 25 });
    await sleep(55);
  }
}
const line = s => [...s].flatMap(c => [qcodes(c)]).concat([['ret']]);
function crc32(buf) { let c, crc = 0xffffffff; for (let n = 0; n < buf.length; n++) { c = (crc ^ buf[n]) & 0xff; for (let k = 0; k < 8; k++) c = c & 1 ? (crc >>> 1) ^ 0xedb88320 : c >>> 1; crc = (crc >>> 8) ^ c; } return (crc ^ 0xffffffff) >>> 0; }
function chunk(t, d) { const l = Buffer.alloc(4); l.writeUInt32BE(d.length); const td = Buffer.concat([Buffer.from(t), d]); const c = Buffer.alloc(4); c.writeUInt32BE(crc32(td)); return Buffer.concat([l, td, c]); }
function ppmToPng(file, png) {
  const b = fs.readFileSync(file); let pos = 0;
  const tok = () => { while (b[pos] === 0x23) { while (b[pos] !== 10) pos++; } const s = pos; while (b[pos] > 32) pos++; const t = b.slice(s, pos).toString(); pos++; return t; };
  const magic = tok(), w = parseInt(tok()), h = parseInt(tok()); tok();
  if (magic !== 'P6') throw new Error('bad ppm');
  const raw = b.slice(pos), stride = w * 3, rows = Buffer.alloc((stride + 1) * h);
  for (let y = 0; y < h; y++) { rows[y * (stride + 1)] = 0; raw.copy(rows, y * (stride + 1) + 1, y * stride, y * stride + stride); }
  const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 2;
  fs.writeFileSync(png, Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(rows)), chunk('IEND', Buffer.alloc(0))]));
  console.log('saved', png);
}
async function shot(name) { await sleep(700); await send('screendump', { filename: 'build/' + name + '.ppm' }); await sleep(500); ppmToPng('build/' + name + '.ppm', 'build/' + name + '.png'); try { fs.unlinkSync('build/' + name + '.ppm'); } catch (e) {} }
const log = () => { try { return fs.readFileSync('build/perm.log', 'utf8'); } catch (e) { return ''; } };
function countLog(text) { return log().split(text).length - 1; }
async function waitLog(text, ms = 20000) { const t = Date.now(); while (Date.now() - t < ms) { if (log().includes(text)) return true; await sleep(150); } throw new Error('timeout waiting for log: ' + text); }
async function waitCount(text, need, ms = 20000) { const t = Date.now(); while (Date.now() - t < ms) { if (countLog(text) >= need) return true; await sleep(150); } throw new Error('timeout waiting for ' + need + ' x ' + text + ' (have ' + countLog(text) + ')'); }
async function cmd(s, ms = 500) { await type(line(s)); await sleep(ms); }
(async () => {
  await send('qmp_capabilities');
  await waitLog('Desktop frame', 60000);
  await sleep(1500);
  await click(701, 694);                 // Terminal on the dock
  await sleep(1200);

  // 1) Standard user creates a file on D:\udir and owns it.
  await cmd('login User statky'); await waitLog('Account session: User');
  await cmd('d:'); await cmd('mkdir udir'); await cmd('cd udir'); await cmd('touch my.txt', 700);
  await cmd('stat my.txt', 800); await shot('perm-1-stat-user');
  await cmd('chmod my.txt 7 1'); await waitLog('Permissions changed: my.txt');
  await cmd('stat my.txt', 800); await shot('perm-2-chmod-owner');

  // 2) Guest cannot delete anything on D:.
  await cmd('login Guest'); await waitLog('Account session: Guest');
  await cmd('del my.txt'); await waitCount('Permission denied: FS delete', 1);
  await shot('perm-3-guest-denied');

  // 3) Another standard user (alice) can read but not delete/chmod/take over User's file.
  await cmd('login Administrator statky'); await waitLog('Account session: Administrator');
  await cmd('useradd alice pass123 user'); await waitLog('Account added: alice');
  await cmd('login alice pass123'); await waitCount('Account session: alice', 1);
  await cmd('del my.txt'); await waitCount('Permission denied: FS delete', 2);
  await cmd('chmod my.txt 7 1'); await waitCount('Permission denied: FS chmod', 1);
  await cmd('takeown my.txt'); await waitCount('Permission denied: take ownership', 1);
  await shot('perm-4-alice-denied');

  // 4) Protected system file: admin cannot delete/modify it directly...
  await cmd('login Administrator statky'); await waitCount('Account session: Administrator', 2);
  await cmd('c:'); await cmd('cd /System/Drivers');
  await cmd('del Net.sys'); await waitCount('Permission denied: FS delete', 3);
  await cmd('chmod Net.sys 7 1'); await waitCount('Permission denied: FS chmod', 2);
  await cmd('stat Net.sys', 800); await shot('perm-5-protected-stat');
  // ...until taking ownership, after which the admin owns and can chmod it.
  await cmd('takeown Net.sys'); await waitLog('Ownership taken: Net.sys');
  await cmd('chmod Net.sys 7 1'); await waitCount('Permissions changed: Net.sys', 1);
  await cmd('stat Net.sys', 800); await shot('perm-6-admin-taken');

  // 5) SYSTEM (特殊权限) can take ownership of protected items.
  await cmd('login SYSTEM statky-root'); await waitLog('Account session: SYSTEM');
  await cmd('takeown Net.sys'); await waitCount('Ownership taken: Net.sys', 2);
  await cmd('stat Net.sys', 800); await shot('perm-7-system-taken');
  await cmd('login Administrator statky'); await waitCount('Account session: Administrator', 3);

  const text = log();
  for (const k of ['Account added: alice', 'Permissions changed: my.txt', 'Permission denied: FS delete',
                   'Permission denied: FS chmod', 'Permission denied: take ownership',
                   'Ownership taken: Net.sys', 'Permissions changed: Net.sys', 'Account session: SYSTEM'])
    assert(text.includes(k), 'missing log: ' + k);
  assert(countLog('Permission denied: FS delete') >= 3, 'expected 3 delete denials');
  console.log('PASS ownership, ACL and three-tier role enforcement');
  const p = new Promise(r => vm.once('close', r));
  await send('quit'); await p; process.exit(0);
})().catch(async e => { console.error(e); try { await shot('perm-fail'); } catch (_) {} try { vm.kill(); } catch (_) {} process.exit(1); });