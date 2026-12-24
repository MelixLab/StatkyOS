// 将 mingw gcc 生成的 PE/COFF i386 目标文件链接为 Statky 内核扁平二进制
// 布局对应 kernel/layout.ld：.entry/.text -> 0x10000，随后 .rodata/.data，.bss 位于 0x100000
// 用法: node link_kernel.js <输出 bin> <目标1.o> <目标2.o> ...
const fs = require('fs');

function parseCoff(file) {
  const b = fs.readFileSync(file);
  const nsec = b.readUInt16LE(2);
  const symptr = b.readUInt32LE(8), nsyms = b.readUInt32LE(12), optsz = b.readUInt16LE(16);
  const strtab = symptr + nsyms * 18;
  const secStart = 20 + optsz;
  const sections = [];
  for (let i = 0; i < nsec; i++) {
    const o = secStart + i * 40;
    let name = b.toString('latin1', o, o + 8).replace(/\0.*/, '');
    if (name.startsWith('/')) name = b.toString('latin1', strtab + parseInt(name.slice(1), 10)).replace(/\0.*/, '');
    const rawsize = b.readUInt32LE(o + 16), rawptr = b.readUInt32LE(o + 20);
    const relptr = b.readUInt32LE(o + 24), nrel = b.readUInt16LE(o + 32), flags = b.readUInt32LE(o + 36);
    const data = (rawsize && rawptr) ? Buffer.from(b.slice(rawptr, rawptr + rawsize)) : Buffer.alloc(0);
    const relocs = [];
    for (let j = 0; j < nrel; j++) {
      const r = relptr + j * 10;
      relocs.push({ off: b.readUInt32LE(r), sym: b.readUInt32LE(r + 4), type: b.readUInt16LE(r + 8) });
    }
    sections.push({ name, data, size: rawsize, flags, relocs, vma: 0 });
  }
  const symbols = [];
  for (let i = 0; i < nsyms; i++) {
    const o = symptr + i * 18;
    let name;
    if (b.readUInt32LE(o) === 0) {
      const off = b.readUInt32LE(o + 4);
      name = b.toString('latin1', strtab + off).replace(/\0.*/, '');
    } else name = b.toString('latin1', o, o + 8).replace(/\0.*/, '');
    const value = b.readUInt32LE(o + 8), sec = b.readInt16LE(o + 12), cls = b.readUInt8(o + 16), naux = b.readUInt8(o + 17);
    symbols.push({ name, value, sec, cls, aux: naux, isAux: naux > 0 && false });
    // 辅助符号条目没有有效名称，标记为占位
    for (let k = 1; k <= naux; k++) symbols.push({ name: '', value: 0, sec: 0, cls: 0, naux: 0, isAux: true });
    i += naux;
  }
  return { file, sections, symbols };
}

const [outFile, ...files] = process.argv.slice(2);
const objs = files.map(parseCoff);
// 链接顺序：entry.o 的 .entry 与 .text 在前，其余按传入顺序
const align = (x, a) => (x + a - 1) & ~(a - 1);
let cur = 0x10000;
const secBase = new Map(); // obj index -> [section vma]
objs.forEach((o, oi) => {
  secBase.set(oi, o.sections.map(() => 0));
});
function place(oi, si) {
  const s = objs[oi].sections[si];
  if (!s || s.vma || s.name === '.bss') return;
  cur = align(cur, 16);
  s.vma = cur;
  secBase.get(oi)[si] = cur;
  cur += s.data.length;
}
// 1) .entry 与 .text
objs.forEach((o, oi) => o.sections.forEach((s, si) => { if (s.name === '.entry') place(oi, si); }));
objs.forEach((o, oi) => o.sections.forEach((s, si) => { if (s.name.startsWith('.text')) place(oi, si); }));
// 2) .rodata / .rdata*
objs.forEach((o, oi) => o.sections.forEach((s, si) => {
  if (s.name.startsWith('.rodata') || s.name.startsWith('.rdata')) place(oi, si);
}));
// 3) .data*
objs.forEach((o, oi) => o.sections.forEach((s, si) => { if (s.name.startsWith('.data')) place(oi, si); }));
const endData = cur;
// 4) .bss 从 0x100000 开始
let bss = 0x100000;
objs.forEach((o, oi) => o.sections.forEach((s, si) => {
  if (s.name !== '.bss') return;
  bss = align(bss, 16);
  secBase.get(oi)[si] = bss;
  s.vma = bss;
  bss += s.size;
}));
const endBss = align(bss, 4);
if (endBss > 0x200000) console.error('警告: bss 超过 0x200000:', '0x' + endBss.toString(16));

// 全局符号（外部定义）
const globals = new Map();
objs.forEach((o, oi) => o.symbols.forEach((sym, si) => {
  if (sym.isAux) return;
  if (sym.sec > 0 && sym.cls === 2 && sym.name && !sym.name.startsWith('.')) globals.set(sym.name, { oi, sym });
}));

const image = Buffer.alloc(endData - 0x10000);
objs.forEach((o, oi) => o.sections.forEach((s) => {
  if (s.vma >= 0x10000 && s.vma < 0x100000 && s.data.length) s.data.copy(image, s.vma - 0x10000);
}));

function symbolAddr(oi, idx) {
  const obj = objs[oi], sym = obj.symbols[idx];
  if (!sym) throw new Error('bad symbol index ' + idx);
  if (sym.sec > 0) return secBase.get(oi)[sym.sec - 1] + sym.value;
  if (sym.sec === -1) return sym.value; // 绝对符号
  if (sym.name === 'bss_start') return 0x100000;
  if (sym.name === 'bss_end') return endBss;
  // GCC 的 PE/COFF 会给 C 符号加前导下划线，汇编符号则没有；两种形式都尝试
  let g = globals.get(sym.name);
  if (!g && sym.name.startsWith('_')) g = globals.get(sym.name.slice(1));
  if (!g) g = globals.get('_' + sym.name);
  if (!g) throw new Error('未定义符号 ' + sym.name + ' (来自 ' + obj.file + ')');
  const gsym = g.sym;
  return secBase.get(g.oi)[gsym.sec - 1] + gsym.value;
}

objs.forEach((o, oi) => o.sections.forEach((s) => {
  if (!s.data.length || s.vma < 0x10000) return;
  for (const r of s.relocs) {
    const loc = s.vma + r.off;
    if (loc < 0x10000 || loc >= 0x100000) continue; // bss 无内容
    const S = symbolAddr(oi, r.sym) >>> 0;
    const A = image.readUInt32LE(loc - 0x10000);
    let val;
    if (r.type === 6) val = (S + A) >>> 0;             // IMAGE_REL_I386_DIR32
    else if (r.type === 20) val = (S + A - (loc + 4)) >>> 0; // IMAGE_REL_I386_REL32
    else throw new Error('未知重定位类型 ' + r.type + ' in ' + o.file);
    image.writeUInt32LE(val, loc - 0x10000);
  }
}));

if (process.env.DUMP) {
  objs.forEach((o, oi) => o.symbols.forEach(sym => {
    if (sym.sec > 0 && /tasks|image|directory|stats|video/.test(sym.name)) console.log('SYM', sym.name, '0x' + (secBase.get(oi)[sym.sec - 1] + sym.value).toString(16));
  }));
}
fs.writeFileSync(outFile, image);
console.log('kernel.bin:', image.length, 'bytes, 数据区 0x10000..0x' + endData.toString(16) + ', bss 0x100000..0x' + endBss.toString(16) + ' (' + ((endBss - 0x100000) / 1024).toFixed(1) + ' KiB)');
