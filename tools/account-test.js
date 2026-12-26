// Interactive test for the account / permission subsystem.
// Usage: node tools/account-test.js <qemu.exe> [extra qemu args...]
// Boots the snapshot image, opens Terminal from the dock and drives it with
// QMP key events, then asserts on the serial log written by the kernel.
const {spawn} = require('child_process');
const fs = require('fs');
const readline = require('readline');
const zlib = require('zlib');
const assert = require('assert');
const exe = process.argv[2];
if (!exe) { console.error('usage: node tools/account-test.js <qemu.exe>'); process.exit(2); }
const args = ['-machine','pc,vmport=on','-accel','tcg','-cpu','qemu64','-m','512','-vga','vmware',
  '-netdev','user,id=n0','-device','rtl8139,netdev=n0','-drive','file=build/Statky.img,format=raw,if=ide,snapshot=on',
  '-boot','c','-drive','file=build/test-data.img,format=raw,if=ide,index=1','-display','none',
  '-qmp','stdio','-serial','file:build/account.log'];
const share = require('path').join(require('path').dirname(exe), 'share');
if (fs.existsSync(share)) args.unshift('-L', share);
try { fs.unlinkSync('build/account.log'); } catch (e) {}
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
const btn = down => send('input-send-event', { events: [{ type: 'btn', data: { button: 'left', down } }] });
async function click(x, y) { await move(x, y); await sleep(60); await btn(true); await sleep(60); await btn(false); await sleep(300); }
async function type(keys) {
  for (let k of keys) {
    const combo = (k.length === 1 && k >= 'A' && k <= 'Z')
      ? [{ type: 'qcode', data: 'shift' }, { type: 'qcode', data: k.toLowerCase() }]
      : [{ type: 'qcode', data: k }];
    await send('send-key', { keys: combo, 'hold-time': 25 });
    await sleep(55);
  }
}
const line = s => [...s].map(c => c === ' ' ? 'spc' : c).concat(['ret']);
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
const log = () => { try { return fs.readFileSync('build/account.log', 'utf8'); } catch (e) { return ''; } };
async function waitLog(text, ms = 20000) { const t = Date.now(); while (Date.now() - t < ms) { if (log().includes(text)) return true; await sleep(200); } throw new Error('timeout waiting for log: ' + text); }
(async () => {
  await send('qmp_capabilities');
  await waitLog('Desktop frame', 60000);
  await sleep(1500);
  await click(701, 694);                 // Terminal on the dock
  await sleep(1200);
  await type(line('whoami')); await shot('acct-1-whoami');
  await type(line('users')); await shot('acct-2-users');
  await type(line('gpu')); await shot('acct-3-gpu');
  await type(line('useradd yinbo2 pass123 admin'));
  await waitLog('Account added: yinbo2');
  await type(line('login yinbo2 pass123'));
  await waitLog('Account session: yinbo2');
  await type(line('whoami')); await shot('acct-4-second-admin');
  await type(line('login Guest'));
  await waitLog('Account session: Guest');
  await type(line('whoami')); await shot('acct-5-guest');
  await type(line('mkdir guestdir'));
  await waitLog('Permission denied: FS mkdir');
  await sleep(400); await shot('acct-6-guest-denied');
  await type(line('useradd hack hack admin'));
  await waitLog('Permission denied: USERADD');
  await sleep(300); await shot('acct-7-guest-useradd-denied');
  await type(line('login Administrator statky'));
  await waitLog('Account session: Administrator');
  await type(line('del guestdir'));
  await type(line('whoami')); await sleep(600); await shot('acct-8-admin-restored');
  await sleep(300);
  const text = log();
  for (const k of ['Account added: yinbo2', 'Account session: yinbo2', 'Account session: Guest', 'Permission denied: FS mkdir', 'Permission denied: USERADD', 'Account session: Administrator'])
    assert(text.includes(k), 'missing log: ' + k);
  console.log('PASS accounts, roles and write-permission isolation');
  const p = new Promise(r => vm.once('close', r));
  await send('quit'); await p; process.exit(0);
})().catch(async e => { console.error(e); try { await shot('acct-fail'); } catch (_) {} try { vm.kill(); } catch (_) {} process.exit(1); });