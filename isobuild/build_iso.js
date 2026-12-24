// 构建 Statky 0.4 可引导 ISO（El Torito 无模拟，适用于 VMware / QEMU）
// 输入: work/kernel.bin, work/boot.bin, work/newsys/patched_*（新应用与驱动）
// 输出: Statky-0.4.iso
const fs = require('fs');
const path = require('path');
const { spawnSync } = require('child_process');

const ROOT = process.cwd();
const WORK = path.join(ROOT, 'work');
const MODULES = ['Canvas.sys', 'Pointer.sys', 'Prism.exe', 'Memo.exe', 'Pulse.exe', 'Atlas.exe', 'Beacon.exe','Settings.exe','Tools.exe'];
const MODDIR = path.join(WORK, 'newsys');
const NASM = fs.existsSync('D:/mingw64/bin/nasm.exe') ? 'D:/mingw64/bin/nasm.exe' : 'nasm';
const MKISOFS = fs.existsSync('D:/vm/mkisofs.exe') ? 'D:/vm/mkisofs.exe' : 'mkisofs';

function run(cmd, args) {
  const r = spawnSync(cmd, args, { encoding: 'utf8', env: Object.assign({}, process.env, { PATH: 'D:/mingw64/bin;' + process.env.PATH }) });
  if (r.status !== 0) throw new Error(cmd + ' failed: ' + (r.stderr || r.stdout));
  return r;
}

// 1) 汇编引导扇区
run(NASM, ['-f', 'bin', 'work/boot.asm', '-o', 'work/boot.bin', '-l', 'work/boot.lst']);
const boot = fs.readFileSync(path.join(WORK, 'boot.bin'));
if (boot.length !== 2048 || boot[510] !== 0x55 || boot[511] !== 0xaa) throw new Error('boot image bad size/signature');
const kernel = fs.readFileSync(path.join(WORK, 'kernel.bin'));
if (kernel.length > 0x80000 - 2048) throw new Error('kernel too large');

function findMarker(buf, pat, from = 0) {
  const hits = [];
  for (let i = from; i <= buf.length - pat.length; i++) {
    let ok = true;
    for (let k = 0; k < pat.length; k++) if (buf[i + k] !== pat[k]) { ok = false; break; }
    if (ok) hits.push(i);
  }
  return hits;
}
const LBA_MARK = [0xc9, 0xb3, 0xa7, 0x51];
const BLK_MARK = [0x57, 0x7e];
const lbaHits = findMarker(boot, LBA_MARK);
if (lbaHits.length !== 1) throw new Error('img_lba 标记数量异常: ' + lbaHits.length);

// 2) 计算模块布局（目录 LBA 1024 起，模块从 LBA 1025 顺序存放）
let lba = 1025;
const layout = [];
for (const name of MODULES) {
  let p = path.join(MODDIR, 'patched_' + name);
  if (!fs.existsSync(p)) p = path.join(MODDIR, name);
  const data = fs.readFileSync(p);
  if (data.length > 1024 * 1024) throw new Error('模块过大: ' + name + ' ' + data.length);
  layout.push({ name, lba, bytes: data.length, data });
  lba += Math.ceil(data.length / 512);
}
const endBytes = lba * 512;
const totalBlocks = Math.ceil(endBytes / 2048);
if (endBytes > 0x880000) throw new Error('模块区超出 0x880000');
if (totalBlocks > 65535) throw new Error('totalBlocks 溢出');
const imgSize = totalBlocks * 2048;
const img = Buffer.alloc(imgSize);
boot.copy(img, 0); // 引导代码占前 2048 字节
// total_blocks 填充
const blkHits = findMarker(boot, BLK_MARK);
if (blkHits.length !== 1) throw new Error('total_blocks 标记数量异常: ' + blkHits.length);
img.writeUInt16LE(totalBlocks, blkHits[0]);
kernel.copy(img, 2048); // 内核位于镜像偏移 2048（加载到 0x10000）
// 目录（LBA 1024）
const DIR = 1024 * 512;
layout.forEach((m, i) => {
  const o = DIR + i * 32;
  img.write(m.name, o, 23, 'latin1');
  img.writeUInt32LE(m.lba, o + 24);
  img.writeUInt32LE(m.bytes, o + 28);
  m.data.copy(img, m.lba * 512);
});

