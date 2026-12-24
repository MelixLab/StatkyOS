// 将 MinGW ld 生成的 PE32 导入目录 RVA 清零，并校验 Statky load_pe 所需字段
// 用法: node patchpe.js <in.exe> <out.exe> <baseHex> <limitHex>
const fs = require('fs');
const [inp, out, baseHex, limitHex] = process.argv.slice(2);
const b = fs.readFileSync(inp);
const h = b.readUInt32LE(60);
if (b.toString('latin1', 0, 2) !== 'MZ' || b.readUInt32LE(h) !== 0x4550) throw new Error('not PE');
if (b.readUInt16LE(h + 4) !== 0x14c) throw new Error('not i386');
if (b.readUInt16LE(h + 24) !== 0x10b) throw new Error('not PE32');
b.writeUInt32LE(0, h + 128); // 导入目录 RVA
b.writeUInt32LE(0, h + 132);
const base = parseInt(baseHex, 16), limit = parseInt(limitHex, 16);
if (b.readUInt32LE(h + 52) !== base) throw new Error('bad ImageBase ' + b.readUInt32LE(h + 52).toString(16));
if (b.readUInt32LE(h + 56) !== 4096) throw new Error('bad SectionAlignment');
if (b.readUInt32LE(h + 80) > limit) throw new Error('SizeOfImage too large ' + b.readUInt32LE(h + 80).toString(16));
if (b.readUInt32LE(h + 116) < 2) throw new Error('NumberOfRvaAndSizes');
if (b.readUInt32LE(h + 128) !== 0) throw new Error('import dir');
const nsec = b.readUInt16LE(h + 6), optsz = b.readUInt16LE(h + 20);
let s = h + 24 + optsz, end = 4096, hit = false;
const entry = b.readUInt32LE(h + 40);
for (let i = 0; i < nsec; i++, s += 40) {
  const name = b.toString('latin1', s, s + 8).replace(/\0.*/, '');
  const mem = b.readUInt32LE(s + 8), rva = b.readUInt32LE(s + 12), len = b.readUInt32LE(s + 16), raw = b.readUInt32LE(s + 20), flags = b.readUInt32LE(s + 36);
  if ((rva & 4095) || rva < end || rva >= limit) throw new Error('bad section ' + name);
  if ((flags & 0xa0000000) === 0xa0000000) throw new Error('wx section ' + name);
  if (entry >= rva && entry - rva < len && (flags & 0x20000000)) hit = true;
  end = rva + Math.max(mem, len);
  console.log('  section', name, 'rva', rva.toString(16), 'len', len, 'mem', mem, 'flags', flags.toString(16));
}
if (!hit) throw new Error('entry not in executable section');
console.log('PE ok', out, 'size', b.length, 'entry', '0x' + (base + entry).toString(16));
fs.writeFileSync(out, b);
