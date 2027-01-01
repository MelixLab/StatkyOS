// 构建 Statky OS 0.6 (x86-64) 可引导 ISO（El Torito 无模拟，适用于 VMware / QEMU）
// 输入: build/kernel.bin（build.ps1 产物）、build/vol.img（系统卷磁盘镜像）、isobuild/boot.asm
// 输出: build/Statky-0.6-x64.iso（或命令行第二个参数）
// BOOT.IMG = [2KB 引导代码][内核 ≤ 256KB，截至块 128][填充到块 256][磁盘 0 镜像 vol.img]
const fs = require('fs');
const path = require('path');
const { spawnSync } = require('child_process');

const ROOT = path.resolve(__dirname, '..');
const BUILD = path.join(ROOT, 'build');
const NASM = fs.existsSync('D:/mingw64/bin/nasm.exe') ? 'D:/mingw64/bin/nasm.exe' : 'nasm';
const MKISOFS = fs.existsSync('D:/vm/mkisofs.exe') ? 'D:/vm/mkisofs.exe' : 'mkisofs';
const PAYLOAD_OFFSET = 256 * 2048; // 0x80000

function run(cmd, args) {
  const r = spawnSync(cmd, args, { encoding: 'utf8' });
  if (r.error) throw new Error(cmd + ' 无法启动: ' + r.error.message);
  if (r.status !== 0) throw new Error(cmd + ' failed: ' + (r.stderr || r.stdout));
  return r;
}
function findMarker(buf, pat) {
  const hits = [];
  for (let i = 0; i <= buf.length - pat.length; i++) {
    let ok = true;
    for (let k = 0; k < pat.length; k++) if (buf[i + k] !== pat[k]) { ok = false; break; }
    if (ok) hits.push(i);
  }
  return hits;
}
const LBA_MARK = [0xc9, 0xb3, 0xa7, 0x51];
const BLK_MARK = [0x57, 0x7e];

// 1) 汇编 2KB 引导代码
const bootBin = path.join(BUILD, 'boot-iso.bin');
run(NASM, ['-f', 'bin', path.join(__dirname, 'boot.asm'), '-o', bootBin, '-l', path.join(BUILD, 'boot-iso.lst')]);
const boot = fs.readFileSync(bootBin);
if (boot.length !== 2048 || boot[510] !== 0x55 || boot[511] !== 0xaa) throw new Error('boot image bad size/signature');

// 2) 内核与磁盘 0 镜像
const kernel = fs.readFileSync(path.join(BUILD, 'kernel.bin'));
if (kernel.length > PAYLOAD_OFFSET - 2048) throw new Error('kernel too large: ' + kernel.length);
const payload = fs.readFileSync(path.join(BUILD, 'vol.img'));
const imgSize = PAYLOAD_OFFSET + payload.length;
if (payload.length > 64 * 1024 * 1024) throw new Error('payload exceeds the 64 MiB ISO window');
if (imgSize % 2048) throw new Error('BOOT.IMG 必须是 2048 字节整数倍');
const totalBlocks = imgSize / 2048;
if (totalBlocks > 65535) throw new Error('total_blocks overflow');

// 3) mkisofs 制作 El Torito ISO（分段落盘，避免大 Buffer.copy 的开销/异常）
const stage = path.join(BUILD, 'iso_stage');
fs.rmSync(stage, { recursive: true, force: true });
fs.mkdirSync(stage, { recursive: true });
const blkHits = findMarker(boot, BLK_MARK);
if (blkHits.length !== 1) throw new Error('total_blocks 标记数量异常: ' + blkHits.length);
const stageImg = path.join(stage, 'BOOT.IMG');
{ // 顺序写入（本机 node 的带位置大缓冲写会落零，改为当前文件指针顺序写）
  const b = Buffer.from(boot);
  b.writeUInt16LE(totalBlocks, blkHits[0]);
  const zero = Buffer.alloc(PAYLOAD_OFFSET - 2048 - kernel.length);
  const fd = fs.openSync(stageImg, 'w');
  fs.writeSync(fd, b, 0, b.length);
  fs.writeSync(fd, kernel, 0, kernel.length);
  if (zero.length) fs.writeSync(fd, zero, 0, zero.length);
  fs.writeSync(fd, payload, 0, payload.length);
  fs.closeSync(fd);
  if (fs.statSync(stageImg).size !== imgSize) throw new Error('BOOT.IMG 长度不符');
}
const isoOut = path.resolve(ROOT, process.argv[2] || 'build/Statky-0.6-x64.iso');
fs.rmSync(isoOut, { force: true });
run(MKISOFS, ['-quiet', '-o', isoOut, '-V', 'STATKY06', '-b', 'BOOT.IMG', '-c', 'BOOT.CAT',
  '-no-emul-boot', '-boot-load-size', '4', '-boot-load-seg', '0x7c0', '-iso-level', '3', stage]);

// 4) 回填 BOOT.IMG 在 ISO 里的 CD 块号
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
  if (name === 'BOOT.IMG;1' || name === 'BOOT.IMG') { extent = iso.readUInt32LE(p + 2); fileLen = iso.readUInt32LE(p + 10); }
  off += recLen;
}
if (extent <= 0) throw new Error('未在 ISO 根目录找到 BOOT.IMG');
if (fileLen !== imgSize) throw new Error('BOOT.IMG 长度不符: ' + fileLen + ' vs ' + imgSize);
const isoLbaHits = findMarker(iso, LBA_MARK);
const bootHits = isoLbaHits.filter(p => p >= extent * 2048 && p < extent * 2048 + 2048); if (bootHits.length !== 1) throw new Error('ISO 中 img_lba 标记数量异常: ' + bootHits.length);
{
  const tmp = Buffer.alloc(4); tmp.writeUInt32LE(extent, 0);
  const fd = fs.openSync(isoOut, 'r+'); fs.writeSync(fd, tmp, 0, 4, bootHits[0]); fs.closeSync(fd);
  const chk = fs.readFileSync(isoOut);
  if (chk.readUInt32LE(bootHits[0]) !== extent) throw new Error('img_lba 回填校验失败');
  const fd2 = fs.openSync(isoOut, 'r');
  const rb = Buffer.alloc(8); fs.readSync(fd2, rb, 0, 8, extent * 2048 + PAYLOAD_OFFSET + 3); fs.closeSync(fd2);
  const chkPayload = rb.toString('latin1');
  if (chkPayload !== 'EXFAT   ') throw new Error('ISO 载荷校验失败: ' + JSON.stringify(chkPayload));
}

const brd = 17 * 2048;
const catLba = iso.readUInt32LE(brd + 71);
const val = iso.slice(catLba * 2048, catLba * 2048 + 32), def = iso.slice(catLba * 2048 + 32, catLba * 2048 + 64);
console.log('ISO:', isoOut, (iso.length / 1048576).toFixed(2) + ' MiB,', iso.length, 'bytes');
console.log('BOOT.IMG CD LBA:', extent, '长度', fileLen, '块数', totalBlocks, '载荷扇区', (totalBlocks - 256) * 4);
console.log('El Torito boot record:', JSON.stringify(iso.toString('latin1', brd + 7, brd + 30)),
  'catalog LBA', catLba,
  'valid', val[0].toString(16), 'checksum', val.readUInt16LE(30).toString(16),
  'default', 'bootable=' + (def[0] === 0x88), 'media=' + def[1], 'seg=0x' + def.readUInt16LE(2).toString(16),
  'count=' + def.readUInt16LE(6), 'rba=' + def.readUInt32LE(8));