// 3) 生成 BOOT.IMG 并用 mkisofs 制作 El Torito ISO
const stage = path.join(WORK, 'iso_stage');
fs.rmSync(stage, { recursive: true, force: true });
fs.mkdirSync(stage, { recursive: true });
fs.writeFileSync(path.join(stage, 'BOOT.IMG'), img);
const isoOut = path.join(ROOT, process.argv[2] || 'Statky-0.4.iso');
fs.rmSync(isoOut, { force: true });
run(MKISOFS, ['-quiet', '-o', isoOut, '-V', 'STATKY04', '-b', 'BOOT.IMG', '-c', 'BOOT.CAT',
  '-no-emul-boot', '-boot-load-size', '4', '-boot-load-seg', '0x7c0', '-iso-level', '3', stage]);

// 4) 解析 ISO9660 找到 BOOT.IMG 的 CD 块号并回填引导扇区
const iso = fs.readFileSync(isoOut);
if (iso.toString('latin1', 16 * 2048 + 1, 16 * 2048 + 6) !== 'CD001') throw new Error('ISO PVD 缺失');
const rootRec = 16 * 2048 + 156;
const rootLba = iso.readUInt32LE(rootRec + 2), rootLen = iso.readUInt32LE(rootRec + 10);
let extent = -1, fileLen = 0;
for (let off = 0; off < rootLen;) {
  const p = rootLba * 2048 + off;
  const recLen = iso[p];
  if (!recLen) { off = (off + 2048) & ~2047; continue; }
  const nameLen = iso[p + 32];
  const name = iso.toString('latin1', p + 33, p + 33 + nameLen);
  if (name === 'BOOT.IMG;1' || name === 'BOOT.IMG') {
    extent = iso.readUInt32LE(p + 2); fileLen = iso.readUInt32LE(p + 10);
  }
  off += recLen;
}
if (extent <= 0) throw new Error('未在 ISO 根目录找到 BOOT.IMG');
if (fileLen !== imgSize) throw new Error('BOOT.IMG 长度不符: ' + fileLen + ' vs ' + imgSize);
const isoLbaHits = findMarker(iso, LBA_MARK);
if (isoLbaHits.length !== 1) throw new Error('ISO 中 img_lba 标记数量异常: ' + isoLbaHits.length);
iso.writeUInt32LE(extent, isoLbaHits[0]);
fs.writeFileSync(isoOut, iso);

// 5) 打印引导目录检查结果
const brd = 17 * 2048;
const catLba = iso.readUInt32LE(brd + 71);
const cat = catLba * 2048;
const val = iso.slice(cat, cat + 32), def = iso.slice(cat + 32, cat + 64);
console.log('ISO:', isoOut, (iso.length / 1048576).toFixed(2) + ' MiB,', iso.length, 'bytes');
console.log('BOOT.IMG CD LBA:', extent, '偏移', extent * 2048, '长度', fileLen);
console.log('目录(1024..' + lba + '):', layout.map(m => `${m.name}@${m.lba}+${m.bytes}`).join(' '));
console.log('El Torito boot record:', JSON.stringify(iso.toString('latin1', brd + 7, brd + 30)),
  'catalog LBA', catLba,
  'valid', val[0].toString(16), 'checksum', val.readUInt16LE(30).toString(16),
  'default', 'bootable=' + (def[0] === 0x88), 'media=' + def[1], 'seg=0x' + def.readUInt16LE(2).toString(16),
  'count=' + def.readUInt16LE(6), 'rba=' + def.readUInt32LE(8));
